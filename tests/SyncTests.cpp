#include "TestFramework.h"

#include <map>
#include <set>

#include "guitarrero/Sync.h"

using namespace guitarrero;

namespace
{
    /// A library held in memory.
    class MemoryLibrary : public SyncStorage
    {
    public:
        struct File { std::string data; std::int64_t modified = 0; };

        std::map<std::string, File> files;
        std::map<std::string, std::string> conflicts;
        std::string device = "memory";
        bool reachable = true;
        std::set<std::string> unwritable, unreadable;
        int writes = 0, removes = 0;

        void put (const std::string& path, const std::string& data, std::int64_t modified = 1000) { files[path] = { data, modified }; }
        bool has (const std::string& path) const { return files.count (path) > 0; }
        std::string get (const std::string& path) const { const auto it = files.find (path); return it != files.end() ? it->second.data : std::string ("<missing>"); }

        bool index (SyncIndex& out) override
        {
            if (! reachable)
                return false;
            out.device = device;
            out.files.clear();
            for (const auto& [path, file] : files)
                out.files.push_back ({ path, file.data.size(), file.modified, hashOf (file.data) });
            return true;
        }

        bool read (const std::string& path, std::string& data, std::int64_t& modified) override
        {
            const auto it = files.find (path);
            if (it == files.end() || unreadable.count (path) > 0)
                return false;
            data = it->second.data;
            modified = it->second.modified;
            return true;
        }

        bool write (const std::string& path, const std::string& data, std::int64_t modified) override
        {
            if (unwritable.count (path) > 0)
                return false;
            files[path] = { data, modified };
            ++writes;
            return true;
        }

        bool remove (const std::string& path) override
        {
            ++removes;
            return files.erase (path) > 0;
        }

        void keepConflict (const std::string& path, const std::string& data) override { conflicts[path] = data; }
    };

    bool sameContent (const MemoryLibrary& a, const MemoryLibrary& b)
    {
        if (a.files.size() != b.files.size())
            return false;
        for (const auto& [path, file] : a.files)
            if (! b.has (path) || b.get (path) != file.data)
                return false;
        return true;
    }

    SyncIndex indexOf (MemoryLibrary& library)
    {
        SyncIndex index;
        library.index (index);
        return index;
    }

    const SyncStep* stepFor (const SyncPlan& plan, const std::string& path)
    {
        for (const auto& step : plan.steps)
            if (step.path == path)
                return &step;
        return nullptr;
    }

    /// Carries requests to a host library through the real wire format, as a socket would.
    HttpTransport loopback (MemoryLibrary& host, const std::string& hostKey, int* requestCount = nullptr)
    {
        return [&host, hostKey, requestCount] (const HttpRequest& request, HttpResponse& response)
        {
            if (! host.reachable)
                return false;
            if (requestCount != nullptr)
                ++*requestCount;

            const std::string sent = toWire (request, "studio.local:7355");
            HttpRequest received;
            const int head = parseHttpRequestHead (sent, received);
            if (head <= 0)
                return false;
            received.body = sent.substr ((size_t) head);
            if (received.body.size() != contentLength (received.headers))
                return false;

            const std::string answered = toWire (handleSyncRequest (received, host, hostKey));
            const int responseHead = parseHttpResponseHead (answered, response);
            if (responseHead <= 0)
                return false;
            response.body = answered.substr ((size_t) responseHead);
            return response.body.size() == contentLength (response.headers);
        };
    }
}

// --- Hash and paths ---------------------------------------------------------------

TEST_CASE ("Sync: the content hash is FNV-1a 64 and can be fed in pieces")
{
    CHECK (hashOf ("") == "cbf29ce484222325");
    CHECK (hashOf ("a") == "af63dc4c8601ec8c");
    CHECK (hashOf ("foobar") == "85944171f73967e8");
    CHECK (hashOf ("drums") != hashOf ("drumz"));

    ContentHash pieces;
    pieces.add ("foo", 3);
    pieces.add ("", 0);
    pieces.add ("bar", 3);
    CHECK (pieces.hex() == hashOf ("foobar"));
    CHECK (hashOf (std::string ("\0\0", 2)) != hashOf (std::string ("\0", 1)));
}

TEST_CASE ("Sync: only paths inside the library can be synced")
{
    CHECK (isSyncPath ("songs/come-out-and-play/song.json"));
    CHECK (isSyncPath ("songs/come-out-and-play/takes/guitar.flac"));
    CHECK (isSyncPath ("setlists/niceto.json"));
    CHECK (isSyncPath ("tones/lead.json"));
    CHECK (isSyncPath ("songs/x/Drum Kit (room).flac"));

    CHECK (! isSyncPath (""));
    CHECK (! isSyncPath ("songs"));
    CHECK (! isSyncPath ("songs/"));
    CHECK (! isSyncPath ("bitwig/project.json"));
    CHECK (! isSyncPath (".guitarrero/base.json"));
    CHECK (! isSyncPath ("/songs/x/song.json"));
    CHECK (! isSyncPath ("songs/../../etc/passwd"));
    CHECK (! isSyncPath ("songs/x/../../../secret"));
    CHECK (! isSyncPath ("songs/./x.json"));
    CHECK (! isSyncPath ("songs/.hidden/x.json"));
    CHECK (! isSyncPath ("songs/x/.DS_Store"));
    CHECK (! isSyncPath ("songs//x.json"));
    CHECK (! isSyncPath ("songs/x/"));
    CHECK (! isSyncPath ("songs\\x.json"));
    CHECK (! isSyncPath ("songs/x\\..\\y.json"));
    CHECK (! isSyncPath ("songs/c:evil"));
    CHECK (! isSyncPath (std::string ("songs/x\0y.json", 14)));
    CHECK (! isSyncPath ("songs/x\ny.json"));
    CHECK (! isSyncPath ("songs/" + std::string (600, 'a')));
}

TEST_CASE ("Sync: an index survives being written and read, and bad entries are dropped")
{
    SyncIndex index;
    index.device = "Studio \"Mac\"";
    index.library = "/Users/someone/Music/Guitarrero";
    index.files = { { "songs/a/song.json", 812, 1794700800000, "9f2c0a1b44d0e7c3" }, { "tones/lead.json", 100, 5, "0000000000000001" } };

    SyncIndex again;
    REQUIRE (parseSyncIndex (toJson (index), again));
    CHECK (again.device == index.device);
    CHECK (again.library == index.library);
    REQUIRE (again.files.size() == 2);
    CHECK (again.files[0].path == "songs/a/song.json");
    CHECK (again.files[0].size == 812);
    CHECK (again.files[0].modified == 1794700800000);
    CHECK (again.files[0].hash == "9f2c0a1b44d0e7c3");
    CHECK (again.find ("tones/lead.json") != nullptr);
    CHECK (again.find ("tones/nope.json") == nullptr);

    // A hostile or broken index cannot name files outside the library.
    REQUIRE (parseSyncIndex (R"({ "files": [
        { "path": "../../etc/passwd", "hash": "aa" }, { "path": "songs/ok.json", "hash": "bb" },
        { "path": "songs/nohash.json" }, "junk", { "path": ".guitarrero/base.json", "hash": "cc" } ] })", again));
    REQUIRE (again.files.size() == 1);
    CHECK (again.files[0].path == "songs/ok.json");

    std::string error;
    CHECK (! parseSyncIndex ("not json", again, &error));
    CHECK (! error.empty());
}

TEST_CASE ("Sync: the remembered base survives being written and read")
{
    const SyncBase base = { { "songs/a/song.json", "1111111111111111" }, { "tones/lead.json", "2222222222222222" } };
    SyncBase again;
    REQUIRE (parseSyncBase (toJson (base), again));
    CHECK (again == base);

    REQUIRE (parseSyncBase (R"({ "files": { "../evil": "aa", "tones/ok.json": "bb", "tones/bad.json": 7 } })", again));
    CHECK (again.size() == 1);
    CHECK (! parseSyncBase ("garbage", again));
    CHECK (again.size() == 1);
}

// --- Reconcile ------------------------------------------------------------------------

TEST_CASE ("Sync: reconcile follows the table in the format document")
{
    MemoryLibrary here, host;
    SyncBase base;
    const auto both = [&] (const std::string& path, const std::string& data) { here.put (path, data); host.put (path, data); base[path] = hashOf (data); };

    both ("tones/unchanged.json", "same");

    both ("tones/changed-here.json", "old");
    here.put ("tones/changed-here.json", "new here");

    both ("tones/changed-on-host.json", "old");
    host.put ("tones/changed-on-host.json", "new on host");

    both ("tones/deleted-here.json", "old");
    here.files.erase ("tones/deleted-here.json");

    both ("tones/deleted-on-host.json", "old");
    host.files.erase ("tones/deleted-on-host.json");

    both ("tones/deleted-here-changed-on-host.json", "old");
    here.files.erase ("tones/deleted-here-changed-on-host.json");
    host.put ("tones/deleted-here-changed-on-host.json", "edited");

    both ("tones/changed-here-deleted-on-host.json", "old");
    host.files.erase ("tones/changed-here-deleted-on-host.json");
    here.put ("tones/changed-here-deleted-on-host.json", "edited");

    both ("tones/both-changed-same.json", "old");
    here.put ("tones/both-changed-same.json", "agreed");
    host.put ("tones/both-changed-same.json", "agreed");

    both ("tones/both-changed-here-newer.json", "old");
    here.put ("tones/both-changed-here-newer.json", "mine", 3000);
    host.put ("tones/both-changed-here-newer.json", "theirs", 2000);

    both ("tones/both-changed-host-newer.json", "old");
    here.put ("tones/both-changed-host-newer.json", "mine", 2000);
    host.put ("tones/both-changed-host-newer.json", "theirs", 3000);

    both ("tones/both-changed-tie.json", "old");
    here.put ("tones/both-changed-tie.json", "mine", 2000);
    host.put ("tones/both-changed-tie.json", "theirs", 2000);

    both ("tones/deleted-on-both.json", "old");
    here.files.erase ("tones/deleted-on-both.json");
    host.files.erase ("tones/deleted-on-both.json");

    here.put ("tones/new-here.json", "fresh");
    host.put ("tones/new-on-host.json", "fresh");

    const SyncPlan plan = reconcile (indexOf (here), indexOf (host), base);

    const auto expect = [&] (const char* path, SyncAction action, bool conflict = false)
    {
        const SyncStep* step = stepFor (plan, path);
        test::report (step != nullptr && step->action == action && step->conflict == conflict, path, __FILE__, __LINE__);
    };

    CHECK (stepFor (plan, "tones/unchanged.json") == nullptr);
    CHECK (plan.settled.count ("tones/unchanged.json") == 1);
    expect ("tones/changed-here.json", SyncAction::upload);
    expect ("tones/changed-on-host.json", SyncAction::download);
    expect ("tones/deleted-here.json", SyncAction::deleteOnHost);
    expect ("tones/deleted-on-host.json", SyncAction::deleteHere);
    expect ("tones/deleted-here-changed-on-host.json", SyncAction::download);
    expect ("tones/changed-here-deleted-on-host.json", SyncAction::upload);
    CHECK (stepFor (plan, "tones/both-changed-same.json") == nullptr);
    CHECK (plan.settled.at ("tones/both-changed-same.json") == hashOf ("agreed"));
    expect ("tones/both-changed-here-newer.json", SyncAction::upload, true);
    expect ("tones/both-changed-host-newer.json", SyncAction::download, true);
    expect ("tones/both-changed-tie.json", SyncAction::download, true);
    CHECK (stepFor (plan, "tones/deleted-on-both.json") == nullptr);
    CHECK (plan.settled.count ("tones/deleted-on-both.json") == 0);
    expect ("tones/new-here.json", SyncAction::upload);
    expect ("tones/new-on-host.json", SyncAction::download);
    CHECK (plan.steps.size() == 11);
}

TEST_CASE ("Sync: a first sync with no history merges the two libraries and deletes nothing")
{
    MemoryLibrary here, host;
    here.put ("tones/mine.json", "a");
    here.put ("tones/shared.json", "same");
    here.put ("tones/differs.json", "phone version", 5000);
    host.put ("tones/theirs.json", "b");
    host.put ("tones/shared.json", "same");
    host.put ("tones/differs.json", "mac version", 4000);

    const SyncPlan plan = reconcile (indexOf (here), indexOf (host), {});
    for (const auto& step : plan.steps)
        CHECK (step.action == SyncAction::upload || step.action == SyncAction::download);
    CHECK (stepFor (plan, "tones/mine.json")->action == SyncAction::upload);
    CHECK (stepFor (plan, "tones/theirs.json")->action == SyncAction::download);
    CHECK (stepFor (plan, "tones/differs.json")->action == SyncAction::upload);
    CHECK (stepFor (plan, "tones/differs.json")->conflict);
    CHECK (plan.settled.count ("tones/shared.json") == 1);
}

namespace
{
    /// A phone and a server that each hold something the other does not.
    void fillDiffering (MemoryLibrary& here, MemoryLibrary& host)
    {
        here.put ("tones/mine.json", "a");
        here.put ("tones/shared.json", "same");
        here.put ("tones/differs.json", "phone version", 4000);     // older than the server's
        host.put ("tones/theirs.json", "b");
        host.put ("tones/shared.json", "same");
        host.put ("tones/differs.json", "server version", 5000);
    }
}

TEST_CASE ("Sync: two libraries are compared file by file")
{
    MemoryLibrary here, host;
    CHECK (compareLibraries (indexOf (here), indexOf (host)).same());

    fillDiffering (here, host);
    const auto difference = compareLibraries (indexOf (here), indexOf (host));
    CHECK (difference.onlyHere == 1);
    CHECK (difference.onlyOnHost == 1);
    CHECK (difference.different == 1);
    CHECK (! difference.same());

    CHECK (compareLibraries (indexOf (host), indexOf (host)).same());
}

TEST_CASE ("Sync: a first sync that sends this library makes the server a copy of it")
{
    MemoryLibrary here, host;
    fillDiffering (here, host);
    const MemoryLibrary before = here;

    SyncBase base;
    const auto result = runSync (here, host, base, {}, SyncStart::sendThisLibrary);
    CHECK (result.succeeded());
    CHECK (sameContent (here, before));        // this device is left as it was
    CHECK (sameContent (host, here));
    CHECK (host.get ("tones/differs.json") == "phone version");     // even though the server's was newer
    CHECK (result.deletedOnHost == 1);
    CHECK (result.deletedHere == 0);

    // What the server's copy replaced is kept aside on this device.
    CHECK (here.conflicts.at ("tones/differs.json") == "server version");

    // After it, syncs carry on as usual.
    CHECK (base.size() == 3);
    CHECK (runSync (here, host, base).changes() == 0);
}

TEST_CASE ("Sync: a first sync that takes the server's makes this device a copy of it")
{
    MemoryLibrary here, host;
    fillDiffering (here, host);
    here.files["tones/differs.json"].modified = 9000;     // even though this device's is newer
    const MemoryLibrary before = host;

    SyncBase base;
    const auto result = runSync (here, host, base, {}, SyncStart::takeServers);
    CHECK (result.succeeded());
    CHECK (sameContent (host, before));
    CHECK (sameContent (here, host));
    CHECK (result.deletedHere == 1);
    CHECK (result.deletedOnHost == 0);
    CHECK (here.conflicts.at ("tones/differs.json") == "phone version");
    CHECK (runSync (here, host, base).changes() == 0);
}

TEST_CASE ("Sync: a first sync that merges keeps everything from both sides")
{
    MemoryLibrary here, host;
    fillDiffering (here, host);

    SyncBase base;
    const auto result = runSync (here, host, base, {}, SyncStart::merge);
    CHECK (result.succeeded());
    CHECK (sameContent (here, host));
    CHECK (here.has ("tones/mine.json"));
    CHECK (here.has ("tones/theirs.json"));
    CHECK (here.get ("tones/differs.json") == "server version");     // the newer edit
    CHECK (result.deletedHere + result.deletedOnHost == 0);
}

TEST_CASE ("Sync: a first sync started over after being stopped still ends as chosen")
{
    MemoryLibrary here, host;
    fillDiffering (here, host);
    for (int i = 0; i < 5; ++i)
        here.put ("songs/s/stem-" + std::to_string (i) + ".flac", std::string (1000 + (size_t) i, 'x'));

    SyncBase base;
    const auto stopped = runSync (here, host, base, [] (const SyncStep&, int index, int) { return index < 2; },
                                  SyncStart::sendThisLibrary);
    CHECK (! stopped.succeeded());
    CHECK (! sameContent (host, here));

    const auto again = runSync (here, host, base, {}, SyncStart::sendThisLibrary);
    CHECK (again.succeeded());
    CHECK (sameContent (host, here));
}

TEST_CASE ("Sync: deletions come first, then transfers from small to large")
{
    MemoryLibrary here, host;
    SyncBase base;
    here.put ("songs/a/drums.flac", std::string (5000, 'x'));
    here.put ("songs/a/song.json", std::string (200, 'x'));
    host.put ("songs/b/bass.flac", std::string (3000, 'x'));
    host.put ("songs/b/song.json", std::string (100, 'x'));
    host.put ("tones/gone.json", "old");
    base["tones/gone.json"] = hashOf ("old");

    const SyncPlan plan = reconcile (indexOf (here), indexOf (host), base);
    REQUIRE (plan.steps.size() == 5);
    CHECK (plan.steps[0].path == "tones/gone.json");
    CHECK (plan.steps[1].path == "songs/b/song.json");
    CHECK (plan.steps[2].path == "songs/a/song.json");
    CHECK (plan.steps[3].path == "songs/b/bass.flac");
    CHECK (plan.steps[4].path == "songs/a/drums.flac");
}

// --- Running a sync ---------------------------------------------------------------------

TEST_CASE ("Sync: after a sync both libraries hold the same files")
{
    MemoryLibrary phone, mac;
    mac.device = "Studio Mac";
    mac.put ("songs/a/song.json", "{structure}", 111);
    mac.put ("songs/a/drums.flac", std::string (4000, 'd'), 222);
    mac.put ("setlists/niceto.json", "{setlist}", 333);
    phone.put ("tones/lead.json", "{lead}", 444);
    phone.put ("songs/a/user.json", "{automation}", 555);

    SyncBase base;
    const SyncResult result = runSync (phone, mac, base);

    CHECK (result.succeeded());
    CHECK (result.reachedHost);
    CHECK (result.hostName == "Studio Mac");
    CHECK (result.downloaded == 3);
    CHECK (result.uploaded == 2);
    CHECK (result.conflicts == 0);
    CHECK (result.changes() == 5);
    CHECK (result.errors.empty());
    CHECK (sameContent (phone, mac));

    // Modification times travel with the files.
    CHECK (phone.files["songs/a/drums.flac"].modified == 222);
    CHECK (mac.files["tones/lead.json"].modified == 444);

    // The base records everything, and a second sync has nothing to do.
    CHECK (base.size() == 5);
    const int writesBefore = phone.writes + mac.writes;
    const SyncResult again = runSync (phone, mac, base);
    CHECK (again.succeeded());
    CHECK (again.changes() == 0);
    CHECK (phone.writes + mac.writes == writesBefore);
}

TEST_CASE ("Sync: edits and deletions made on either side travel to the other")
{
    MemoryLibrary phone, mac;
    for (auto* library : { &phone, &mac })
    {
        library->put ("setlists/a.json", "v1");
        library->put ("setlists/b.json", "v1");
        library->put ("tones/x.json", "v1");
        library->put ("tones/y.json", "v1");
    }
    SyncBase base;
    runSync (phone, mac, base);
    REQUIRE (base.size() == 4);

    phone.put ("setlists/a.json", "edited on the phone", 2000);
    mac.put ("setlists/b.json", "edited on the mac", 2000);
    phone.files.erase ("tones/x.json");
    mac.files.erase ("tones/y.json");
    mac.put ("tones/z.json", "new on the mac");

    const SyncResult result = runSync (phone, mac, base);
    CHECK (result.succeeded());
    CHECK (result.uploaded == 1);
    CHECK (result.downloaded == 2);
    CHECK (result.deletedOnHost == 1);
    CHECK (result.deletedHere == 1);
    CHECK (sameContent (phone, mac));
    CHECK (mac.get ("setlists/a.json") == "edited on the phone");
    CHECK (phone.get ("setlists/b.json") == "edited on the mac");
    CHECK (! mac.has ("tones/x.json"));
    CHECK (! phone.has ("tones/y.json"));
    CHECK (phone.has ("tones/z.json"));
    CHECK (base.size() == 3);
    CHECK (base.count ("tones/x.json") == 0);
}

TEST_CASE ("Sync: when both sides edited a file the newer wins and the other is kept aside")
{
    MemoryLibrary phone, mac;
    phone.put ("setlists/a.json", "v1");
    mac.put ("setlists/a.json", "v1");
    phone.put ("setlists/b.json", "v1");
    mac.put ("setlists/b.json", "v1");
    SyncBase base;
    runSync (phone, mac, base);

    phone.put ("setlists/a.json", "phone edit, later", 9000);
    mac.put ("setlists/a.json", "mac edit, earlier", 8000);
    phone.put ("setlists/b.json", "phone edit, earlier", 8000);
    mac.put ("setlists/b.json", "mac edit, later", 9000);

    const SyncResult result = runSync (phone, mac, base);
    CHECK (result.succeeded());
    CHECK (result.conflicts == 2);
    CHECK (sameContent (phone, mac));
    CHECK (mac.get ("setlists/a.json") == "phone edit, later");
    CHECK (phone.get ("setlists/b.json") == "mac edit, later");

    // Neither losing edit is destroyed: both are kept on the device that ran the sync.
    CHECK (phone.conflicts["setlists/a.json"] == "mac edit, earlier");
    CHECK (phone.conflicts["setlists/b.json"] == "phone edit, earlier");
}

TEST_CASE ("Sync: an edit outlives a deletion on the other side")
{
    MemoryLibrary phone, mac;
    phone.put ("tones/a.json", "v1");
    mac.put ("tones/a.json", "v1");
    phone.put ("tones/b.json", "v1");
    mac.put ("tones/b.json", "v1");
    SyncBase base;
    runSync (phone, mac, base);

    phone.files.erase ("tones/a.json");
    mac.put ("tones/a.json", "edited on the mac", 2000);
    mac.files.erase ("tones/b.json");
    phone.put ("tones/b.json", "edited on the phone", 2000);

    const SyncResult result = runSync (phone, mac, base);
    CHECK (result.succeeded());
    CHECK (result.deletedHere + result.deletedOnHost == 0);
    CHECK (phone.get ("tones/a.json") == "edited on the mac");
    CHECK (mac.get ("tones/b.json") == "edited on the phone");
}

TEST_CASE ("Sync: an unreachable host changes nothing")
{
    MemoryLibrary phone, mac;
    phone.put ("tones/a.json", "mine");
    mac.reachable = false;
    SyncBase base = { { "tones/a.json", hashOf ("mine") } };

    const SyncResult result = runSync (phone, mac, base);
    CHECK (! result.reachedHost);
    CHECK (! result.succeeded());
    CHECK (! result.errors.empty());
    CHECK (phone.has ("tones/a.json"));     // crucially, not taken for "the host deleted everything"
    CHECK (base.size() == 1);
}

TEST_CASE ("Sync: a step that fails is retried on the next sync and the rest still happens")
{
    MemoryLibrary phone, mac;
    mac.put ("tones/a.json", "aaa");
    mac.put ("tones/b.json", "bbb");
    mac.put ("tones/c.json", "ccc");
    phone.put ("tones/mine.json", "mmm");
    phone.unwritable.insert ("tones/b.json");
    mac.unwritable.insert ("tones/mine.json");

    SyncBase base;
    const SyncResult first = runSync (phone, mac, base);
    CHECK (! first.succeeded());
    CHECK (first.failed == 2);
    CHECK (first.downloaded == 2);
    CHECK (first.errors.size() == 2);
    CHECK (phone.has ("tones/a.json"));
    CHECK (phone.has ("tones/c.json"));
    CHECK (! phone.has ("tones/b.json"));
    CHECK (base.count ("tones/b.json") == 0);
    CHECK (base.count ("tones/mine.json") == 0);

    // Nothing was mistaken for a deletion: the stragglers go through once they can.
    phone.unwritable.clear();
    mac.unwritable.clear();
    const SyncResult second = runSync (phone, mac, base);
    CHECK (second.succeeded());
    CHECK (second.downloaded == 1);
    CHECK (second.uploaded == 1);
    CHECK (sameContent (phone, mac));
}

TEST_CASE ("Sync: a sync stopped half way carries on where it left off")
{
    MemoryLibrary phone, mac;
    for (int i = 0; i < 6; ++i)
        mac.put ("tones/t" + std::to_string (i) + ".json", std::string ((size_t) (10 + i), 'x'));

    SyncBase base;
    int seenTotal = 0;
    const SyncResult first = runSync (phone, mac, base, [&] (const SyncStep&, int index, int total)
    {
        seenTotal = total;
        return index < 2;
    });
    CHECK (seenTotal == 6);
    CHECK (! first.succeeded());
    CHECK (first.downloaded == 2);
    CHECK (phone.files.size() == 2);
    CHECK (base.size() == 2);

    std::vector<int> order;
    const SyncResult second = runSync (phone, mac, base, [&] (const SyncStep&, int index, int total)
    {
        order.push_back (index);
        CHECK (total == 4);
        return true;
    });
    CHECK (second.succeeded());
    CHECK (second.downloaded == 4);
    CHECK (order == std::vector<int> ({ 0, 1, 2, 3 }));
    CHECK (sameContent (phone, mac));
}

TEST_CASE ("Sync: a failed deletion is not forgotten")
{
    MemoryLibrary phone, mac;
    phone.put ("tones/a.json", "v1");
    mac.put ("tones/a.json", "v1");
    SyncBase base;
    runSync (phone, mac, base);

    // Deleted on the mac; make the phone unable to complete it by pulling the file from under the sync.
    mac.files.erase ("tones/a.json");
    phone.unreadable.insert ("tones/a.json");
    const SyncResult result = runSync (phone, mac, base);
    CHECK (result.deletedHere == 1);
    CHECK (! phone.has ("tones/a.json"));
    CHECK (base.empty());
}

// --- HTTP ---------------------------------------------------------------------------------

TEST_CASE ("Http: a request head is parsed once it has fully arrived")
{
    const std::string wire = "PUT /files/songs/a%20b/Drum%20Kit.flac?x=1 HTTP/1.1\r\nHost: mac.local\r\nX-Guitarrero-Key:  123456 \r\nContent-Length: 5\r\n\r\nhello";

    HttpRequest request;
    CHECK (parseHttpRequestHead (wire.substr (0, 20), request) == 0);
    CHECK (parseHttpRequestHead (wire.substr (0, wire.size() - 6), request) == 0);

    const int head = parseHttpRequestHead (wire, request);
    REQUIRE (head > 0);
    CHECK (request.method == "PUT");
    CHECK (request.path == "files/songs/a b/Drum Kit.flac");
    CHECK (request.headers["x-guitarrero-key"] == "123456");
    CHECK (request.headers["host"] == "mac.local");
    CHECK (contentLength (request.headers) == 5);
    CHECK (wire.substr ((size_t) head) == "hello");
}

TEST_CASE ("Sync: a typed address says where the host is and whether it is over https")
{
    SyncAddress address;
    REQUIRE (parseSyncAddress ("studio.local", 7355, address));
    CHECK ((! address.secure && address.host == "studio.local" && address.port == 7355));

    REQUIRE (parseSyncAddress ("  192.168.1.20:8000 ", 7355, address));
    CHECK ((! address.secure && address.host == "192.168.1.20" && address.port == 8000));

    REQUIRE (parseSyncAddress ("http://studio.local", 7355, address));
    CHECK ((! address.secure && address.host == "studio.local" && address.port == 7355));

    REQUIRE (parseSyncAddress ("https://203.0.113.7", 7355, address));
    CHECK ((address.secure && address.host == "203.0.113.7" && address.port == 443));
    CHECK (address.url() == "https://203.0.113.7:443");

    REQUIRE (parseSyncAddress ("HTTPS://203.0.113.7:8443/", 7355, address));
    CHECK ((address.secure && address.host == "203.0.113.7" && address.port == 8443));

    REQUIRE (parseSyncAddress ("https://guitarrero.example.com/ignored/path", 7355, address));
    CHECK ((address.secure && address.host == "guitarrero.example.com" && address.port == 443));

    REQUIRE (parseSyncAddress ("https://[2001:db8::7]:8443", 7355, address));
    CHECK ((address.host == "2001:db8::7" && address.port == 8443));
    CHECK (address.url() == "https://[2001:db8::7]:8443");

    CHECK (! parseSyncAddress ("", 7355, address));
    CHECK (! parseSyncAddress ("https://", 7355, address));
    CHECK (! parseSyncAddress (":7355", 7355, address));
    CHECK (! parseSyncAddress ("studio.local:abc", 7355, address));
    CHECK (! parseSyncAddress ("studio.local:0", 7355, address));
    CHECK (! parseSyncAddress ("studio.local:70000", 7355, address));
    CHECK (! parseSyncAddress ("2001:db8::7", 7355, address));
    CHECK (! parseSyncAddress ("https://[2001:db8::7", 7355, address));
}

TEST_CASE ("Sync: a six-digit code is a pairing code, anything else an access key")
{
    CHECK (isPairingCode ("123456"));
    CHECK (isPairingCode (" 123456 "));
    CHECK (! isPairingCode ("12345"));
    CHECK (! isPairingCode ("1234567"));
    CHECK (! isPairingCode ("12a456"));
    CHECK (! isPairingCode ("kzdd7-dkeee-8r2mk-5536c-af4ee"));
}

TEST_CASE ("Http: a request's target is its path, percent-encoded")
{
    CHECK (requestTarget ({ "GET", "index.json", {}, {} }) == "/index.json");
    CHECK (requestTarget ({ "GET", "files/songs/canción/Drum Kit (room).flac", {}, {} })
           == "/files/songs/canci%C3%B3n/Drum%20Kit%20%28room%29.flac");
}

TEST_CASE ("Http: malformed heads are refused")
{
    HttpRequest request;
    CHECK (parseHttpRequestHead ("GARBAGE\r\n\r\n", request) == -1);
    CHECK (parseHttpRequestHead ("GET index.json HTTP/1.1\r\n\r\n", request) == -1);
    CHECK (parseHttpRequestHead ("GET /index.json\r\n\r\n", request) == -1);
    CHECK (parseHttpRequestHead ("GET /index.json HTTP/1.1\r\nno colon here\r\n\r\n", request) == -1);
    CHECK (parseHttpRequestHead (std::string (20000, 'x'), request) == -1);   // a head that never ends

    HttpResponse response;
    CHECK (parseHttpResponseHead ("NOPE 200 OK\r\n\r\n", response) == -1);
    CHECK (parseHttpResponseHead ("HTTP/1.1 xyz OK\r\n\r\n", response) == -1);
    CHECK (parseHttpResponseHead ("HTTP/1.1 200 OK\r\n", response) == 0);

    CHECK (contentLength ({}) == 0);
    CHECK (contentLength ({ { "content-length", "abc" } }) == 0);
    CHECK (contentLength ({ { "content-length", "42" } }) == 42);
}

TEST_CASE ("Http: messages survive the trip over the wire, binary bodies included")
{
    HttpRequest request { "PUT", "files/songs/caf\xC3\xA9 #1/a b.flac", { { "x-guitarrero-modified", "12345" } }, std::string ("\0\r\n\r\n\xff binary", 13) };
    const std::string wire = toWire (request, "mac.local:7355");
    CHECK (wire.find ("Host: mac.local:7355\r\n") != std::string::npos);
    CHECK (wire.find (' ', 4) > wire.find ("HTTP/1.1") - 2);   // the path has no raw spaces

    HttpRequest received;
    const int head = parseHttpRequestHead (wire, received);
    REQUIRE (head > 0);
    CHECK (received.method == "PUT");
    CHECK (received.path == request.path);
    CHECK (received.headers["x-guitarrero-modified"] == "12345");
    CHECK (wire.substr ((size_t) head) == request.body);
    CHECK (contentLength (received.headers) == request.body.size());

    HttpResponse response;
    response.status = 404;
    response.headers["content-type"] = "text/plain";
    response.body = "nope";
    const std::string answered = toWire (response);
    HttpResponse parsed;
    const int responseHead = parseHttpResponseHead (answered, parsed);
    REQUIRE (responseHead > 0);
    CHECK (parsed.status == 404);
    CHECK (parsed.headers["content-type"] == "text/plain");
    CHECK (answered.substr ((size_t) responseHead) == "nope");
}

TEST_CASE ("Http: the host answers index, read, write and delete requests")
{
    MemoryLibrary mac;
    mac.device = "Studio Mac";
    mac.put ("tones/lead.json", "{lead}", 777);
    const std::map<std::string, std::string> auth = { { "x-guitarrero-key", "123456" } };

    HttpResponse response = handleSyncRequest ({ "GET", "index.json", auth, {} }, mac, "123456");
    CHECK (response.status == 200);
    SyncIndex index;
    REQUIRE (parseSyncIndex (response.body, index));
    CHECK (index.device == "Studio Mac");
    REQUIRE (index.files.size() == 1);
    CHECK (index.files[0].hash == hashOf ("{lead}"));

    response = handleSyncRequest ({ "GET", "files/tones/lead.json", auth, {} }, mac, "123456");
    CHECK (response.status == 200);
    CHECK (response.body == "{lead}");
    CHECK (response.headers["x-guitarrero-modified"] == "777");

    auto headers = auth;
    headers["x-guitarrero-modified"] = "888";
    response = handleSyncRequest ({ "PUT", "files/tones/new.json", headers, "{new}" }, mac, "123456");
    CHECK (response.status == 204);
    CHECK (mac.get ("tones/new.json") == "{new}");
    CHECK (mac.files["tones/new.json"].modified == 888);

    response = handleSyncRequest ({ "DELETE", "files/tones/lead.json", auth, {} }, mac, "123456");
    CHECK (response.status == 204);
    CHECK (! mac.has ("tones/lead.json"));

    CHECK (handleSyncRequest ({ "GET", "files/tones/lead.json", auth, {} }, mac, "123456").status == 404);
    CHECK (handleSyncRequest ({ "DELETE", "files/tones/lead.json", auth, {} }, mac, "123456").status == 404);
    CHECK (handleSyncRequest ({ "GET", "somewhere/else", auth, {} }, mac, "123456").status == 404);
    CHECK (handleSyncRequest ({ "POST", "files/tones/x.json", auth, {} }, mac, "123456").status == 405);
    CHECK (handleSyncRequest ({ "PUT", "index.json", auth, {} }, mac, "123456").status == 405);
}

TEST_CASE ("Http: the host refuses a wrong pairing code and paths outside the library")
{
    MemoryLibrary mac;
    mac.put ("tones/lead.json", "{lead}");

    CHECK (handleSyncRequest ({ "GET", "index.json", {}, {} }, mac, "123456").status == 401);
    CHECK (handleSyncRequest ({ "GET", "index.json", { { "x-guitarrero-key", "000000" } }, {} }, mac, "123456").status == 401);
    CHECK (handleSyncRequest ({ "DELETE", "files/tones/lead.json", { { "x-guitarrero-key", "" } }, {} }, mac, "123456").status == 401);
    CHECK (handleSyncRequest ({ "GET", "index.json", { { "x-guitarrero-key", "" } }, {} }, mac, "").status == 401);   // a host with no code set accepts nobody
    CHECK (mac.has ("tones/lead.json"));

    const std::map<std::string, std::string> auth = { { "x-guitarrero-key", "123456" } };
    for (const char* path : { "files/../../etc/passwd", "files/.guitarrero/base.json", "files/bitwig/x.json", "files/songs/../../x", "files/", "files/songs/a/.hidden" })
    {
        CHECK (handleSyncRequest ({ "GET", path, auth, {} }, mac, "123456").status == 400);
        CHECK (handleSyncRequest ({ "PUT", path, auth, "evil" }, mac, "123456").status == 400);
        CHECK (handleSyncRequest ({ "DELETE", path, auth, {} }, mac, "123456").status == 400);
    }
    CHECK (mac.files.size() == 1);
    CHECK (mac.writes == 0);
    CHECK (mac.removes == 0);

    // The same escape attempt, percent-encoded, as it would arrive from a socket.
    HttpRequest sneaky;
    REQUIRE (parseHttpRequestHead ("GET /files/songs/%2e%2e/%2e%2e/secret HTTP/1.1\r\nX-Guitarrero-Key: 123456\r\n\r\n", sneaky) > 0);
    CHECK (handleSyncRequest (sneaky, mac, "123456").status == 400);
}

TEST_CASE ("Sync: a whole sync runs over HTTP exactly as it does in memory")
{
    MemoryLibrary phone, mac;
    mac.device = "Studio Mac";
    mac.put ("songs/caf\xC3\xA9/song.json", "{structure}", 111);
    mac.put ("songs/caf\xC3\xA9/Drum Kit.flac", std::string ("\0\1\2\r\n\r\n\xff", 8) + std::string (5000, 'd'), 222);
    mac.put ("setlists/niceto.json", "{setlist}", 333);
    phone.put ("tones/lead.json", "{lead}", 444);

    int requests = 0;
    RemoteLibrary remote (loopback (mac, "123456", &requests), "123456");
    SyncBase base;
    const SyncResult first = runSync (phone, remote, base);

    CHECK (first.succeeded());
    CHECK (first.hostName == "Studio Mac");
    CHECK (first.downloaded == 3);
    CHECK (first.uploaded == 1);
    CHECK (sameContent (phone, mac));
    CHECK (phone.files["songs/caf\xC3\xA9/Drum Kit.flac"].modified == 222);
    CHECK (mac.files["tones/lead.json"].modified == 444);
    CHECK (requests == 5);
    CHECK (remote.lastStatus() == 200 || remote.lastStatus() == 204);

    // Then edits both ways, a deletion and a conflict.
    phone.put ("tones/lead.json", "{lead, louder}", 2000);
    mac.put ("setlists/niceto.json", "{setlist, reordered}", 2000);
    phone.files.erase ("songs/caf\xC3\xA9/Drum Kit.flac");
    mac.put ("songs/caf\xC3\xA9/song.json", "{mac edit}", 5000);
    phone.put ("songs/caf\xC3\xA9/song.json", "{phone edit}", 4000);

    const SyncResult second = runSync (phone, remote, base);
    CHECK (second.succeeded());
    CHECK (second.conflicts == 1);
    CHECK (second.deletedOnHost == 1);
    CHECK (sameContent (phone, mac));
    CHECK (mac.get ("tones/lead.json") == "{lead, louder}");
    CHECK (phone.get ("songs/caf\xC3\xA9/song.json") == "{mac edit}");
    CHECK (phone.conflicts["songs/caf\xC3\xA9/song.json"] == "{phone edit}");
    CHECK (! mac.has ("songs/caf\xC3\xA9/Drum Kit.flac"));
}

TEST_CASE ("Sync: over HTTP, a wrong pairing code or a dead host is reported and changes nothing")
{
    MemoryLibrary phone, mac;
    mac.put ("tones/a.json", "aaa");
    phone.put ("tones/b.json", "bbb");

    RemoteLibrary wrongKey (loopback (mac, "123456"), "999999");
    SyncBase base;
    SyncResult result = runSync (phone, wrongKey, base);
    CHECK (! result.reachedHost);
    CHECK (wrongKey.lastStatus() == 401);
    CHECK (phone.files.size() == 1);
    CHECK (mac.files.size() == 1);

    mac.reachable = false;
    RemoteLibrary dead (loopback (mac, "123456"), "123456");
    result = runSync (phone, dead, base);
    CHECK (! result.reachedHost);
    CHECK (dead.lastStatus() == 0);

    RemoteLibrary noTransport (HttpTransport(), "123456");
    SyncIndex index;
    CHECK (! noTransport.index (index));
}
