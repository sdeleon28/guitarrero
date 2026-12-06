#include "AppTestHelpers.h"

#include "guitarrero/Presets.h"
#include "../../app/Source/AudioRouting.h"
#include "../../app/Source/ui/HeaderLayout.h"
#include "../../app/Source/ui/PadPress.h"

#include <thread>

using namespace apptest;

// --- Library --------------------------------------------------------------------------

TEST_CASE ("Library: a folder is scanned into songs, setlists and tones")
{
    TempFolder temp;
    addSong (temp.folder, "zebra", "Zebra", 32.0, false);
    addSong (temp.folder, "apple", "apple", 32.0, false);
    temp.folder.getChildFile ("songs/broken/song.json").create();
    temp.folder.getChildFile ("songs/broken/song.json").replaceWithText ("{ not json");
    temp.folder.getChildFile ("songs/mismatch").createDirectory();
    temp.folder.getChildFile ("songs/mismatch/song.json").replaceWithText (R"({ "id": "something-else", "bpm": 120 })");
    temp.folder.getChildFile ("setlists/gig.json").create();
    temp.folder.getChildFile ("setlists/gig.json").replaceWithText (R"({ "id": "gig", "name": "Gig", "songs": ["zebra", "apple"] })");

    Library library (temp.folder);
    library.scan();

    REQUIRE (library.songs().size() == 2);
    CHECK (library.songs()[0].id == "apple");       // sorted by title, whatever the case
    CHECK (library.findSong ("zebra") != nullptr);
    CHECK (library.findSong ("broken") == nullptr);
    CHECK (library.findSong ("something-else") == nullptr);

    REQUIRE (library.setlists().size() == 1);
    CHECK (library.findSetlist ("gig")->songs.size() == 2);

    CHECK (library.tones().empty());
    library.installPresets();
    CHECK (library.tones().size() == guitarrero::presetTones().size());
    CHECK (library.boards().size() == guitarrero::presetBoards().size());
    CHECK (temp.folder.getChildFile ("tones/metalcore-rhythm.json").existsAsFile());
    CHECK (temp.folder.getChildFile ("boards/reggae-board.json").existsAsFile());

    // A second library on the same folder sees what the first wrote.
    Library again (temp.folder);
    again.scan();
    CHECK (again.tones().size() == library.tones().size());
    again.installPresets();
    CHECK (again.tones().size() == library.tones().size());
    CHECK (again.boards().size() == library.boards().size());
}

TEST_CASE ("Library: setlists can be created, copied, edited and deleted")
{
    TempFolder temp;
    addSong (temp.folder, "a", "A", 32.0, false);
    Library library (temp.folder);
    library.scan();

    const auto id = library.createSetlist ("Niceto Club");
    CHECK (id == "niceto-club");
    CHECK (library.createSetlist ("Niceto Club") == "niceto-club-2");
    CHECK (library.createSetlist ("") == "new-setlist");

    auto setlist = *library.findSetlist (id);
    setlist.songs = { "a", "a" };
    CHECK (library.saveSetlist (setlist));

    const auto copy = library.duplicateSetlist (id);
    REQUIRE (library.findSetlist (copy) != nullptr);
    CHECK (library.findSetlist (copy)->name == "Niceto Club copy");
    CHECK (library.findSetlist (copy)->songs.size() == 2);
    CHECK (library.duplicateSetlist ("nope").empty());

    CHECK (library.deleteSetlist (id));
    CHECK (! library.deleteSetlist (id));
    CHECK (! temp.folder.getChildFile ("setlists/niceto-club.json").existsAsFile());

    Library again (temp.folder);
    again.scan();
    CHECK (again.setlists().size() == 3);
    CHECK (again.findSetlist (copy)->songs.size() == 2);
}

TEST_CASE ("Library: tones can be created, copied, edited and deleted")
{
    TempFolder temp;
    Library library (temp.folder);
    library.scan();

    const auto id = library.createTone ("Lead", "boogie-mark");
    REQUIRE (library.findTone (id) != nullptr);
    CHECK (library.findTone (id)->firstOfType ("amp")->choice == "boogie-mark");

    auto tone = *library.findTone (id);
    tone.set ("amp.gain", 0.9f);
    CHECK (library.saveTone (tone, false));          // in memory only
    Library before (temp.folder);
    before.scan();
    CHECK (before.findTone (id)->get ("amp.gain") != 0.9f);

    CHECK (library.saveTone (tone));                 // and now on disk
    Library after (temp.folder);
    after.scan();
    CHECK_NEAR (after.findTone (id)->get ("amp.gain"), 0.9, 1e-6);

    const auto copy = library.duplicateTone (id);
    CHECK (library.findTone (copy)->name == "Lead copy");
    CHECK (library.deleteTone (id));
    CHECK (library.findTone (id) == nullptr);
    CHECK (library.tones().size() == 1);
}

TEST_CASE ("Library: a song's user data is saved beside it, and deleting a song cleans up")
{
    TempFolder temp;
    addSong (temp.folder, "a", "A");
    addSong (temp.folder, "b", "B", 32.0, false);
    Library library (temp.folder);
    library.scan();

    guitarrero::SongUserData data;
    data.programChange = 7;
    data.switches = { { 8.0, 1 } };
    CHECK (library.saveUserData ("a", data));
    CHECK (! library.saveUserData ("no-such-song", data));
    CHECK (library.loadUserData ("a").programChange == 7);
    CHECK (library.loadUserData ("b").programChange == 0);

    // Saving the same thing again must not touch the file: sync would take it for an edit.
    const auto file = temp.folder.getChildFile ("songs/a/user.json");
    const auto stamp = file.getLastModificationTime();
    juce::Thread::sleep (1100);
    CHECK (library.saveUserData ("a", data));
    CHECK (file.getLastModificationTime() == stamp);

    const auto setlist = library.createSetlist ("Set");
    auto edited = *library.findSetlist (setlist);
    edited.songs = { "a", "b", "a" };
    library.saveSetlist (edited);

    CHECK (library.deleteSong ("a"));
    CHECK (! library.deleteSong ("a"));
    CHECK (! library.deleteSong (""));
    CHECK (library.findSong ("a") == nullptr);
    CHECK (! temp.folder.getChildFile ("songs/a").exists());
    REQUIRE (library.findSetlist (setlist) != nullptr);
    CHECK (library.findSetlist (setlist)->songs == std::vector<std::string> ({ "b" }));
}

TEST_CASE ("Library: stems are decoded and a guitar take survives being saved and loaded")
{
    TempFolder temp;
    addSong (temp.folder, "a", "A");
    temp.folder.getChildFile ("songs/a/bass.wav").replaceWithText ("this is not audio");
    Library library (temp.folder);
    library.scan();

    const auto stems = library.loadStems (*library.findSong ("a"));
    REQUIRE (stems != nullptr);
    REQUIRE (stems->clips.size() == 2);
    REQUIRE (stems->clips[0] != nullptr);
    CHECK (stems->clips[1] == nullptr);              // the broken one is skipped, not fatal
    CHECK (stems->clips[0]->numFrames() == 44100);
    CHECK_NEAR (stems->clips[0]->sampleRate, 22050.0, 1e-9);
    CHECK (! stems->clips[0]->isFloat());
    CHECK_NEAR (stems->bpm, 120.0, 1e-9);

    CHECK (! library.hasTake ("a"));
    CHECK (library.loadTake ("a") == nullptr);

    guitarrero::AudioClip take;
    take.sampleRate = 48000.0;
    take.pcmFloat.resize (4800);
    for (size_t i = 0; i < take.pcmFloat.size(); ++i)
        take.pcmFloat[i] = 0.001f * (float) std::sin (0.05 * (double) i);     // quiet, as a clean guitar is
    CHECK (library.saveTake ("a", take));
    CHECK (library.hasTake ("a"));
    CHECK (temp.folder.getChildFile ("songs/a/takes/guitar.flac").existsAsFile());

    const auto loaded = library.loadTake ("a");
    REQUIRE (loaded != nullptr);
    CHECK (loaded->isFloat());
    CHECK (loaded->channels == 1);
    CHECK_NEAR (loaded->sampleRate, 48000.0, 1e-9);
    REQUIRE (loaded->pcmFloat.size() == take.pcmFloat.size());
    double worst = 0.0;
    for (size_t i = 0; i < take.pcmFloat.size(); ++i)
        worst = std::max (worst, (double) std::fabs (loaded->pcmFloat[i] - take.pcmFloat[i]));
    CHECK (worst < 1.0e-6);                           // 24 bits keeps a quiet take intact

    CHECK (library.deleteTake ("a"));
    CHECK (! library.hasTake ("a"));
    CHECK (! library.saveTake ("", take));
}

// --- Audio routing ---------------------------------------------------------------------------

TEST_CASE ("Audio routing: through a car stereo or Bluetooth the app only plays, unless an interface is plugged in")
{
    CHECK (routing::recordsGuitar (false, false));      // the phone's own mic and speaker
    CHECK (routing::recordsGuitar (false, true));
    CHECK (! routing::recordsGuitar (true, false)); // CarPlay, headphones: played over the channel for calls
    CHECK (routing::recordsGuitar (true, true));
}

// --- Sync storage and service ------------------------------------------------------------

TEST_CASE ("Library: a loop's takes are kept beside the reference take, and only under plain names")
{
    TempFolder temp;
    addSong (temp.folder, "a", "A");
    Library library (temp.folder);
    library.scan();
    CHECK (library.loadTakeGroups ("a").groups.empty());

    guitarrero::SongTakes takes;
    takes.addTakes ({ 4.0, 8.0 }, 2);
    REQUIRE (library.saveTakeGroups ("a", takes));
    CHECK (temp.folder.getChildFile ("songs/a/takes/takes.json").existsAsFile());
    CHECK (! library.changedOutside());                 // its own write is not someone else's
    CHECK (library.loadTakeGroups ("a").groups.size() == 1);

    guitarrero::AudioClip clip;
    clip.pcmFloat.assign (4800, 0.25f);
    REQUIRE (library.saveTakeClip ("a", "loop-1-1.flac", clip));
    const auto loaded = library.loadTakeClip ("a", "loop-1-1.flac");
    REQUIRE (loaded != nullptr);
    CHECK (loaded->pcmFloat.size() == 4800);
    CHECK_NEAR (loaded->pcmFloat[100], 0.25, 1e-6);
    CHECK (library.loadTakeClip ("a", "loop-1-2.flac") == nullptr);

    // Nothing but a plain .flac name in the takes folder.
    CHECK (! library.saveTakeClip ("a", "../escape.flac", clip));
    CHECK (! library.saveTakeClip ("a", "guitar.wav", clip));
    CHECK (library.loadTakeClip ("a", "../../song.json") == nullptr);
    takes.groups[0].takes[1] = "../user.json";
    REQUIRE (library.saveTakeGroups ("a", takes));
    CHECK (library.loadTakeGroups ("a").groups.empty());

    CHECK (library.deleteTakeClip ("a", "loop-1-1.flac"));
    CHECK (! library.deleteTakeClip ("a", "loop-1-1.flac"));
    REQUIRE (library.saveTakeGroups ("a", {}));
    CHECK (! temp.folder.getChildFile ("songs/a/takes/takes.json").existsAsFile());
}

TEST_CASE ("DiskSyncStorage: lists, reads, writes and removes library files only")
{
    TempFolder temp;
    addSong (temp.folder, "a", "A", 32.0, false);
    temp.folder.getChildFile (".guitarrero/secret.json").create();
    temp.folder.getChildFile ("bitwig/export.json").create();
    temp.folder.getChildFile ("songs/a/.DS_Store").create();

    DiskSyncStorage storage (temp.folder, "Test device");
    guitarrero::SyncIndex index;
    REQUIRE (storage.index (index));
    CHECK (index.device == "Test device");
    REQUIRE (index.files.size() == 1);
    CHECK (index.files[0].path == "songs/a/song.json");
    CHECK (index.files[0].hash == guitarrero::hashOf (temp.folder.getChildFile ("songs/a/song.json").loadFileAsString().toStdString()));

    // The cached hash is reused, and noticed to be stale when the file changes.
    guitarrero::SyncIndex cached;
    REQUIRE (storage.index (cached));
    CHECK (cached.files[0].hash == index.files[0].hash);
    juce::Thread::sleep (1100);
    temp.folder.getChildFile ("songs/a/song.json").appendText (" ");
    REQUIRE (storage.index (cached));
    CHECK (cached.files[0].hash != index.files[0].hash);

    std::string data;
    std::int64_t modified = 0;
    CHECK (storage.read ("songs/a/song.json", data, modified));
    CHECK (modified > 0);
    CHECK (! storage.read ("../outside.txt", data, modified));
    CHECK (! storage.read (".guitarrero/secret.json", data, modified));
    CHECK (! storage.read ("songs/a/missing.json", data, modified));

    CHECK (storage.write ("tones/new.json", "{tone}", 1700000000000));
    CHECK (temp.folder.getChildFile ("tones/new.json").loadFileAsString() == "{tone}");
    CHECK (temp.folder.getChildFile ("tones/new.json").getLastModificationTime().toMilliseconds() == 1700000000000);
    CHECK (! storage.write ("../escape.json", "x", 0));
    CHECK (! temp.folder.getParentDirectory().getChildFile ("escape.json").exists());

    // Removing keeps the file in the trash and tidies the emptied song folder away.
    CHECK (storage.remove ("songs/a/song.json"));
    CHECK (! temp.folder.getChildFile ("songs/a").exists());
    CHECK (temp.folder.getChildFile ("songs").isDirectory());
    CHECK (temp.folder.getChildFile (".guitarrero/trash").findChildFiles (juce::File::findFiles, true).size() == 1);
    CHECK (! storage.remove ("songs/a/song.json"));
    CHECK (! storage.remove (".guitarrero/secret.json"));
    CHECK (temp.folder.getChildFile (".guitarrero/secret.json").existsAsFile());

    storage.keepConflict ("tones/new.json", "{older}");
    CHECK (temp.folder.getChildFile (".guitarrero/conflicts").findChildFiles (juce::File::findFiles, true).size() == 1);
}

namespace
{
    constexpr int testPort = 17355;

    /// Runs a sync from one service to a host and waits for it to finish.
    SyncService::Outcome syncAndWait (SyncService& from, const juce::String& host, const juce::String& code,
                                      std::optional<guitarrero::SyncStart> start = std::nullopt)
    {
        SyncService::Outcome outcome;
        bool finished = false;
        from.syncWith (host, code, {}, [&] (SyncService::Outcome result)
        {
            outcome = result;
            finished = true;
        }, start);
        if (! pumpUntil ([&] { return finished; }, 30000))
            outcome.message = "timed out";
        return outcome;
    }

    juce::StringArray filesOf (const juce::File& root)
    {
        juce::StringArray paths;
        for (const char* top : { "songs", "setlists", "tones" })
            for (const auto& file : root.getChildFile (top).findChildFiles (juce::File::findFiles, true))
                if (! file.getFileName().startsWithChar ('.'))
                    paths.add (file.getRelativePathFrom (root) + " " + juce::String (guitarrero::hashOf (
                        [&file] { juce::MemoryBlock block; file.loadFileAsData (block); return std::string ((const char*) block.getData(), block.getSize()); }())));
        paths.sort (false);
        return paths;
    }
}

TEST_CASE ("SyncService: a phone and a computer end up with the same library over the network")
{
    TempFolder mac, phone;
    addSong (mac.folder, "come-out-and-play", "Come Out And Play");
    addSong (mac.folder, "self-esteem", "Self Esteem");
    mac.folder.getChildFile ("setlists/niceto.json").create();
    mac.folder.getChildFile ("setlists/niceto.json").replaceWithText (R"({ "id": "niceto", "name": "Niceto", "songs": ["come-out-and-play"] })");
    phone.folder.getChildFile ("tones/lead.json").create();
    phone.folder.getChildFile ("tones/lead.json").replaceWithText (R"({ "id": "lead", "name": "Lead", "amp": "boogie-mark" })");

    int macChanged = 0, phoneChanged = 0;
    SyncService host (mac.folder, nullptr, [&] { ++macChanged; });
    SyncService client (phone.folder, nullptr, [&] { ++phoneChanged; });
    host.setHosting (true, testPort);
    REQUIRE (host.isHosting());
    CHECK (host.pairingCode().length() == 6);
    CHECK (! host.addresses().isEmpty());

    const juce::String address = "127.0.0.1:" + juce::String (testPort);
    auto outcome = syncAndWait (client, address, host.pairingCode(), guitarrero::SyncStart::merge);
    std::printf ("    %s\n", outcome.message.toRawUTF8());
    CHECK (outcome.succeeded);
    CHECK (! client.isSyncing());
    CHECK (filesOf (mac.folder) == filesOf (phone.folder));
    CHECK (filesOf (phone.folder).size() == 8);     // two songs of three files, a setlist, a tone
    CHECK (phone.folder.getChildFile ("songs/self-esteem/drums.wav").getSize()
           == mac.folder.getChildFile ("songs/self-esteem/drums.wav").getSize());

    // Each side is told that its library changed, so its screens can refresh.
    pump (100);
    CHECK (phoneChanged == 1);
    CHECK (macChanged >= 1);

    // Now edit on both sides, delete on one, and sync again.
    juce::Thread::sleep (1100);
    phone.folder.getChildFile ("setlists/niceto.json").replaceWithText (R"({ "id": "niceto", "name": "Niceto", "songs": ["self-esteem", "come-out-and-play"] })");
    mac.folder.getChildFile ("tones/lead.json").replaceWithText (R"({ "id": "lead", "name": "Lead, louder", "amp": "boogie-mark" })");
    phone.folder.getChildFile ("songs/self-esteem/bass.wav").deleteFile();
    mac.folder.getChildFile ("songs/come-out-and-play/user.json").create();
    mac.folder.getChildFile ("songs/come-out-and-play/user.json").replaceWithText (R"({ "format": 1, "programChange": 3 })");

    outcome = syncAndWait (client, address, host.pairingCode());
    std::printf ("    %s\n", outcome.message.toRawUTF8());
    CHECK (outcome.succeeded);
    CHECK (filesOf (mac.folder) == filesOf (phone.folder));
    CHECK (mac.folder.getChildFile ("setlists/niceto.json").loadFileAsString().contains ("self-esteem\", \"come-out"));
    CHECK (phone.folder.getChildFile ("tones/lead.json").loadFileAsString().contains ("louder"));
    CHECK (! mac.folder.getChildFile ("songs/self-esteem/bass.wav").exists());
    CHECK (phone.folder.getChildFile ("songs/come-out-and-play/user.json").existsAsFile());

    // And a third sync finds nothing to do.
    outcome = syncAndWait (client, address, host.pairingCode());
    CHECK (outcome.succeeded);
    CHECK (outcome.message.startsWith ("Already up to date"));
}

TEST_CASE ("SyncService: a wrong code or an absent host is reported and nothing changes")
{
    TempFolder mac, phone;
    addSong (mac.folder, "a", "A", 32.0, false);
    phone.folder.getChildFile ("tones/mine.json").create();
    phone.folder.getChildFile ("tones/mine.json").replaceWithText (R"({ "id": "mine", "name": "Mine" })");

    SyncService host (mac.folder, nullptr, {});
    SyncService client (phone.folder, nullptr, {});
    host.setHosting (true, testPort + 1);
    REQUIRE (host.isHosting());

    const juce::String wrong = host.pairingCode() == "000000" ? "111111" : "000000";
    auto outcome = syncAndWait (client, "127.0.0.1:" + juce::String (testPort + 1), wrong);
    CHECK (! outcome.succeeded);
    CHECK (outcome.message.containsIgnoreCase ("pairing code"));
    CHECK (filesOf (phone.folder).size() == 1);
    CHECK (filesOf (mac.folder).size() == 1);

    host.setHosting (false);
    CHECK (! host.isHosting());
    outcome = syncAndWait (client, "127.0.0.1:" + juce::String (testPort + 1), host.pairingCode());
    CHECK (! outcome.succeeded);
    CHECK (outcome.message.containsIgnoreCase ("could not reach"));
    CHECK (filesOf (phone.folder).size() == 1);
}

TEST_CASE ("SyncService: a whole sync runs through the system's HTTP stack, as it does for https servers")
{
    TempFolder mac, phone;
    addSong (mac.folder, "a", "A", 32.0, false);
    phone.folder.getChildFile ("tones/mine.json").create();
    phone.folder.getChildFile ("tones/mine.json").replaceWithText (R"({ "id": "mine", "name": "Mine" })");
    phone.folder.getChildFile ("songs/canción/Drum Kit (room).json").create();
    phone.folder.getChildFile ("songs/canción/Drum Kit (room).json").replaceWithText ("{}");

    SyncService host (mac.folder, nullptr, {});
    host.setHosting (true, testPort + 4);
    REQUIRE (host.isHosting());

    // The same transport an https:// address uses, here to the plain host on this machine.
    const juce::String base = "http://127.0.0.1:" + juce::String (testPort + 4);
    const auto transport = [base] (const guitarrero::HttpRequest& request, guitarrero::HttpResponse& response)
    {
        return sendThroughSystem (base, request, response);
    };

    DiskSyncStorage here (phone.folder, "Phone");
    guitarrero::RemoteLibrary remote (transport, host.pairingCode().toStdString());
    guitarrero::SyncBase syncBase;
    const auto result = guitarrero::runSync (here, remote, syncBase);
    CHECK (result.succeeded());
    CHECK (result.uploaded == 2);
    CHECK (result.downloaded > 0);
    CHECK (filesOf (mac.folder) == filesOf (phone.folder));
    CHECK (mac.folder.getChildFile ("songs/canción/Drum Kit (room).json").existsAsFile());

    // The host's modification times travel in its headers.
    std::string data;
    std::int64_t modified = 0;
    REQUIRE (remote.read ("tones/mine.json", data, modified));
    CHECK (modified == mac.folder.getChildFile ("tones/mine.json").getLastModificationTime().toMilliseconds());

    // Deletions and refusals arrive as they are.
    phone.folder.getChildFile ("tones/mine.json").deleteFile();
    CHECK (guitarrero::runSync (here, remote, syncBase).succeeded());
    CHECK (! mac.folder.getChildFile ("tones/mine.json").exists());

    guitarrero::RemoteLibrary wrong (transport, "kzdd7-dkeee-8r2mk-5536c-af4ee");
    guitarrero::SyncIndex index;
    CHECK (! wrong.index (index));
    CHECK (wrong.lastStatus() == 401);

    // An absent host is unreachable, not an answer.
    host.setHosting (false);
    guitarrero::HttpResponse response;
    CHECK (! sendThroughSystem (base, { "GET", "index.json", {}, {} }, response));
}

TEST_CASE ("SyncService: an access key is never sent over plain HTTP")
{
    TempFolder mac, phone;
    addSong (mac.folder, "a", "A", 32.0, false);

    juce::PropertiesFile::Options options;
    options.millisecondsBeforeSaving = 0;
    juce::PropertiesFile settings (phone.folder.getChildFile ("settings.xml"), options);

    int connections = 0;
    juce::StreamingSocket listener;
    REQUIRE (listener.createListener (testPort + 5, "127.0.0.1"));
    std::thread watcher ([&]
    {
        if (listener.waitUntilReady (true, 1500) > 0)
            if (std::unique_ptr<juce::StreamingSocket> connection (listener.waitForNextConnection()); connection != nullptr)
                ++connections;
    });

    SyncService client (phone.folder, &settings, {});
    const juce::String key = "kzdd7-dkeee-8r2mk-5536c-af4ee";
    for (const juce::String address : { "127.0.0.1:" + juce::String (testPort + 5), "http://127.0.0.1:" + juce::String (testPort + 5) })
    {
        const auto outcome = syncAndWait (client, address, key);
        CHECK (! outcome.succeeded);
        CHECK (outcome.message.contains ("https://"));
        CHECK (! client.isSyncing());
    }
    watcher.join();
    listener.close();
    CHECK (connections == 0);

    // What was typed is still kept, so it can be corrected.
    CHECK (client.savedCode() == key);

    // An address the app cannot use is reported rather than tried.
    const auto outcome = syncAndWait (client, "studio.local:abc", "123456");
    CHECK (! outcome.succeeded);
    CHECK (outcome.message.containsIgnoreCase ("address"));
}

TEST_CASE ("SyncService: in live mode nothing syncs, even when asked, and nothing is reloaded")
{
    TempFolder mac, phone;
    addSong (mac.folder, "a", "A", 32.0, false);

    SyncService host (mac.folder, nullptr, {});
    host.setHosting (true, testPort + 6);
    REQUIRE (host.isHosting());
    const juce::String address = "127.0.0.1:" + juce::String (testPort + 6);

    bool live = true;
    int reloads = 0;
    SyncService client (phone.folder, nullptr, [&] { ++reloads; });
    client.holdWhile ([&] { return live; });
    CHECK (client.isHeld());

    auto outcome = syncAndWait (client, address, host.pairingCode());
    CHECK (! outcome.succeeded);
    CHECK (outcome.message.containsIgnoreCase ("live mode"));
    CHECK (filesOf (phone.folder).isEmpty());

    // Leaving live mode lets it through.
    live = false;
    outcome = syncAndWait (client, address, host.pairingCode());
    CHECK (outcome.succeeded);
    CHECK (filesOf (phone.folder) == filesOf (mac.folder));
    CHECK (reloads == 1);
}

TEST_CASE ("SyncService: going live stops a sync under way and loads what came only afterwards")
{
    TempFolder mac, phone;
    for (int i = 0; i < 12; ++i)
        addSong (mac.folder, "song-" + juce::String (i).toStdString(), "Song", 32.0, true);

    SyncService host (mac.folder, nullptr, {});
    host.setHosting (true, testPort + 7);
    REQUIRE (host.isHosting());

    bool live = false;
    int reloads = 0;
    SyncService client (phone.folder, nullptr, [&] { ++reloads; });
    client.holdWhile ([&] { return live; });

    SyncService::Outcome outcome;
    bool finished = false;
    int steps = 0;
    client.syncWith ("127.0.0.1:" + juce::String (testPort + 7), host.pairingCode(),
                     [&] (const juce::String&) { live = ++steps >= 2; },     // the player goes live once a file has arrived
                     [&] (SyncService::Outcome result) { outcome = result; finished = true; });
    REQUIRE (pumpUntil ([&] { return finished; }, 30000));

    CHECK (! outcome.succeeded);
    CHECK (outcome.message.containsIgnoreCase ("live mode"));
    CHECK (! filesOf (phone.folder).isEmpty());
    CHECK (filesOf (phone.folder).size() < filesOf (mac.folder).size());
    pump (600);
    CHECK (reloads == 0);

    // Off stage, what had arrived is loaded, and the rest syncs.
    live = false;
    pump (600);
    CHECK (! client.isHeld());
    CHECK (reloads == 1);
    outcome = syncAndWait (client, "127.0.0.1:" + juce::String (testPort + 7), host.pairingCode());
    CHECK (outcome.succeeded);
    CHECK (filesOf (phone.folder) == filesOf (mac.folder));
}

TEST_CASE ("SyncService: a computer in live mode turns syncing devices away and keeps its library as it is")
{
    TempFolder mac, phone;
    addSong (mac.folder, "a", "A", 32.0, false);
    phone.folder.getChildFile ("tones/mine.json").create();
    phone.folder.getChildFile ("tones/mine.json").replaceWithText (R"({ "id": "mine", "name": "Mine" })");

    bool live = true;
    int hostReloads = 0;
    SyncService host (mac.folder, nullptr, [&] { ++hostReloads; });
    host.holdWhile ([&] { return live; });
    host.setHosting (true, testPort + 8);
    REQUIRE (host.isHosting());

    SyncService client (phone.folder, nullptr, {});
    const auto outcome = syncAndWait (client, "127.0.0.1:" + juce::String (testPort + 8), host.pairingCode());
    CHECK (! outcome.succeeded);
    CHECK (outcome.message.containsIgnoreCase ("live mode"));
    CHECK (! mac.folder.getChildFile ("tones/mine.json").exists());
    CHECK (hostReloads == 0);
}

namespace
{
    int songFiles (const juce::File& root, const char* songId)
    {
        return root.getChildFile ("songs").getChildFile (songId).findChildFiles (juce::File::findFiles, true, "*",
                                                                                 juce::File::FollowSymlinks::no).size();
    }

    /// A computer and a phone that each hold something the other does not.
    void fillDiffering (const juce::File& mac, const juce::File& phone)
    {
        addSong (mac, "on-the-mac", "On The Mac", 32.0, false);
        addSong (phone, "on-the-phone", "On The Phone", 32.0, false);
        for (const auto& root : { mac, phone })
            root.getChildFile ("tones/lead.json").create();
        mac.getChildFile ("tones/lead.json").replaceWithText (R"json({ "id": "lead", "name": "Lead (mac)" })json");
        phone.getChildFile ("tones/lead.json").replaceWithText (R"json({ "id": "lead", "name": "Lead (phone)" })json");
    }
}

TEST_CASE ("SyncService: a first sync between libraries that differ waits for the player to choose how it starts")
{
    TempFolder mac, phone;
    fillDiffering (mac.folder, phone.folder);
    const auto macBefore = filesOf (mac.folder), phoneBefore = filesOf (phone.folder);
    const int macSongFiles = songFiles (mac.folder, "on-the-mac");
    REQUIRE (macSongFiles > 0);

    SyncService host (mac.folder, nullptr, {});
    host.setHosting (true, testPort + 9);
    REQUIRE (host.isHosting());
    SyncService client (phone.folder, nullptr, {});
    const juce::String address = "127.0.0.1:" + juce::String (testPort + 9);

    // Asked, again and again, until the player chooses; nothing moves meanwhile.
    for (int i = 0; i < 2; ++i)
    {
        const auto outcome = syncAndWait (client, address, host.pairingCode());
        CHECK (outcome.needsStartChoice);
        CHECK (! outcome.succeeded);
        CHECK (outcome.difference.onlyHere == songFiles (phone.folder, "on-the-phone"));
        CHECK (outcome.difference.onlyOnHost == songFiles (mac.folder, "on-the-mac"));
        CHECK (outcome.difference.different == 1);
        CHECK (filesOf (mac.folder) == macBefore);
        CHECK (filesOf (phone.folder) == phoneBefore);
    }

    // Sending this library makes the server a copy of the phone.
    auto outcome = syncAndWait (client, address, host.pairingCode(), guitarrero::SyncStart::sendThisLibrary);
    CHECK (outcome.succeeded);
    CHECK (filesOf (mac.folder) == phoneBefore);
    CHECK (filesOf (phone.folder) == phoneBefore);
    CHECK (mac.folder.getChildFile (".guitarrero/trash").findChildFiles (juce::File::findFiles, true).size() == macSongFiles);
    CHECK (phone.folder.getChildFile (".guitarrero/conflicts").findChildFiles (juce::File::findFiles, true).size() == 1);

    // From then on it syncs as usual, without asking.
    mac.folder.getChildFile ("tones/new.json").create();
    mac.folder.getChildFile ("tones/new.json").replaceWithText (R"({ "id": "new", "name": "New" })");
    outcome = syncAndWait (client, address, host.pairingCode());
    CHECK (outcome.succeeded);
    CHECK (! outcome.needsStartChoice);
    CHECK (phone.folder.getChildFile ("tones/new.json").existsAsFile());
}

TEST_CASE ("SyncService: taking the server's makes this device a copy of it, even when stopped part way")
{
    TempFolder mac, phone;
    fillDiffering (mac.folder, phone.folder);
    for (int i = 0; i < 6; ++i)
        addSong (mac.folder, "more-" + juce::String (i).toStdString(), "More", 32.0, true);
    const auto macBefore = filesOf (mac.folder);

    SyncService host (mac.folder, nullptr, {});
    host.setHosting (true, testPort + 10);
    REQUIRE (host.isHosting());
    const juce::String address = "127.0.0.1:" + juce::String (testPort + 10);

    // The player chooses, and goes live once a few files have arrived.
    bool live = false;
    SyncService client (phone.folder, nullptr, {});
    client.holdWhile ([&] { return live; });
    SyncService::Outcome outcome;
    bool finished = false;
    int steps = 0;
    client.syncWith (address, host.pairingCode(), [&] (const juce::String&) { live = ++steps >= 3; },
                     [&] (SyncService::Outcome result) { outcome = result; finished = true; },
                     guitarrero::SyncStart::takeServers);
    REQUIRE (pumpUntil ([&] { return finished; }, 30000));
    CHECK (! outcome.succeeded);
    CHECK (filesOf (phone.folder) != macBefore);

    // Later, a sync that was not asked how to start carries on as chosen: the
    // phone's own song is not sent to the server.
    live = false;
    pump (600);
    outcome = syncAndWait (client, address, host.pairingCode());
    CHECK (outcome.succeeded);
    CHECK (filesOf (phone.folder) == macBefore);
    CHECK (filesOf (mac.folder) == macBefore);
    CHECK (! phone.folder.getChildFile ("songs/on-the-phone").exists());
}

TEST_CASE ("SyncService: a first sync asks nothing when one side is empty or both match")
{
    TempFolder mac, phone, copy;
    addSong (mac.folder, "a", "A", 32.0, false);

    SyncService host (mac.folder, nullptr, {});
    host.setHosting (true, testPort + 11);
    REQUIRE (host.isHosting());
    const juce::String address = "127.0.0.1:" + juce::String (testPort + 11);

    // An empty phone simply receives the library.
    SyncService empty (phone.folder, nullptr, {});
    auto outcome = syncAndWait (empty, address, host.pairingCode());
    CHECK (outcome.succeeded);
    CHECK (filesOf (phone.folder) == filesOf (mac.folder));

    // A device that already holds the same library moves nothing.
    addSong (copy.folder, "a", "A", 32.0, false);
    SyncService same (copy.folder, nullptr, {});
    outcome = syncAndWait (same, address, host.pairingCode());
    CHECK (outcome.succeeded);
    CHECK (outcome.message.startsWith ("Already up to date"));

    // Even when told to take the server's, an empty server never empties a device.
    TempFolder bare, full;
    addSong (full.folder, "mine", "Mine", 32.0, false);
    SyncService bareHost (bare.folder, nullptr, {});
    bareHost.setHosting (true, testPort + 12);
    REQUIRE (bareHost.isHosting());
    SyncService fullClient (full.folder, nullptr, {});
    outcome = syncAndWait (fullClient, "127.0.0.1:" + juce::String (testPort + 12), bareHost.pairingCode(),
                           guitarrero::SyncStart::takeServers);
    CHECK (outcome.succeeded);
    CHECK (full.folder.getChildFile ("songs/mine").exists());
    CHECK (bare.folder.getChildFile ("songs/mine").exists());
}

TEST_CASE ("SyncService: on opening, the library catches up with the saved server before the player starts")
{
    TempFolder mac, phone, settingsFolder;
    addSong (mac.folder, "a", "A", 32.0, true);

    SyncService server (mac.folder, nullptr, {});
    server.setHosting (true, testPort + 13);
    REQUIRE (server.isHosting());

    juce::PropertiesFile::Options options;
    options.millisecondsBeforeSaving = -1;
    juce::PropertiesFile settings (settingsFolder.folder.getChildFile ("phone.settings"), options);

    int reloads = 0;
    bool live = false;
    SyncService client (phone.folder, &settings, [&] { ++reloads; });
    client.holdWhile ([&] { return live; });

    // Without a server there is nothing to catch up with.
    client.catchUp();
    CHECK (! client.isCatchingUp());
    CHECK (! client.takeCatchUpOutcome().has_value());

    settings.setValue ("syncHost", "127.0.0.1:" + juce::String (testPort + 13));
    settings.setValue ("syncCode", server.pairingCode());

    // Nor in live mode.
    live = true;
    client.catchUp();
    CHECK (! client.isCatchingUp());
    live = false;

    client.catchUp();
    CHECK (client.isCatchingUp());
    CHECK (client.catchUpProgress().isNotEmpty());
    REQUIRE (pumpUntil ([&] { return ! client.isCatchingUp(); }, 15000));
    CHECK (filesOf (phone.folder) == filesOf (mac.folder));
    CHECK (reloads == 1);

    // Its outcome is handed over once.
    const auto outcome = client.takeCatchUpOutcome();
    REQUIRE (outcome.has_value());
    CHECK (outcome->succeeded);
    CHECK (! client.takeCatchUpOutcome().has_value());
    CHECK (client.catchUpSeconds() == 0.0);
}

TEST_CASE ("SyncService: skipping the catch-up lets the player in while the sync carries on")
{
    TempFolder mac, phone, settingsFolder;
    for (int i = 0; i < 4; ++i)
        addSong (mac.folder, "song-" + juce::String (i).toStdString(), "Song", 32.0, true);

    SyncService server (mac.folder, nullptr, {});
    server.setHosting (true, testPort + 14);
    REQUIRE (server.isHosting());

    juce::PropertiesFile::Options options;
    options.millisecondsBeforeSaving = -1;
    juce::PropertiesFile settings (settingsFolder.folder.getChildFile ("phone.settings"), options);
    settings.setValue ("syncHost", "127.0.0.1:" + juce::String (testPort + 14));
    settings.setValue ("syncCode", server.pairingCode());

    SyncService client (phone.folder, &settings, {});
    client.catchUp();
    REQUIRE (client.isCatchingUp());
    client.skipCatchUp();
    CHECK (! client.isCatchingUp());
    CHECK (client.isSyncing());
    REQUIRE (pumpUntil ([&] { return ! client.isSyncing(); }, 30000));
    CHECK (filesOf (phone.folder) == filesOf (mac.folder));

    // A catch-up while a sync is already running leaves that one to finish.
    TempFolder other;
    addSong (other.folder, "x", "X", 32.0, false);
    SyncService busy (other.folder, &settings, {});
    busy.syncWith (busy.savedHost(), busy.savedCode(), {}, {}, guitarrero::SyncStart::merge);
    busy.catchUp();
    CHECK (! busy.isCatchingUp());
    pumpUntil ([&] { return ! busy.isSyncing(); }, 15000);
}

TEST_CASE ("SyncService: a catch-up with a new server whose library differs asks how to start")
{
    TempFolder mac, phone, settingsFolder;
    fillDiffering (mac.folder, phone.folder);
    const auto phoneBefore = filesOf (phone.folder);

    SyncService server (mac.folder, nullptr, {});
    server.setHosting (true, testPort + 15);
    REQUIRE (server.isHosting());

    juce::PropertiesFile::Options options;
    options.millisecondsBeforeSaving = -1;
    juce::PropertiesFile settings (settingsFolder.folder.getChildFile ("phone.settings"), options);
    settings.setValue ("syncHost", "127.0.0.1:" + juce::String (testPort + 15));
    settings.setValue ("syncCode", server.pairingCode());

    SyncService client (phone.folder, &settings, {});
    client.catchUp();
    REQUIRE (pumpUntil ([&] { return ! client.isCatchingUp(); }, 15000));
    const auto outcome = client.takeCatchUpOutcome();
    REQUIRE (outcome.has_value());
    CHECK (outcome->needsStartChoice);
    CHECK (filesOf (phone.folder) == phoneBefore);

    // The player's answer starts it, and is kept with the settings until it completes.
    client.catchUp (guitarrero::SyncStart::takeServers);
    CHECK (settings.getValue ("syncStart-127-0-0-1") == "take");
    REQUIRE (pumpUntil ([&] { return ! client.isCatchingUp(); }, 15000));
    CHECK (client.takeCatchUpOutcome()->succeeded);
    CHECK (filesOf (phone.folder) == filesOf (mac.folder));
    CHECK (! settings.containsKey ("syncStart-127-0-0-1"));
}

// --- Controller ------------------------------------------------------------------------------

TEST_CASE ("Controller: starts on the first song with the player's usual tones")
{
    Rig rig;
    auto& controller = *rig.controller;

    CHECK (controller.songList().size() == 3);
    CHECK (controller.songIndex() == 0);
    CHECK (controller.hasSong());
    CHECK (controller.song().id == "song-1");
    CHECK (controller.currentSetlistName() == "All songs");

    // A song nobody has set up yet gets the first tones of the library.
    REQUIRE (controller.tones().slotTone (0) != nullptr);
    CHECK (controller.tones().slotTone (3) != nullptr);
    CHECK (controller.tones().liveSlot() == 0);
    CHECK (controller.session().rack().isSlotUsed (0));
    CHECK (! controller.playhead().isPlaying());

    controller.selectSong (2);
    CHECK (controller.song().id == "song-3");
    controller.selectSongById ("song-2");
    CHECK (controller.songIndex() == 1);

    // Out of range means no song: the app is then just an amp.
    controller.selectSong (99);
    CHECK (! controller.hasSong());
    CHECK (controller.songIndex() == -1);
    CHECK (controller.tones().slotTone (0) != nullptr);
    controller.playhead().togglePlay();
    runAudio (*rig.host, 0.1);
    CHECK (! controller.playhead().isPlaying());
}

TEST_CASE ("Controller: tapping a pad plays from it, and again jumps at the bar line")
{
    Rig rig;
    auto& controller = *rig.controller;

    controller.playhead().padTapped (8.0);
    runAudio (*rig.host, 0.25);
    CHECK (controller.playhead().isPlaying());
    CHECK_NEAR (controller.playhead().position(), 8.5, 0.1);

    controller.playhead().padTapped (16.0);
    runAudio (*rig.host, 0.25);
    CHECK (controller.playhead().position() < 12.0);            // still in the bar it was in
    CHECK (controller.session().transport().hasPendingSeek());
    runAudio (*rig.host, 1.75);                      // past the bar line at beat 12
    CHECK (controller.playhead().position() > 16.0);
    CHECK (controller.playhead().position() < 18.0);

    controller.playhead().togglePlay();
    runAudio (*rig.host, 0.1);
    CHECK (! controller.playhead().isPlaying());
    controller.playhead().togglePlay();
    runAudio (*rig.host, 0.1);
    CHECK (controller.playhead().isPlaying());

}

TEST_CASE ("Controller: a range is picked apart from the loop, which only goes round it when turned on")
{
    Rig rig;
    auto& controller = *rig.controller;
    auto& transport = controller.session().transport();

    // No range, no loop.
    CHECK (! controller.playhead().hasRange());
    controller.playhead().setLoopEnabled (true);
    CHECK (! controller.playhead().isLoopEnabled());

    // A range on its own leaves playback going straight through it.
    controller.playhead().setRange ({ 0.0, 4.0 });
    CHECK (controller.playhead().hasRange());
    CHECK (! controller.playhead().isLoopEnabled());
    controller.playhead().play (0.0);
    runAudio (*rig.host, 2.5);                       // 5 beats at 120 bpm
    CHECK (controller.playhead().position() > 4.0);
    CHECK (! transport.isLoopEnabled());

    // Turned on, the loop goes round it.
    controller.playhead().setLoopEnabled (true);
    CHECK (controller.playhead().isLoopEnabled());
    controller.playhead().play (0.0);
    runAudio (*rig.host, 2.5);
    CHECK (transport.isLoopEnabled());
    CHECK (controller.playhead().position() < 4.0);

    // Another range keeps the loop on and goes round that one instead.
    controller.playhead().setRange ({ 8.0, 12.0 });
    CHECK (controller.playhead().isLoopEnabled());
    runAudio (*rig.host, 0.05);
    CHECK_NEAR (transport.loop().start, 8.0, 1e-9);
    CHECK_NEAR (transport.loop().end, 12.0, 1e-9);

    // Off again, the range stays.
    controller.playhead().setLoopEnabled (false);
    runAudio (*rig.host, 0.05);
    CHECK (controller.playhead().hasRange());
    CHECK (! transport.isLoopEnabled());

    // Cleared, there is neither; and a new song starts with neither.
    controller.playhead().setLoopEnabled (true);
    controller.playhead().setRange ({});
    CHECK (! controller.playhead().hasRange());
    CHECK (! controller.playhead().isLoopEnabled());
    runAudio (*rig.host, 0.05);
    CHECK (! transport.isLoopEnabled());
    controller.playhead().setRange ({ 4.0, 8.0 });
    controller.playhead().setLoopEnabled (true);
    controller.selectSong (1);
    CHECK (! controller.playhead().hasRange());
    CHECK (! controller.playhead().isLoopEnabled());

    // A range is kept within the song.
    controller.playhead().setRange ({ -4.0, 1.0e6 });
    CHECK_NEAR (controller.playhead().range().start, 0.0, 1e-9);
    CHECK_NEAR (controller.playhead().range().end, controller.song().lengthBeats, 1e-9);
    controller.playhead().stop();
    runAudio (*rig.host, 0.05);
}

TEST_CASE ("Controller: the range can be given to a tone, with the loop on or off")
{
    Rig rig;
    auto& controller = *rig.controller;

    // Without a range there is nothing to give.
    CHECK (! controller.arranger().giveRangeTo (1));
    CHECK (controller.songData().switches.empty());

    controller.playhead().setRange ({ 8.0, 16.0 });
    CHECK (! controller.playhead().isLoopEnabled());
    REQUIRE (controller.arranger().giveRangeTo (2));
    const auto& switches = controller.songData().switches;
    CHECK (guitarrero::slotAt (switches, 4.0) == 0);
    CHECK (guitarrero::slotAt (switches, 8.0) == 2);
    CHECK (guitarrero::slotAt (switches, 15.9) == 2);
    CHECK (guitarrero::slotAt (switches, 16.0) == 0);

    // Played inside the range, the song now switches to it by itself.
    controller.playhead().setLoopEnabled (true);
    controller.playhead().play (8.0);
    runAudio (*rig.host, 0.3);
    CHECK (controller.tones().liveSlot() == 2);

    // Given again, the newer tone wins, and is heard at once.
    REQUIRE (controller.arranger().giveRangeTo (1));
    CHECK (controller.tones().liveSlot() == 1);
    CHECK (guitarrero::slotsIn (controller.songData().switches, { 8.0, 16.0 }) == std::vector<int> { 1 });
    controller.playhead().stop();
    runAudio (*rig.host, 0.05);

    // Not to an empty slot.
    controller.tones().assignTone (3, {});
    CHECK (! controller.arranger().giveRangeTo (3));

    // And it is kept with the song.
    rig.stop();
    Library reopened (rig.temp.folder);
    reopened.scan();
    CHECK (guitarrero::slotAt (reopened.loadUserData ("song-1").switches, 10.0) == 1);
}

TEST_CASE ("Controller: the range can be left silent, and given back to a tone")
{
    Rig rig;
    auto& controller = *rig.controller;
    CHECK (! controller.arranger().giveRangeTo (guitarrero::silentSlot));     // no range yet

    controller.playhead().setRange ({ 8.0, 16.0 });
    controller.playhead().setLoopEnabled (true);
    REQUIRE (controller.arranger().giveRangeTo (2));
    CHECK (controller.arranger().rangePlays (2));
    CHECK (! controller.arranger().rangePlays (1));
    CHECK (! controller.arranger().rangePlays (guitarrero::silentSlot));

    // Silenced while playing inside it: the guitar goes quiet at once, and the song carries on after it.
    controller.playhead().play (8.0);
    runAudio (*rig.host, 0.3);
    CHECK (controller.tones().liveSlot() == 2);
    REQUIRE (controller.arranger().giveRangeTo (guitarrero::silentSlot));
    CHECK (controller.arranger().rangePlays (guitarrero::silentSlot));
    CHECK (controller.tones().liveSlot() == guitarrero::ToneRack::noSlot);
    const auto& switches = controller.songData().switches;
    CHECK (guitarrero::slotAt (switches, 7.9) == 0);
    CHECK (guitarrero::slotAt (switches, 12.0) == guitarrero::silentSlot);
    CHECK (guitarrero::slotAt (switches, 16.0) == 0);

    // Round the loop it stays silent; given to a tone again, that tone is heard.
    runAudio (*rig.host, 0.5);
    CHECK (controller.tones().liveSlot() == guitarrero::ToneRack::noSlot);
    REQUIRE (controller.arranger().giveRangeTo (1));
    CHECK (controller.tones().liveSlot() == 1);
    CHECK (controller.arranger().rangePlays (1));
    controller.playhead().stop();
    runAudio (*rig.host, 0.05);
}

TEST_CASE ("Controller: the guitar fades in or out across the range, and back to full")
{
    Rig rig;
    auto& controller = *rig.controller;
    using Fade = Arranger::Fade;
    CHECK (! controller.arranger().fadeRange (Fade::in));                   // no range yet
    CHECK (! controller.arranger().rangeFades (Fade::none));

    controller.mixer().setSlotFader (0, 0.5f);
    controller.playhead().setRange ({ 8.0, 16.0 });                        // the loop is off: fades do not need it
    CHECK (controller.arranger().rangeFades (Fade::none));
    REQUIRE (controller.arranger().fadeRange (Fade::in));
    CHECK (controller.arranger().rangeFades (Fade::in));
    CHECK (! controller.arranger().rangeFades (Fade::out));
    const auto& volume = controller.songData().volume;
    CHECK_NEAR (guitarrero::valueAt (volume, 4.0, guitarrero::fullVolume, false), 1.0, 1e-6);
    CHECK_NEAR (guitarrero::valueAt (volume, 12.0, guitarrero::fullVolume, false), 0.5, 1e-6);
    CHECK_NEAR (guitarrero::valueAt (volume, 16.0, guitarrero::fullVolume, false), 1.0, 1e-6);
    CHECK_NEAR (controller.mixer().slotFader (0), 0.5, 1e-6);           // the faders stay where they were
    CHECK_NEAR (controller.mixer().guitarFader(), 1.0, 1e-6);

    // Turned round, and then put back to full: nothing is left of it.
    REQUIRE (controller.arranger().fadeRange (Fade::out));
    CHECK (controller.arranger().rangeFades (Fade::out));
    REQUIRE (controller.arranger().fadeRange (Fade::none));
    CHECK (controller.songData().volume.empty());

    // Kept with the song, and cleared with the rest of its automation.
    REQUIRE (controller.arranger().fadeRange (Fade::out));
    rig.stop();
    rig.start();
    rig.controller->selectSong (0);
    CHECK (guitarrero::fadesAcross (rig.controller->songData().volume, { 8.0, 16.0 }, 1.0f, 0.0f));
    rig.controller->arranger().clearAutomation();
    CHECK (rig.controller->songData().volume.empty());
}

TEST_CASE ("Controller: a pad's level is held across it, or across the whole range it lies in")
{
    Rig rig;
    auto& controller = *rig.controller;
    const guitarrero::BeatRange pad { 4.0, 8.0 };

    // With no range, a pad is turned down on its own and the rest of the song stays at full.
    CHECK (controller.arranger().levelStretchFor (pad).start == 4.0);
    CHECK (controller.arranger().levelStretchFor (pad).end == 8.0);
    CHECK_NEAR (controller.arranger().volumeAt (pad), 1.0, 1e-6);
    REQUIRE (controller.arranger().setVolumeAcross (pad, 0.5f));
    const auto& volume = controller.songData().volume;
    CHECK_NEAR (controller.arranger().volumeAt (pad), 0.5, 1e-6);
    CHECK (guitarrero::fadesAcross (volume, pad, 0.5f, 0.5f));
    CHECK_NEAR (guitarrero::valueAt (volume, 2.0, guitarrero::fullVolume, false), 1.0, 1e-6);
    CHECK_NEAR (guitarrero::valueAt (volume, 8.0, guitarrero::fullVolume, false), 1.0, 1e-6);

    // A pad inside the range stands for the whole range, looped or not; one outside it is still on its own.
    controller.playhead().setRange ({ 0.0, 16.0 });
    const auto stretch = controller.arranger().levelStretchFor (pad);
    CHECK (stretch.start == 0.0);
    CHECK (stretch.end == 16.0);
    CHECK (controller.arranger().levelStretchFor ({ 16.0, 20.0 }).start == 16.0);
    REQUIRE (controller.arranger().setVolumeAcross (stretch, 0.25f));
    CHECK (guitarrero::fadesAcross (controller.songData().volume, { 0.0, 16.0 }, 0.25f, 0.25f));

    // A level replaces a fade, and back at full nothing is left of it.
    REQUIRE (controller.arranger().fadeRange (Arranger::Fade::in));
    REQUIRE (controller.arranger().setVolumeAcross (stretch, 1.0f));
    CHECK (controller.songData().volume.empty());
}

TEST_CASE ("Controller: a fade across the range reaches the song that is playing")
{
    Rig rig;
    auto& controller = *rig.controller;
    controller.playhead().setRange ({ 0.0, 8.0 });
    REQUIRE (controller.arranger().fadeRange (Arranger::Fade::in));
    controller.playhead().play (0.0);
    runAudio (*rig.host, 0.2);

    const auto song = controller.session().song();
    REQUIRE (song != nullptr);
    REQUIRE (song->automation != nullptr);
    CHECK (guitarrero::fadesAcross (song->automation->volume, { 0.0, 8.0 }, 0.0f, 1.0f));
}

TEST_CASE ("Controller: a control's lane is drawn across a stretch, one undo step at a time, and kept with the song")
{
    Rig rig;
    auto& controller = *rig.controller;
    const Arranger::Lane gain { 0, "amp.gain" };
    const float base = controller.tones().slotTone (0)->get ("amp.gain");
    CHECK (controller.arranger().laneExists (gain));
    CHECK (! controller.arranger().laneExists ({ 0, "shimmer.depth" }));
    CHECK (! controller.arranger().laneExists ({ 3, "nothing.here" }));
    CHECK (controller.arranger().laneName (gain).containsIgnoreCase ("gain"));
    CHECK_NEAR (controller.arranger().laneBase (gain), base, 1e-6);
    CHECK (controller.arranger().laneSteps (gain) == 0);
    CHECK (controller.arranger().laneSteps ({ 0, "amp.on" }) == 2);
    CHECK (controller.arranger().laneReading ({}, 1.0f) == "0.0 dB");
    CHECK (controller.arranger().lanesIn ({ 0.0, 64.0 }).empty());

    REQUIRE (controller.arranger().drawLane (gain, { 8.0, 16.0 }, { { 8.0, 0.2f }, { 16.0, 0.9f } }));
    const auto points = controller.arranger().lanePoints (gain);
    CHECK_NEAR (guitarrero::valueAt (points, 4.0, base, false), base, 1e-6);
    CHECK_NEAR (guitarrero::valueAt (points, 12.0, base, false), 0.55, 1e-5);
    CHECK_NEAR (guitarrero::valueAt (points, 16.0, base, false), base, 1e-6);
    CHECK (controller.arranger().lanesIn ({ 8.0, 12.0 }) == std::vector<Arranger::Lane> { gain });
    CHECK (controller.arranger().lanesIn ({ 20.0, 24.0 }).empty());
    CHECK (controller.arranger().anyControlMovesIn ({ 12.0, 13.0 }));
    CHECK (! controller.arranger().anyControlMovesIn ({ 0.0, 8.0 }));

    // The song that plays has it at once.
    const auto song = controller.session().song();
    REQUIRE (song != nullptr);
    CHECK (song->automation->lanes.size() == 1);

    // The volume is a lane like any other, sitting beside the fades.
    REQUIRE (controller.arranger().drawLane ({}, { 0.0, 4.0 }, { { 0.0, 0.0f }, { 2.0, 1.0f } }));
    CHECK (controller.arranger().lanesIn ({ 0.0, 16.0 }).size() == 2);
    CHECK (! controller.arranger().anyControlMovesIn ({ 0.0, 4.0 }));      // the volume has its own drawing on the pads
    controller.playhead().setRange ({ 0.0, 4.0 });
    CHECK (! controller.arranger().rangeFades (Arranger::Fade::in));

    // Each drawing is one step: undone, then the reset of the lane takes it out.
    REQUIRE (controller.undo());
    CHECK (controller.songData().volume.empty());
    REQUIRE (controller.arranger().resetLane (gain, { 8.0, 16.0 }));
    CHECK (controller.songData().lanes.empty());
    REQUIRE (controller.undo());
    CHECK (controller.songData().lanes.size() == 1);

    // Points set one by one, and none left takes the lane out.
    auto edited = controller.arranger().lanePoints (gain);
    const int added = guitarrero::addPoint (edited, 10.0, base, false, { 8.0, 16.0 });
    guitarrero::movePoint (edited, added, 10.0, 1.0f);
    REQUIRE (controller.arranger().setLanePoints (gain, edited));
    CHECK_NEAR (guitarrero::valueAt (controller.arranger().lanePoints (gain), 10.0, base, false), 1.0, 1e-6);

    // Not while a take records.
    controller.setMode (Controller::Mode::playback);
    controller.playhead().setTakeRecording (true);
    CHECK (! controller.arranger().drawLane (gain, { 0.0, 4.0 }, { { 0.0, 0.5f } }));
    controller.playhead().setTakeRecording (false);

    rig.stop();
    Library reopened (rig.temp.folder);
    reopened.scan();
    const auto saved = reopened.loadUserData ("song-1");
    REQUIRE (saved.findLane (0, "amp.gain") != nullptr);
    CHECK_NEAR (guitarrero::valueAt (saved.findLane (0, "amp.gain")->points, 10.0, base, false), 1.0, 1e-6);

    rig.start();
    rig.controller->selectSong (0);
    REQUIRE (rig.controller->arranger().setLanePoints (gain, {}));
    CHECK (rig.controller->songData().lanes.empty());
}

TEST_CASE ("Controller: bars are added to and taken from the end of a song, and the range coloured, kept with the song")
{
    Rig rig;
    auto& controller = *rig.controller;
    CHECK_NEAR (controller.song().lengthBeats, 32.0, 1e-9);
    CHECK (controller.arranger().rangeColour() == guitarrero::noColour);       // no range yet

    // Longer: the last section carries on, and the song that plays is as long.
    REQUIRE (controller.arranger().setSongLength (40.0));
    CHECK_NEAR (controller.song().lengthBeats, 40.0, 1e-9);
    CHECK (controller.song().sections.size() == 2);
    REQUIRE (controller.session().song() != nullptr);
    CHECK_NEAR (controller.session().song()->lengthBeats, 40.0, 1e-9);
    CHECK (! controller.arranger().setSongLength (40.0));                       // nothing to change

    // The range takes a colour, cutting the chorus where it starts.
    controller.playhead().setRange ({ 20.0, 40.0 });
    CHECK (controller.arranger().rangeColour() == 0xe8a016u);
    REQUIRE (controller.arranger().colourRange (0x009c44));
    CHECK (controller.arranger().rangeColour() == 0x009c44u);
    REQUIRE (controller.song().sections.size() == 3);
    CHECK (controller.song().sections[2].name == "Chorus");
    CHECK_NEAR (controller.song().sections[2].beat, 20.0, 1e-9);
    CHECK (! controller.arranger().colourRange (0x009c44));                     // already that colour

    // Shorter: the range keeps within the song, and each change is a step to undo.
    REQUIRE (controller.arranger().setSongLength (28.0));
    CHECK_NEAR (controller.playhead().range().end, 28.0, 1e-9);
    REQUIRE (controller.undo());
    CHECK_NEAR (controller.song().lengthBeats, 40.0, 1e-9);
    REQUIRE (controller.undo());
    CHECK (controller.song().sections.size() == 2);
    REQUIRE (controller.redo());
    CHECK (controller.song().sections.size() == 3);

    // Not while a take records.
    controller.setMode (Controller::Mode::playback);
    controller.playhead().setTakeRecording (true);
    CHECK (! controller.arranger().setSongLength (44.0));
    controller.playhead().setTakeRecording (false);

    // Saved with the song's data; the song as imported stays as it was.
    rig.stop();
    Library reopened (rig.temp.folder);
    reopened.scan();
    const auto saved = reopened.loadUserData ("song-1");
    REQUIRE (saved.structure.has_value());
    CHECK_NEAR (saved.structure->lengthBeats, 40.0, 1e-9);
    CHECK_NEAR (reopened.findSong ("song-1")->lengthBeats, 32.0, 1e-9);

    rig.start();
    rig.controller->selectSong (0);
    CHECK_NEAR (rig.controller->song().lengthBeats, 40.0, 1e-9);
    CHECK (rig.controller->song().sections.size() == 3);
}

TEST_CASE ("Controller: bars added to the end of a song while it plays are played before it stops")
{
    Rig rig;
    auto& controller = *rig.controller;
    REQUIRE (controller.hasSong());
    CHECK_NEAR (controller.song().lengthBeats, 32.0, 1e-9);

    controller.playhead().padTapped (28.0);
    runAudio (*rig.host, 0.5);
    REQUIRE (controller.playhead().isPlaying());

    REQUIRE (controller.arranger().setSongLength (40.0));
    runAudio (*rig.host, 3.0);                       // past where the song used to end
    CHECK (controller.playhead().isPlaying());
    CHECK_NEAR (controller.playhead().position(), 35.0, 0.2);

    runAudio (*rig.host, 3.0);                       // and it stops at the new end
    CHECK (! controller.playhead().isPlaying());
}

TEST_CASE ("Controller: the range steps on and back by its own length, in whole bars, to work phrase by phrase")
{
    Rig rig;
    auto& controller = *rig.controller;
    CHECK (! controller.playhead().stepRange (1));                          // no range yet
    controller.playhead().setRange ({ 8.0, 16.0 });
    controller.playhead().setLoopEnabled (true);
    REQUIRE (controller.playhead().stepRange (1));
    CHECK_NEAR (controller.playhead().range().start, 16.0, 1e-9);
    CHECK_NEAR (controller.playhead().range().end, 24.0, 1e-9);
    CHECK (controller.playhead().isLoopEnabled());                          // the loop goes with it
    REQUIRE (controller.playhead().stepRange (-1));
    REQUIRE (controller.playhead().stepRange (-1));
    CHECK_NEAR (controller.playhead().range().start, 0.0, 1e-9);
    CHECK (! controller.playhead().stepRange (-1));                         // nothing before the song

    // Cut short at the end of the song, and nothing after it.
    controller.playhead().setRange ({ 20.0, 28.0 });
    REQUIRE (controller.playhead().stepRange (1));
    CHECK_NEAR (controller.playhead().range().start, 28.0, 1e-9);
    CHECK_NEAR (controller.playhead().range().end, controller.song().lengthBeats, 1e-9);
    CHECK (! controller.playhead().stepRange (1));
}

TEST_CASE ("Controller: a tone can be taken out of a song, the bars it played going silent")
{
    Rig rig;
    auto& controller = *rig.controller;
    const auto second = controller.tones().slotTone (1)->id;
    controller.mixer().setSlotFader (1, 0.5f);
    controller.document().edit ([] (guitarrero::SongUserData& data) { data.switches = { { 8.0, 1 }, { 16.0, 0 } }; });
    controller.playhead().play (8.0);
    runAudio (*rig.host, 0.3);
    CHECK (controller.tones().liveSlot() == 1);

    // Out of the song, and quiet at once where it was playing; the tone itself stays in the library.
    REQUIRE (controller.tones().removeSlot (1));
    CHECK (controller.tones().slotTone (1) == nullptr);
    CHECK_NEAR (controller.mixer().slotFader (1), 1.0, 1e-6);
    CHECK (! controller.session().rack().isSlotUsed (1));
    CHECK (controller.tones().liveSlot() == guitarrero::ToneRack::noSlot);
    CHECK (guitarrero::slotAt (controller.songData().switches, 10.0) == guitarrero::silentSlot);
    CHECK (guitarrero::slotAt (controller.songData().switches, 16.0) == 0);
    CHECK (rig.library->findTone (second) != nullptr);
    CHECK (! controller.tones().removeSlot (1));                  // nothing left there to take out

    // Past its bars the song plays on as before.
    controller.playhead().stop();
    controller.playhead().play (16.0);
    runAudio (*rig.host, 0.3);
    CHECK (controller.tones().liveSlot() == 0);
    controller.playhead().stop();
    runAudio (*rig.host, 0.05);

    // And it is kept with the song.
    rig.stop();
    Library reopened (rig.temp.folder);
    reopened.scan();
    const auto saved = reopened.loadUserData ("song-1");
    CHECK (guitarrero::slotAt (saved.switches, 10.0) == guitarrero::silentSlot);
    CHECK (saved.slots.size() < 2 || saved.slots[1].tone.empty());
}

TEST_CASE ("Controller: the groups' levels belong to the setlist, the same in every song of it")
{
    Rig rig;
    auto& controller = *rig.controller;
    const auto setId = rig.library->createSetlist ("Niceto");
    auto setlist = *rig.library->findSetlist (setId);
    setlist.songs = { "song-1", "song-2" };
    rig.library->saveSetlist (setlist);
    controller.libraryEdited();

    controller.selectSetlist (setId);
    CHECK_NEAR (controller.mixer().guitarFader(), 1.0, 1e-6);
    controller.mixer().setGuitarFader (0.5f);
    controller.mixer().setBackingFader (0.25f);

    // Another song of the set plays at the same levels.
    controller.selectSong (1);
    CHECK_NEAR (controller.mixer().guitarFader(), 0.5, 1e-6);
    CHECK_NEAR (controller.session().rack().getLevel(), 0.5, 1e-6);
    CHECK_NEAR (controller.session().stems().getLevel(), 0.25, 1e-6);

    // Leaving the set saves them with it; the whole library has levels of its own.
    controller.selectSetlist ({});
    CHECK_NEAR (rig.library->findSetlist (setId)->guitarLevel, 0.5, 1e-6);
    CHECK_NEAR (rig.library->findSetlist (setId)->backingLevel, 0.25, 1e-6);
    controller.selectSetlist (setId);
    CHECK_NEAR (controller.session().rack().getLevel(), 0.5, 1e-6);

    // And they are on disk for the next time, with the songs' own data left alone.
    rig.stop();
    Library reopened (rig.temp.folder);
    reopened.scan();
    CHECK_NEAR (reopened.findSetlist (setId)->guitarLevel, 0.5, 1e-6);
}

TEST_CASE ("Controller: the master starts at unity and moves everything that goes out, whatever the setlist")
{
    Rig rig;
    auto& controller = *rig.controller;
    CHECK_NEAR (controller.mixer().masterFader(), 1.0, 1e-6);
    CHECK_NEAR (controller.session().masterLevel(), 1.0, 1e-6);

    controller.mixer().setMasterFader (0.5f);
    CHECK_NEAR (controller.session().masterLevel(), 0.5, 1e-6);

    // It is not one of the levels a setlist keeps.
    const auto setId = rig.library->createSetlist ("Niceto");
    controller.libraryEdited();
    controller.selectSetlist (setId);
    CHECK_NEAR (controller.mixer().masterFader(), 0.5, 1e-6);
    CHECK_NEAR (controller.session().masterLevel(), 0.5, 1e-6);

    controller.mixer().setMasterFader (9.0f);
    CHECK_NEAR (controller.mixer().masterFader(), 4.0, 1e-6);
}

TEST_CASE ("Controller: a tone can be moved to another slot or copied into one")
{
    Rig rig;
    auto& controller = *rig.controller;
    const auto first = controller.tones().slotTone (0)->id, second = controller.tones().slotTone (1)->id;
    controller.mixer().setSlotFader (1, 0.5f);
    controller.document().edit ([] (guitarrero::SongUserData& data) { data.switches = { { 8.0, 1 } }; });
    controller.tones().selectSlot (1);

    // Swapped: the tones change places and the song still plays each where it did.
    REQUIRE (controller.tones().moveSlot (1, 0));
    CHECK (controller.tones().slotTone (0)->id == second);
    CHECK (controller.tones().slotTone (1)->id == first);
    CHECK_NEAR (controller.mixer().slotFader (0), 0.5, 1e-6);
    CHECK (controller.tones().liveSlot() == 0);                 // the tone that was playing still is
    CHECK (guitarrero::slotAt (controller.songData().switches, 4.0) == 1);
    CHECK (guitarrero::slotAt (controller.songData().switches, 8.0) == 0);

    // Moved to an empty slot.
    controller.tones().assignTone (3, {});
    REQUIRE (controller.tones().moveSlot (0, 3));
    CHECK (controller.tones().slotTone (0) == nullptr);
    CHECK (controller.tones().slotTone (3)->id == second);
    CHECK (! controller.tones().moveSlot (0, 2));               // nothing to move

    // Copied: a tone of its own in the library, which can be changed apart from the original.
    const auto tonesBefore = rig.library->tones().size();
    REQUIRE (controller.tones().duplicateSlot (3, 0));
    CHECK (rig.library->tones().size() == tonesBefore + 1);
    REQUIRE (controller.tones().slotTone (0) != nullptr);
    CHECK (controller.tones().slotTone (0)->id != second);
    CHECK (controller.tones().slotTone (0)->name == controller.tones().slotTone (3)->name + " copy");
    CHECK_NEAR (controller.mixer().slotFader (0), 0.5, 1e-6);
}

TEST_CASE ("Controller: when a song plays through, it stops and stays on it")
{
    Rig rig;
    auto& controller = *rig.controller;
    controller.playhead().play (31.0);                          // the song is 32 beats long
    runAudio (*rig.host, 0.8);
    CHECK (! controller.playhead().isPlaying());
    CHECK (controller.songIndex() == 0);
    CHECK (controller.song().id == "song-1");
}

TEST_CASE ("Controller: a setlist sets the order and can be edited while it is current")
{
    Rig rig;
    auto& controller = *rig.controller;
    auto& library = *rig.library;

    const auto id = library.createSetlist ("Gig");
    auto setlist = *library.findSetlist (id);
    setlist.songs = { "song-3", "song-1" };
    library.saveSetlist (setlist);

    controller.selectSetlist (id);
    CHECK (controller.currentSetlistName() == "Gig");
    REQUIRE (controller.songList().size() == 2);
    CHECK (controller.song().id == "song-3");
    CHECK (controller.programFor (0) == 1);
    CHECK (controller.programFor (1) == 2);

    // Move the current song down; it stays current at its new place.
    controller.selectSong (0);
    std::swap (setlist.songs[0], setlist.songs[1]);
    library.saveSetlist (setlist);
    controller.libraryEdited();
    CHECK (controller.song().id == "song-3");
    CHECK (controller.songIndex() == 1);

    // Take it out of the setlist altogether: the first remaining song takes over.
    setlist.songs = { "song-1" };
    library.saveSetlist (setlist);
    controller.libraryEdited();
    CHECK (controller.song().id == "song-1");
    CHECK (controller.songIndex() == 0);

    // Deleting the setlist falls back to every song.
    library.deleteSetlist (id);
    controller.selectSetlist ({});
    CHECK (controller.songList().size() == 3);
}

TEST_CASE ("Controller: a song's own program change is shown, and positions it displaces are not")
{
    Rig rig;
    auto& controller = *rig.controller;

    controller.selectSong (2);
    controller.document().edit ([] (guitarrero::SongUserData& data) { data.programChange = 1; });
    rig.stop();
    rig.start();

    auto& again = *rig.controller;
    CHECK (again.programFor (2) == 1);               // its own
    CHECK (again.programFor (0) == 0);               // position 1 now belongs to song 3
    CHECK (again.programFor (1) == 2);
    CHECK (again.programFor (9) == 0);
}

TEST_CASE ("Controller: a song answers to the program change it was imported with until the player gives it another")
{
    Rig rig;
    rig.stop();

    const auto file = rig.temp.folder.getChildFile ("songs/song-3/song.json");
    guitarrero::Song song;
    REQUIRE (guitarrero::parseSong (file.loadFileAsString().toStdString(), song));
    song.programChange = 1;
    file.replaceWithText (juce::String (guitarrero::toJson (song)));
    rig.start();

    CHECK (rig.controller->programFor (2) == 1);     // the import's
    CHECK (rig.controller->programFor (0) == 0);     // position 1 now belongs to song 3
    CHECK (rig.controller->programFor (1) == 2);

    rig.controller->selectSong (2);
    CHECK (rig.controller->song().programChange == 1);
    rig.controller->document().edit ([] (guitarrero::SongUserData& data) { data.programChange = 7; });
    rig.stop();
    rig.start();
    CHECK (rig.controller->programFor (2) == 7);     // the player's
    CHECK (rig.controller->programFor (0) == 1);

    rig.controller->selectSong (2);
    rig.controller->document().edit ([] (guitarrero::SongUserData& data) { data.programChange = 0; });
    rig.stop();
    rig.start();
    CHECK (rig.controller->programFor (2) == 1);     // back to the import's
}

TEST_CASE ("Controller: a control moved by the player edits the tone, in the rack and in the library")
{
    Rig rig;
    auto& controller = *rig.controller;
    const std::string toneId = controller.tones().slotTone (0)->id;
    const float original = controller.tones().slotTone (0)->get ("amp.gain");
    const float masterBefore = controller.tones().slotTone (0)->get ("amp.master");

    controller.tones().moveControl (0, "amp.gain", 0.9f);
    CHECK_NEAR (controller.tones().controlValue (0, "amp.gain"), 0.9, 1e-6);
    CHECK_NEAR (rig.library->findTone (toneId)->get ("amp.gain"), 0.9, 1e-6);
    CHECK (controller.songData().lanes.empty());

    // Even while the song plays, it is the tone that changes, not the song.
    controller.playhead().padTapped (0.0);
    runAudio (*rig.host, 0.6);
    controller.tones().moveControl (0, "amp.master", 0.8f);
    runAudio (*rig.host, 0.6);
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);
    CHECK_NEAR (rig.library->findTone (toneId)->get ("amp.master"), 0.8, 1e-6);
    CHECK (masterBefore != 0.8f);
    CHECK (controller.songData().lanes.empty());

    // The edited tone is written to disk when the app closes.
    rig.stop();
    Library reopened (rig.temp.folder);
    reopened.scan();
    CHECK_NEAR (reopened.findTone (toneId)->get ("amp.gain"), 0.9, 1e-6);
    CHECK (original != 0.9f);
}

TEST_CASE ("Controller: slots can be given other tones, emptied and levelled")
{
    Rig rig;
    auto& controller = *rig.controller;
    const auto lead = rig.library->createTone ("Lead", "boogie-mark");
    controller.libraryEdited();

    controller.tones().assignTone (1, lead);
    REQUIRE (controller.tones().slotTone (1) != nullptr);
    CHECK (controller.tones().slotTone (1)->id == lead);

    controller.tones().assignTone (3, {});
    CHECK (controller.tones().slotTone (3) == nullptr);
    CHECK (! controller.session().rack().isSlotUsed (3));
    controller.tones().selectSlot (3);                       // an empty slot cannot be made live
    CHECK (controller.tones().liveSlot() == 0);

    controller.mixer().setSlotFader (1, 0.5f);
    CHECK_NEAR (controller.mixer().slotFader (1), 0.5, 1e-6);
    CHECK_NEAR (controller.session().rack().fader (1), 0.5, 1e-6);

    // The group fader moves every tone, each keeping its own level under it.
    CHECK_NEAR (controller.mixer().guitarFader(), 1.0, 1e-6);
    controller.mixer().setGuitarFader (0.5f);
    CHECK_NEAR (controller.mixer().guitarFader(), 0.5, 1e-6);
    CHECK_NEAR (controller.session().rack().getLevel(), 0.5, 1e-6);
    CHECK_NEAR (controller.mixer().slotFader (1), 0.5, 1e-6);
    CHECK_NEAR (controller.session().rack().fader (1), 0.5, 1e-6);
    controller.tones().assignTone (2, lead);                 // the song goes to the session again: the group still holds
    CHECK_NEAR (controller.session().rack().getLevel(), 0.5, 1e-6);
    controller.mixer().setGuitarFader (1.0f);

    // Give the tone another amp and an extra block while it sits in the slot: the slot gets a new chain.
    const auto before = controller.tones().slotChain (1);
    controller.tones().editTone (lead, [] (guitarrero::Tone& t)
    {
        t.findBlock ("amp")->choice = "clean-twin";
        t.chain.push_back (guitarrero::makeBlock (*guitarrero::findBlockType ("delay"), t));
    });
    CHECK (rig.library->findTone (lead)->firstOfType ("amp")->choice == "clean-twin");
    REQUIRE (controller.tones().slotChain (1) != nullptr);
    CHECK (controller.tones().slotChain (1) != before);
    CHECK (controller.tones().slotChain (1)->findBlock ("delay") >= 0);

    // A change of settings alone keeps the chain and is heard through it.
    const auto same = controller.tones().slotChain (1);
    controller.tones().moveControl (1, "delay.mix", 0.9f);
    controller.tones().moveControl (1, "delay.on", 0.0f);
    CHECK (controller.tones().slotChain (1) == same);
    CHECK_NEAR (controller.tones().controlValue (1, "delay.mix"), 0.9, 1e-6);
    CHECK_NEAR (controller.tones().controlValue (1, "delay.on"), 0.0, 1e-6);
    CHECK (! rig.library->findTone (lead)->findBlock ("delay")->on);

    // Deleting a tone empties the slots that used it.
    controller.tones().deleteTone (lead);
    CHECK (controller.tones().slotTone (1) == nullptr);
    CHECK (! controller.session().rack().isSlotUsed (1));
}

TEST_CASE ("Controller: auditioning a tone borrows the live slot and gives it back")
{
    Rig rig;
    auto& controller = *rig.controller;
    const auto lead = rig.library->createTone ("Lead", "boogie-mark");
    auto tone = *rig.library->findTone (lead);
    tone.set ("amp.gain", 0.11f);
    rig.library->saveTone (tone);
    const float songsOwn = controller.tones().slotTone (0)->get ("amp.gain");

    controller.tones().auditionTone (lead);
    CHECK (controller.tones().auditionedTone() == lead);
    CHECK_NEAR (controller.tones().controlValue (0, "amp.gain"), 0.11, 1e-6);

    // Editing the auditioned tone is heard at once.
    controller.tones().editTone (lead, [] (guitarrero::Tone& t) { t.set ("amp.gain", 0.22f); });
    CHECK_NEAR (controller.tones().controlValue (0, "amp.gain"), 0.22, 1e-6);

    controller.tones().endAudition();
    CHECK (controller.tones().auditionedTone().empty());
    CHECK_NEAR (controller.tones().controlValue (0, "amp.gain"), songsOwn, 1e-6);
    CHECK (controller.tones().slotTone (0)->id != lead);     // the song was never changed
}

TEST_CASE ("AudioHost: mutes when the audio stops going through what the player unmuted")
{
    Rig rig;
    auto& host = *rig.host;
    CHECK (host.isMuted());                         // as always at the start

    host.routeIs ("XR18 > XR18");
    host.setMuted (false);

    // The device restarting on the same route, as when the buffer size changes, leaves things alone.
    host.routeIs ("XR18 > XR18");
    host.routeIs ({});
    CHECK (! host.isMuted());

    // The interface is unplugged, and the phone falls back on its own microphone and speaker.
    host.routeIs ("iPhone Microphone > Speaker");
    CHECK (host.isMuted());

    // Plugging it back in is a change too: only the player unmutes.
    host.setMuted (false);
    host.routeIs ("XR18 > XR18");
    CHECK (host.isMuted());

    // So is the output alone changing.
    host.setMuted (false);
    host.routeIs ("XR18 > Headphones");
    CHECK (host.isMuted());
}

TEST_CASE ("Controller: a note launches its song from the MIDI thread")
{
    Rig rig;
    auto& controller = *rig.controller;
    controller.rigSettings().setLaunchDelayMs (500.0);

    std::thread midi ([&controller] { controller.handleLaunchNote (16, 2); });
    midi.join();

    // The engine is already on the new song before the interface hears of it.
    runAudio (*rig.host, 0.1);
    CHECK (controller.playhead().isPlaying());
    CHECK (controller.playhead().position() < 0.0);             // counting in to the band's first beat
    CHECK (controller.songIndex() == 1);
    CHECK (controller.song().id == "song-2");
    CHECK (controller.rigSettings().lastLaunchReceived().contains ("note 2 (D-1) on channel 16"));
    CHECK (controller.launchCount() == 1);                      // for the screens to flash its name while it counts in
    CHECK_NEAR (controller.launchBeat(), -1.0, 1e-9);           // half a second at 120 bpm

    runAudio (*rig.host, 0.6);
    CHECK (controller.playhead().position() > 0.0);
    CHECK_NEAR (controller.playhead().position(), 0.4, 0.15);   // 0.7 s played, 0.5 s of it count-in, at 2 beats a second

    // Note 0 and a note nobody answers to do nothing: the song plays on.
    std::thread zero ([&controller] { controller.handleLaunchNote (16, 0); });
    zero.join();
    runAudio (*rig.host, 0.1);
    CHECK (controller.playhead().isPlaying());
    CHECK (controller.song().id == "song-2");

    std::thread stray ([&controller] { controller.handleLaunchNote (16, 99); });
    stray.join();
    runAudio (*rig.host, 0.1);
    CHECK (controller.playhead().isPlaying());
    CHECK (controller.song().id == "song-2");
    CHECK (controller.launchCount() == 1);
}

TEST_CASE ("Controller: a song launched by a note goes live and leaves its backing out")
{
    Rig rig;
    auto& controller = *rig.controller;
    REQUIRE (controller.mode() == Controller::Mode::practice);
    CHECK (pumpUntil ([&] { return ! controller.areStemsLoading(); }, 10000));
    REQUIRE (controller.session().stems().stems() != nullptr);

    std::thread midi ([&controller] { controller.handleLaunchNote (16, 2); });
    midi.join();
    CHECK (pumpUntil ([&] { return controller.launchCount() == 1; }, 2000));

    CHECK (controller.mode() == Controller::Mode::live);
    CHECK (controller.song().id == "song-2");
    CHECK_NEAR (controller.session().stems().getLevel(), 0.0, 1e-6);
    pump (300);
    CHECK (controller.session().stems().stems() == nullptr);
}

TEST_CASE ("Controller: a launching note is timed against the click once the click is connected")
{
    Rig rig;
    auto& controller = *rig.controller;
    auto& meter = rig.host->clickMeter();
    const auto sendNote = [&controller]
    {
        std::thread midi ([&controller] { controller.handleLaunchNote (16, 2); });
        midi.join();
    };
    const auto feed = [&meter] (const std::vector<float>& input, int from, int to)
    {
        for (int pos = from; pos < to; pos += 256)
            meter.process (input.data() + pos, std::min (256, to - pos));
    };

    // With no input given to the click there is nothing to time.
    sendNote();
    feed (std::vector<float> (4800, 0.0f), 0, 4800);
    CHECK (! meter.isWaiting());
    CHECK (meter.attemptCount() == 0);

    // The click starts a second in at 150 bpm; the note sent with it arrives 163 ms later.
    controller.rigSettings().setClickChannel (1);
    std::vector<float> click (48000 * 6, 0.0f);
    for (int beat = 0; 48000 + beat * 19200 < (int) click.size(); ++beat)
        for (int i = 0; i < 48; ++i)
            click[(size_t) (48000 + beat * 19200 + i)] = i % 2 == 0 ? 0.5f : -0.5f;

    const int arrives = 48000 + 7824;
    feed (click, 0, arrives);
    sendNote();
    CHECK (meter.isWaiting() || meter.attemptCount() == 0);
    feed (click, arrives, (int) click.size());
    CHECK (meter.attemptCount() == 1);

    const auto measured = meter.last();
    CHECK (measured.valid);
    CHECK_NEAR (measured.lateMs, 163.0, 0.1);
    CHECK_NEAR (measured.bpm, 150.0, 0.05);
}

TEST_CASE ("Controller: a note that arrives late starts its song that far in")
{
    Rig rig;
    auto& controller = *rig.controller;

    // The note takes 250 ms to get here: the band is already half a beat into the song.
    controller.rigSettings().setLaunchDelayMs (-250.0);
    CHECK_NEAR (controller.rigSettings().launchDelayMs(), -250.0, 1e-9);

    std::thread midi ([&controller] { controller.handleLaunchNote (16, 2); });
    midi.join();
    runAudio (*rig.host, 0.1);
    CHECK (controller.playhead().isPlaying());
    CHECK (controller.song().id == "song-2");
    CHECK_NEAR (controller.playhead().position(), 0.7, 0.1);    // 0.25 s ahead and 0.1 s played, at 2 beats a second

    // The offset has its limits.
    controller.rigSettings().setLaunchDelayMs (-60000.0);
    CHECK_NEAR (controller.rigSettings().launchDelayMs(), -5000.0, 1e-9);
    controller.rigSettings().setLaunchDelayMs (60000.0);
    CHECK_NEAR (controller.rigSettings().launchDelayMs(), 10000.0, 1e-9);
}

TEST_CASE ("Controller: notes on channels it is not listening to are ignored")
{
    Rig rig;
    auto& controller = *rig.controller;
    controller.rigSettings().setLaunchChannels (1u << 4);         // channel 5 only

    controller.handleLaunchNote (16, 3);
    runAudio (*rig.host, 0.1);
    CHECK (! controller.playhead().isPlaying());
    CHECK (controller.songIndex() == 0);

    controller.handleLaunchNote (5, 3);
    runAudio (*rig.host, 0.1);
    CHECK (controller.playhead().isPlaying());
    CHECK (controller.songIndex() == 2);
}

TEST_CASE ("Controller: it listens on channel 16 unless told otherwise")
{
    Rig rig;
    auto& controller = *rig.controller;
    CHECK (controller.rigSettings().launchChannels() == (1u << 15));

    controller.handleLaunchNote (1, 3);
    runAudio (*rig.host, 0.1);
    CHECK (! controller.playhead().isPlaying());
    CHECK (controller.rigSettings().lastLaunchReceived() == "note 3 (D#-1) on channel 1");

    controller.handleLaunchNote (16, 3);
    runAudio (*rig.host, 0.1);
    CHECK (controller.playhead().isPlaying());
    CHECK (controller.songIndex() == 2);
}

TEST_CASE ("AudioHost: only a note-on launches; program changes, note-offs and velocity 0 do not")
{
    AudioHost host;
    std::vector<std::pair<int, int>> launches;
    host.onLaunchNote = [&launches] (int channel, int note) { launches.emplace_back (channel, note); };
    int controllers = 0;
    host.onController = [&controllers] (int, int, int) { ++controllers; };

    host.receiveMidi (juce::MidiMessage::programChange (16, 3));
    host.receiveMidi (juce::MidiMessage::noteOff (16, 3));
    host.receiveMidi (juce::MidiMessage::noteOn (16, 3, (juce::uint8) 0));
    host.receiveMidi (juce::MidiMessage::allNotesOff (16));
    CHECK (launches.empty());

    host.receiveMidi (juce::MidiMessage::noteOn (16, 9, (juce::uint8) 1));
    REQUIRE (launches.size() == 1);
    CHECK (launches[0] == std::make_pair (16, 9));
    CHECK (controllers == 1);       // all notes off is a controller message, for the pedal to ignore
}

TEST_CASE ("Controller: the reference take is recorded in playback, saved, and played back through the tones")
{
    Rig rig;
    auto& controller = *rig.controller;
    using Source = guitarrero::Session::GuitarSource;
    CHECK (! controller.arranger().hasTake());

    // Not in practice or live: the take is recorded where it is heard.
    controller.playhead().setTakeRecording (true);
    CHECK (! controller.playhead().isTakeRecording());
    controller.setMode (Controller::Mode::live);
    controller.playhead().setTakeRecording (true);
    CHECK (! controller.playhead().isTakeRecording());
    CHECK (controller.session().getGuitarSource() == Source::live);

    // In playback the tones play the take, and go on doing so while one is recorded: the session
    // hands them the guitar wherever it is being written.
    controller.setMode (Controller::Mode::playback);
    CHECK (controller.session().getGuitarSource() == Source::take);
    controller.playhead().setTakeRecording (true);
    CHECK (controller.playhead().isTakeRecording());
    CHECK (controller.session().getGuitarSource() == Source::take);
    controller.playhead().padTapped (0.0);
    runAudio (*rig.host, 5.0, 0.05f);                // the two bars' count-in, and a second of song
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);

    // Stopping finishes the take, and the tones are back on it.
    CHECK (! controller.playhead().isTakeRecording());
    CHECK (controller.arranger().hasTake());
    CHECK (controller.session().getGuitarSource() == Source::take);
    const auto file = rig.temp.folder.getChildFile ("songs/song-1/takes/guitar.flac");
    CHECK (! file.existsAsFile());                      // until it is saved
    controller.save();
    CHECK (pumpUntil ([&] { return file.existsAsFile(); }, 5000));

    // Leaving playback hands the tones back to the guitar, and ends a recording that was armed.
    controller.playhead().setTakeRecording (true);
    controller.setMode (Controller::Mode::practice);
    CHECK (! controller.playhead().isTakeRecording());
    CHECK (controller.session().getGuitarSource() == Source::live);

    // It belongs to its song: another song has none, and coming back finds it again.
    controller.selectSong (1);
    CHECK (! controller.arranger().hasTake());
    controller.selectSong (0);
    CHECK (controller.arranger().hasTake());
    CHECK (pumpUntil ([&] { return controller.session().take() != nullptr; }, 5000));
    CHECK (controller.session().take()->numFrames() > 40000);
}

namespace
{
    /// How loud the take is over a stretch of beats, at 120 bpm and 48 kHz.
    double takeLevel (const guitarrero::AudioClip& take, double fromBeat, double toBeat)
    {
        const auto first = (size_t) (fromBeat * 24000.0), last = std::min (take.pcmFloat.size(), (size_t) (toBeat * 24000.0));
        double sum = 0.0;
        for (size_t i = first; i < last; ++i)
            sum += (double) take.pcmFloat[i] * take.pcmFloat[i];
        return last > first ? std::sqrt (sum / (double) (last - first)) : 0.0;
    }
}

TEST_CASE ("Controller: a recording counts in two bars, from the song's run-up at its start")
{
    Rig rig;
    auto& controller = *rig.controller;
    controller.setMode (Controller::Mode::playback);
    controller.playhead().setTakeRecording (true);

    // From the top of the song: eight beats of run-up, clicked, before the song starts.
    controller.playhead().togglePlay();
    runAudio (*rig.host, 1.0);
    CHECK (controller.playhead().isPlaying());
    CHECK_NEAR (controller.playhead().position(), -6.0, 0.2);
    CHECK_NEAR (controller.playhead().takeWindow().start, 0.0, 1e-9);
    controller.playhead().stop();
    runAudio (*rig.host, 0.1);

    // From a pad further in, the two bars before it play, and the take starts at the pad.
    controller.playhead().setTakeRecording (true);
    controller.playhead().padTapped (16.0);
    runAudio (*rig.host, 0.5);
    CHECK_NEAR (controller.playhead().position(), 9.0, 0.2);
    CHECK_NEAR (controller.playhead().takeWindow().start, 16.0, 1e-9);
    runAudio (*rig.host, 5.0, 0.05f);
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);

    const auto take = controller.session().take();
    REQUIRE (take != nullptr);
    CHECK (takeLevel (*take, 8.0, 15.9) == 0.0);        // the count-in is not recorded
    CHECK (takeLevel (*take, 16.1, 18.0) > 0.02);

    // Stopped mid-bar, Play counts in to the start of that bar.
    controller.playhead().setTakeRecording (true);
    controller.session().transport().seek (13.0);
    runAudio (*rig.host, 0.05);
    controller.playhead().togglePlay();
    runAudio (*rig.host, 0.1);
    CHECK_NEAR (controller.playhead().takeWindow().start, 12.0, 1e-9);
    CHECK (controller.playhead().position() < 5.0);
    controller.playhead().stop();
    runAudio (*rig.host, 0.1);
}

TEST_CASE ("Controller: with a range and the loop off, a recording punches in and out of it")
{
    Rig rig;
    auto& controller = *rig.controller;
    controller.setMode (Controller::Mode::playback);

    // A first take of the whole song, quiet.
    controller.playhead().setTakeRecording (true);
    controller.playhead().togglePlay();
    runAudio (*rig.host, 4.0 + 15.5, 0.01f);            // count-in, then 31 of the song's 32 beats
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);
    CHECK (! controller.playhead().isTakeRecording());
    auto take = controller.session().take();
    REQUIRE (take != nullptr);
    CHECK (takeLevel (*take, 1.0, 31.0) > 0.005);

    // Punched into bars 3 and 4, louder: Play counts in from bar 1.
    controller.playhead().setRange ({ 8.0, 16.0 });
    controller.playhead().setTakeRecording (true);
    CHECK_NEAR (controller.playhead().takeWindow().start, 8.0, 1e-9);
    controller.playhead().togglePlay();
    runAudio (*rig.host, 0.2);
    CHECK_NEAR (controller.playhead().position(), 0.4, 0.2);
    runAudio (*rig.host, 9.0, 0.1f);                    // through the range and out the other side
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);

    take = controller.session().take();
    CHECK (takeLevel (*take, 1.0, 7.9) < 0.01);         // before and after the range, the first take
    CHECK (takeLevel (*take, 8.1, 15.9) > 0.05);
    CHECK (takeLevel (*take, 16.1, 18.0) < 0.01);
    CHECK (takeLevel (*take, 16.1, 18.0) > 0.005);

    // Armed while playing, it punches in at the range when the playhead gets there.
    controller.playhead().setRange ({ 20.0, 24.0 });
    controller.playhead().play (16.0);
    runAudio (*rig.host, 0.2);
    controller.playhead().setTakeRecording (true);
    runAudio (*rig.host, 5.0, 0.2f);
    controller.playhead().setTakeRecording (false);                // turned off while playing: saved, and playing on
    CHECK (controller.playhead().isPlaying());
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);
    take = controller.session().take();
    CHECK (takeLevel (*take, 16.1, 19.9) < 0.01);
    CHECK (takeLevel (*take, 20.1, 23.9) > 0.1);
    controller.save();
    CHECK (pumpUntil ([&] { return rig.temp.folder.getChildFile ("songs/song-1/takes/guitar.flac").existsAsFile(); }, 5000));
}

TEST_CASE ("Controller: a song chosen before the audio starts plays through the amp captures once it does")
{
    // A quiet take, as a guitar straight into an interface gives, for the amp to drive.
    TempFolder temp;
    addSong (temp.folder, "song-1", "Song 1", 32.0, false);
    {
        guitarrero::AudioClip take;
        take.channels = 1;
        take.sampleRate = 48000.0;
        take.pcmFloat.resize (4 * 48000);
        for (size_t i = 0; i < take.pcmFloat.size(); ++i)
            take.pcmFloat[i] = 0.03f * (float) std::sin (2.0 * 3.14159265358979323846 * 110.0 * (double) i / 48000.0);
        Library library (temp.folder);
        REQUIRE (library.saveTake ("song-1", take));
    }

    // The take's level through the song's tones, with the controller made before or after
    // the audio starts. The app makes it before, at the device's usual 48 kHz.
    const auto playedLevel = [&] (bool controllerFirst)
    {
        AudioHost host;
        Library library (temp.folder);
        std::unique_ptr<Controller> controller;
        if (controllerFirst)
            controller = std::make_unique<Controller> (host, library, nullptr);
        REQUIRE (host.prepareOffline (48000.0, 512).isEmpty());
        if (! controllerFirst)
            controller = std::make_unique<Controller> (host, library, nullptr);
        controller->audioStarted();
        host.setMuted (false);
        controller->setMode (Controller::Mode::playback);
        REQUIRE (pumpUntil ([&] { return controller->session().take() != nullptr; }, 5000));

        controller->playhead().play (0.0);
        constexpr int block = 512;
        std::vector<float> in ((size_t) block, 0.0f), left ((size_t) block), right ((size_t) block);
        double sum = 0.0;
        int counted = 0;
        for (int i = 0; i < 2 * 48000 / block; ++i)
        {
            host.session().process (in.data(), left.data(), right.data(), block);
            if (i < 48000 / block / 2)
                continue;       // past the start
            for (float sample : left)
                sum += (double) sample * sample;
            counted += block;
        }
        controller->playhead().stop();
        return std::sqrt (sum / std::max (1, counted));
    };

    const double before = playedLevel (true), after = playedLevel (false);
    REQUIRE (after > 1.0e-4);
    CHECK (std::abs (20.0 * std::log10 (before / after)) < 0.5);
}

TEST_CASE ("Controller: the range is copied onto other bars with its tones, automation and recorded guitar")
{
    Rig rig;
    auto& controller = *rig.controller;
    controller.setMode (Controller::Mode::playback);

    // A quiet take of the whole song, then bars 3 and 4 louder, played by slot 2.
    controller.playhead().setTakeRecording (true);
    controller.playhead().togglePlay();
    runAudio (*rig.host, 4.0 + 15.5, 0.01f);
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);
    controller.playhead().setRange ({ 8.0, 16.0 });
    controller.playhead().setTakeRecording (true);
    controller.playhead().togglePlay();
    runAudio (*rig.host, 9.0, 0.2f);
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);
    REQUIRE (controller.arranger().giveRangeTo (2));
    REQUIRE (controller.arranger().fadeRange (Arranger::Fade::in));

    // Not while a take records, and not onto itself.
    controller.playhead().setTakeRecording (true);
    CHECK (controller.arranger().copyRangeTo (20.0).isEmpty());
    controller.playhead().setTakeRecording (false);
    CHECK (controller.arranger().copyRangeTo (8.0).isEmpty());

    const auto written = controller.arranger().copyRangeTo (20.0);
    CHECK_NEAR (written.start, 20.0, 1e-9);
    CHECK_NEAR (written.end, 28.0, 1e-9);
    CHECK_NEAR (controller.playhead().range().start, 8.0, 1e-9);           // the range stays, to be copied again

    const auto& data = controller.songData();
    CHECK (guitarrero::slotAt (data.switches, 19.9) == 0);
    CHECK (guitarrero::slotAt (data.switches, 20.0) == 2);
    CHECK (guitarrero::slotAt (data.switches, 28.0) == 0);
    CHECK (guitarrero::fadesAcross (data.volume, { 20.0, 28.0 }, 0.0f, guitarrero::fullVolume));

    auto take = controller.session().take();
    REQUIRE (take != nullptr);
    CHECK (takeLevel (*take, 16.1, 19.9) < 0.01);
    CHECK (takeLevel (*take, 20.1, 27.9) > 0.05);
    CHECK (takeLevel (*take, 8.1, 15.9) > 0.05);                // the range itself as it was

    // Cut short at the end of the song.
    const auto last = controller.arranger().copyRangeTo (28.0);
    CHECK_NEAR (last.end, controller.song().lengthBeats, 1e-9);

    // Kept with the song, the recorded guitar too.
    rig.stop();
    Library reopened (rig.temp.folder);
    reopened.scan();
    CHECK (guitarrero::slotAt (reopened.loadUserData ("song-1").switches, 22.0) == 2);
    const auto saved = reopened.loadTake ("song-1");
    REQUIRE (saved != nullptr);
    CHECK (takeLevel (*saved, 20.1, 27.9) > 0.05);
}

TEST_CASE ("Controller: with the loop on, each pass round the range is a take of its own, the newest playing")
{
    Rig rig;
    auto& controller = *rig.controller;
    const auto folder = rig.temp.folder.getChildFile ("songs/song-1/takes");
    controller.setMode (Controller::Mode::playback);
    controller.playhead().setRange ({ 8.0, 16.0 });
    controller.playhead().setLoopEnabled (true);
    controller.playhead().setTakeRecording (true);
    REQUIRE (controller.playhead().loopBeingRecorded() != nullptr);

    // Two bars of count-in, three times round the two-bar loop, a little louder each time, and part of a fourth.
    controller.playhead().togglePlay();
    runAudio (*rig.host, 4.0);
    CHECK (controller.playhead().loopBeingRecorded()->currentPass() == 0);
    runAudio (*rig.host, 4.0, 0.02f);
    runAudio (*rig.host, 4.0, 0.05f);
    CHECK (controller.playhead().loopBeingRecorded()->currentPass() == 1);     // just reaching the end of the second time round
    REQUIRE (controller.playhead().loopBeingRecorded()->peaksOf (1) != nullptr);
    CHECK (controller.playhead().loopBeingRecorded()->peaksOf (1)->peakBetween (0, 384000) > 0.04f);
    runAudio (*rig.host, 4.0, 0.1f);
    runAudio (*rig.host, 1.0, 0.2f);
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);

    // The three whole passes are a group, the last of them playing across the range.
    CHECK (! controller.playhead().isTakeRecording());
    CHECK (controller.playhead().loopBeingRecorded() == nullptr);
    REQUIRE (controller.arranger().takes().groups.size() == 1);
    const auto& group = controller.arranger().takes().groups[0];
    CHECK (group.takes.size() == 3);
    CHECK (group.takeAt (10.0) == 2);
    CHECK (controller.arranger().hasTake());
    auto take = controller.session().take();
    REQUIRE (take != nullptr);
    CHECK (takeLevel (*take, 8.1, 15.9) > 0.06);
    CHECK (takeLevel (*take, 8.1, 15.9) < 0.08);
    CHECK (takeLevel (*take, 0.0, 7.9) == 0.0);
    CHECK (controller.arranger().peaksOfTake (group.takes[0]) != nullptr);
    CHECK (! folder.getChildFile ("takes.json").existsAsFile());     // the takes are written, the group waits for the save
    controller.save();
    CHECK (pumpUntil ([&] { return folder.getChildFile ("loop-1-3.flac").existsAsFile(); }, 5000));
    CHECK (folder.getChildFile ("takes.json").existsAsFile());
    CHECK (folder.getChildFile ("loop-1-1.flac").existsAsFile());
    CHECK (! folder.getChildFile ("loop-1-4.flac").existsAsFile());

    // The first take for the first bar: heard there at once, the rest as it was.
    REQUIRE (controller.arranger().chooseTake (0, { 8.0, 12.0 }, 0));
    take = controller.session().take();
    CHECK (takeLevel (*take, 8.1, 11.9) < 0.02);
    CHECK (takeLevel (*take, 8.1, 11.9) > 0.01);
    CHECK (takeLevel (*take, 12.1, 15.9) > 0.06);
    CHECK (! controller.arranger().chooseTake (0, { 8.0, 12.0 }, 7));
    CHECK (! controller.arranger().chooseTake (3, { 8.0, 12.0 }, 0));

    // Saved, and found again when the song comes back.
    controller.save();
    CHECK (pumpUntil ([&] { return rig.library->loadTakeGroups ("song-1").groups[0].takesIn ({ 8.0, 16.0 }) == std::vector<int> { 0, 2 }; }, 5000));
    controller.selectSong (1);
    CHECK (controller.arranger().takes().groups.empty());
    controller.selectSong (0);
    REQUIRE (controller.arranger().takes().groups.size() == 1);
    CHECK (pumpUntil ([&] { return controller.arranger().peaksOfTake ("loop-1-2.flac") != nullptr; }, 5000));
    CHECK (pumpUntil ([&] { return controller.session().take() != nullptr; }, 5000));
    CHECK (takeLevel (*controller.session().take(), 8.1, 11.9) < 0.02);

    // Round the same loop again: more takes in the same group.
    controller.playhead().setRange ({ 8.0, 16.0 });
    controller.playhead().setLoopEnabled (true);
    controller.playhead().setTakeRecording (true);
    controller.playhead().togglePlay();
    runAudio (*rig.host, 8.0, 0.15f);
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);
    REQUIRE (controller.arranger().takes().groups.size() == 1);
    CHECK (controller.arranger().takes().groups[0].takes.size() == 4);
    CHECK (controller.arranger().takes().groups[0].takeAt (9.0) == 3);

    // A punch over it settles the group as it sounds, and its takes go.
    CHECK (pumpUntil ([&] { return folder.getChildFile ("loop-1-4.flac").existsAsFile(); }, 5000));
    controller.playhead().setLoopEnabled (false);
    controller.playhead().setRange ({ 12.0, 16.0 });
    controller.playhead().setTakeRecording (true);
    controller.playhead().togglePlay();
    runAudio (*rig.host, 6.0, 0.3f);
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);
    CHECK (controller.arranger().takes().groups.empty());
    controller.save();
    CHECK (pumpUntil ([&] { return ! folder.getChildFile ("takes.json").existsAsFile(); }, 5000));
    take = controller.session().take();
    CHECK (takeLevel (*take, 8.1, 11.9) > 0.09);        // the last loop take, kept
    CHECK (takeLevel (*take, 12.1, 15.9) > 0.2);        // the punch

    // The punch can still be undone, so its takes are kept until nothing can bring them back.
    CHECK (folder.getChildFile ("loop-1-1.flac").existsAsFile());
    REQUIRE (controller.undo());
    CHECK (controller.arranger().takes().groups.size() == 1);
    CHECK (takeLevel (*controller.session().take(), 12.1, 15.9) < 0.2);
    REQUIRE (controller.redo());
    CHECK (controller.arranger().takes().groups.empty());

    // Once the song is opened again they are found with no group, and go with its next save.
    controller.save();
    rig.stop();
    rig.start();
    rig.controller->document().edit ([] (guitarrero::SongUserData& data) { data.programChange = 9; });
    rig.controller->save();
    CHECK (pumpUntil ([&] { return ! folder.getChildFile ("loop-1-1.flac").existsAsFile()
                                   && ! folder.getChildFile ("loop-1-4.flac").existsAsFile(); }, 5000));
}

TEST_CASE ("Controller: committing a range settles its loops as they sound and deletes their other takes")
{
    Rig rig;
    auto& controller = *rig.controller;
    const auto folder = rig.temp.folder.getChildFile ("songs/song-1/takes");
    controller.setMode (Controller::Mode::playback);
    controller.playhead().setRange ({ 8.0, 16.0 });
    controller.playhead().setLoopEnabled (true);
    controller.playhead().setTakeRecording (true);
    controller.playhead().togglePlay();
    runAudio (*rig.host, 4.0);
    runAudio (*rig.host, 4.0, 0.02f);
    runAudio (*rig.host, 4.0, 0.2f);
    runAudio (*rig.host, 0.5);
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);
    REQUIRE (controller.arranger().takes().groups.size() == 1);
    REQUIRE (controller.arranger().chooseTake (0, { 8.0, 12.0 }, 0));
    CHECK (controller.arranger().hasTakesIn ({ 0.0, 9.0 }));
    CHECK (! controller.arranger().hasTakesIn ({ 0.0, 8.0 }));

    // Nothing to commit outside it, and nothing while recording.
    CHECK (controller.arranger().commitTakes ({ 0.0, 8.0 }) == 0);
    controller.playhead().setTakeRecording (true);
    CHECK (controller.arranger().commitTakes ({ 8.0, 16.0 }) == 0);
    controller.playhead().setTakeRecording (false);

    // Any stretch that reaches into the loop commits all of it.
    CHECK (controller.arranger().commitTakes ({ 10.0, 11.0 }) == 1);
    CHECK (controller.arranger().takes().groups.empty());
    controller.save();
    CHECK (pumpUntil ([&] { return ! folder.getChildFile ("takes.json").existsAsFile(); }, 5000));

    // The reference take keeps what was chosen, in memory and, once saved, on disk.
    const auto take = controller.session().take();
    CHECK (takeLevel (*take, 8.1, 11.9) < 0.02);
    CHECK (takeLevel (*take, 12.1, 15.9) > 0.1);
    rig.stop();
    Library reopened (rig.temp.folder);
    reopened.scan();
    CHECK (reopened.loadTakeGroups ("song-1").groups.empty());
    const auto saved = reopened.loadTake ("song-1");
    REQUIRE (saved != nullptr);
    CHECK (takeLevel (*saved, 8.1, 11.9) < 0.02);
    CHECK (takeLevel (*saved, 12.1, 15.9) > 0.1);
}

TEST_CASE ("Controller: changing the range or the loop under an armed recording sets it up again")
{
    Rig rig;
    auto& controller = *rig.controller;
    controller.setMode (Controller::Mode::playback);
    controller.playhead().setRange ({ 8.0, 16.0 });
    controller.playhead().setTakeRecording (true);
    CHECK (controller.playhead().loopBeingRecorded() == nullptr);

    // Stopped, it stays armed, now going round the loop.
    controller.playhead().setLoopEnabled (true);
    CHECK (controller.playhead().isTakeRecording());
    REQUIRE (controller.playhead().loopBeingRecorded() != nullptr);
    CHECK (controller.playhead().loopBeingRecorded()->loop().start == 8.0);
    controller.playhead().setRange ({ 4.0, 8.0 });
    REQUIRE (controller.playhead().loopBeingRecorded() != nullptr);
    CHECK (controller.playhead().loopBeingRecorded()->loop().start == 4.0);

    // Playing, recording stops and what was recorded is kept.
    controller.playhead().togglePlay();
    runAudio (*rig.host, 4.0 + 2.0 + 1.0, 0.05f);       // count-in, once round, and some
    controller.playhead().setLoopEnabled (false);
    CHECK (! controller.playhead().isTakeRecording());
    CHECK (controller.playhead().isPlaying());
    REQUIRE (controller.arranger().takes().groups.size() == 1);
    CHECK (controller.arranger().takes().groups[0].takes.size() == 1);
    controller.playhead().stop();
    runAudio (*rig.host, 0.1);
}

TEST_CASE ("Controller: practice and playback load the backing, live plays the guitar alone")
{
    Rig rig;
    auto& controller = *rig.controller;
    CHECK (controller.mode() == Controller::Mode::practice);
    CHECK (pumpUntil ([&] { return ! controller.areStemsLoading(); }, 10000));
    REQUIRE (controller.session().stems().stems() != nullptr);
    CHECK (controller.session().stems().stems()->clips.size() == 2);
    CHECK_NEAR (controller.session().stems().getLevel(), 1.0, 1e-6);

    auto mix = controller.mixer().stemMix (1);
    CHECK_NEAR (mix.gain, 1.0, 1e-6);
    mix.gain = 0.5f;
    controller.mixer().setStemMix (1, mix);
    CHECK_NEAR (controller.session().stems().stemGain (1), 0.5, 1e-6);
    mix.mute = true;
    controller.mixer().setStemMix (1, mix);
    CHECK_NEAR (controller.session().stems().stemGain (1), 0.0, 1e-6);
    CHECK (controller.mixer().stemMix (1).mute);

    // The backing's group fader moves every stem at once, each keeping its own level under it.
    controller.mixer().setBackingFader (0.5f);
    CHECK_NEAR (controller.mixer().backingFader(), 0.5, 1e-6);
    CHECK_NEAR (controller.session().stems().getLevel(), 0.5, 1e-6);
    CHECK_NEAR (controller.mixer().stemMix (0).gain, 1.0, 1e-6);
    controller.setMode (Controller::Mode::live);     // live silences the backing whatever its fader says
    CHECK_NEAR (controller.session().stems().getLevel(), 0.0, 1e-6);
    controller.setMode (Controller::Mode::practice);
    CHECK_NEAR (controller.session().stems().getLevel(), 0.5, 1e-6);
    controller.selectSong (1);                       // the level is the set's, not the song's
    CHECK_NEAR (controller.session().stems().getLevel(), 0.5, 1e-6);

    // A fader is the colour its stem was imported with until the player picks another.
    CHECK (controller.mixer().stemColour (0) == guitarrero::noColour);
    CHECK (controller.mixer().stemColour (1) == 0x2f6fe6);
    CHECK (controller.mixer().stemColour (7) == guitarrero::noColour);
    mix.colour = 0xe63cc8;
    controller.mixer().setStemMix (1, mix);
    CHECK (controller.mixer().stemColour (1) == 0xe63cc8);
    CHECK (controller.mixer().stemMix (1).mute);
    mix.colour = guitarrero::noColour;
    controller.mixer().setStemMix (1, mix);
    CHECK (controller.mixer().stemColour (1) == 0x2f6fe6);

    controller.setMode (Controller::Mode::live);
    CHECK_NEAR (controller.session().stems().getLevel(), 0.0, 1e-6);

    // In live mode a newly chosen song does not load its backing at all.
    controller.selectSong (1);
    pump (300);
    CHECK (controller.session().stems().stems() == nullptr);

    controller.setMode (Controller::Mode::playback);
    CHECK (pumpUntil ([&] { return controller.session().stems().stems() != nullptr; }, 10000));
    CHECK_NEAR (controller.session().stems().getLevel(), 0.5, 1e-6);
}

TEST_CASE ("Controller: changes made by a sync or an import are picked up")
{
    Rig rig;
    auto& controller = *rig.controller;
    controller.selectSong (1);

    addSong (rig.temp.folder, "song-0", "A new song", 32.0, false);
    controller.reloadLibrary();
    CHECK (controller.songList().size() == 4);
    CHECK (controller.song().id == "song-2");        // still on the same song
    CHECK (controller.songIndex() == 2);             // which has moved down the list

    // The current song disappears: the first one takes over.
    rig.temp.folder.getChildFile ("songs/song-2").deleteRecursively();
    controller.reloadLibrary();
    CHECK (controller.songList().size() == 3);
    CHECK (controller.song().id == "song-0");
}

TEST_CASE ("Controller: tuning silences the guitar and gives the tone back afterwards")
{
    Rig rig;
    auto& controller = *rig.controller;
    controller.tones().selectSlot (2);

    controller.tones().setTuning (true);
    CHECK (controller.tones().isTuning());
    CHECK (controller.tones().liveSlot() == guitarrero::ToneRack::noSlot);

    // The tuner hears the guitar even though the audience does not.
    constexpr int block = 512;
    std::vector<float> in ((size_t) block), left ((size_t) block), right ((size_t) block);
    float loudest = 0.0f;
    for (int i = 0; i < 60; ++i)
    {
        for (int s = 0; s < block; ++s)
            in[(size_t) s] = 0.1f * (float) std::sin (2.0 * 3.14159265358979323846 * 110.0 * (double) (i * block + s) / 48000.0);
        rig.host->tuner().push (in.data(), block);
        rig.host->session().process (in.data(), left.data(), right.data(), block);
        if (i > 30)
            for (float sample : left)
                loudest = std::max (loudest, std::fabs (sample));
    }
    CHECK (loudest < 1.0e-4f);
    const auto reading = rig.host->tuner().read();
    REQUIRE (reading.valid);
    CHECK (std::string (reading.name) == "A");

    controller.tones().setTuning (false);
    CHECK (! controller.tones().isTuning());
    CHECK (controller.tones().liveSlot() == 2);

    // Picking a tone while tuning ends tuning on that tone.
    controller.tones().setTuning (true);
    controller.tones().selectSlot (1);
    CHECK (! controller.tones().isTuning());
    CHECK (controller.tones().liveSlot() == 1);
    controller.tones().setTuning (false);
    CHECK (controller.tones().liveSlot() == 1);
}

TEST_CASE ("AudioHost: the guitar is muted until the player unmutes, and again when the input changes")
{
    Rig rig;
    auto& controller = *rig.controller;

    // Whatever the interface, the app starts silent: the chosen input may be a live microphone.
    CHECK (rig.host->isMuted());
    controller.audioStarted();
    CHECK (rig.host->isMuted());

    rig.host->setMuted (false);
    CHECK (! rig.host->isMuted());

    // Choosing the same input again changes nothing; choosing another one mutes.
    controller.rigSettings().setGuitarChannel (rig.host->getInputChannel());
    CHECK (! rig.host->isMuted());
    controller.rigSettings().setGuitarChannel (rig.host->getInputChannel() + 1);
    CHECK (rig.host->isMuted());

    rig.host->setMuted (false);

    // Ordinary use neither mutes nor unmutes.
    controller.selectSong (1);
    controller.playhead().padTapped (0.0);
    controller.setMode (Controller::Mode::live);
    controller.tones().setTuning (true);
    controller.tones().setTuning (false);
    runAudio (*rig.host, 0.2);
    CHECK (! rig.host->isMuted());

    // ...and nothing but the player unmutes either.
    rig.host->setMuted (true);
    controller.selectSong (0);
    controller.playhead().padTapped (0.0);
    runAudio (*rig.host, 0.2);
    CHECK (rig.host->isMuted());
}

TEST_CASE ("Controller: songs that share a tone share its chain, and a tone in two slots gets two")
{
    Rig rig;
    auto& controller = *rig.controller;
    const std::string first = controller.tones().slotTone (0)->id;

    // The same tone in slots A and C of this song.
    controller.tones().assignTone (2, first);
    REQUIRE (controller.tones().slotChain (0) != nullptr);
    REQUIRE (controller.tones().slotChain (2) != nullptr);
    CHECK (controller.tones().slotChain (0) != controller.tones().slotChain (2));

    // Another song using that tone in slot A plays it through the very same chain: nothing is rebuilt.
    const auto chain = controller.tones().slotChain (0);
    controller.selectSong (1);
    CHECK (controller.tones().slotTone (0)->id == first);
    CHECK (controller.tones().slotChain (0) == chain);

    // Old libraries keep working: a tone file from before chains loads, plays and is saved as a chain.
    rig.stop();
    rig.temp.folder.getChildFile ("tones/old-lead.json").replaceWithText (
        R"({ "format": 1, "id": "old-lead", "name": "Old lead", "amp": "boogie-mark", "cab": "bogren-rhythm", "params": { "gain": 0.9, "delayOn": 1 } })");
    rig.start();
    auto& again = *rig.controller;
    REQUIRE (rig.library->findTone ("old-lead") != nullptr);
    again.tones().assignTone (1, "old-lead");
    REQUIRE (again.tones().slotChain (1) != nullptr);
    CHECK_NEAR (again.tones().controlValue (1, "amp.gain"), 0.9, 1e-6);
    CHECK_NEAR (again.tones().controlValue (1, "delay.on"), 1.0, 1e-6);
    again.tones().moveControl (1, "amp.gain", 0.8f);
    rig.stop();
    CHECK (rig.temp.folder.getChildFile ("tones/old-lead.json").loadFileAsString().contains ("\"chain\""));
}

// --- Changes made elsewhere, and automatic syncing ----------------------------------------

TEST_CASE ("Library: notices files changed by another program, but not its own writes")
{
    TempFolder temp;
    addSong (temp.folder, "a", "A", 32.0, false);
    Library library (temp.folder);
    library.scan();
    library.installPresets();
    CHECK (! library.changedOutside());

    // Its own edits are not news to it.
    const auto id = library.createTone ("Mine", "clean-twin");
    library.createSetlist ("Set");
    guitarrero::SongUserData data;
    data.programChange = 4;
    library.saveUserData ("a", data);
    CHECK (! library.changedOutside());

    // Another program writes a tone (the server taking in the phone's edit, say).
    temp.folder.getChildFile ("tones/from-the-phone.json").replaceWithText (R"({ "id": "from-the-phone", "name": "From the phone", "amp": "boogie-mark" })");
    CHECK (library.changedOutside());
    CHECK (library.findTone ("from-the-phone") == nullptr);
    library.scan();
    CHECK (! library.changedOutside());
    CHECK (library.findTone ("from-the-phone") != nullptr);

    // An edit to an existing file, and a deletion, count too.
    juce::Thread::sleep (1100);
    temp.folder.getChildFile ("tones/" + juce::String (id) + ".json").appendText (" ");
    CHECK (library.changedOutside());
    library.scan();
    temp.folder.getChildFile ("tones/from-the-phone.json").deleteFile();
    CHECK (library.changedOutside());
}

TEST_CASE ("Controller: a tone that appears in the library folder turns up by itself")
{
    Rig rig;
    auto& controller = *rig.controller;
    int saves = 0;
    controller.onSaved = [&saves] { ++saves; };

    rig.temp.folder.getChildFile ("tones/rehearsal-lead.json").replaceWithText (
        R"({ "format": 2, "id": "rehearsal-lead", "name": "Rehearsal lead", "chain": [ { "id": "amp", "type": "amp", "choice": "boogie-mark" } ] })");
    CHECK (pumpUntil ([&] { return rig.library->findTone ("rehearsal-lead") != nullptr; }, 6000));
    CHECK (controller.song().id == "song-1");       // and nothing else was disturbed

    // Its own edits, once saved, are announced so they can be synced, and do not make it reload itself.
    controller.tones().assignTone (3, "rehearsal-lead");
    pump (300);
    CHECK (saves == 0);
    controller.save();
    CHECK (saves == 1);
    REQUIRE (controller.tones().slotChain (3) != nullptr);
    const auto chain = controller.tones().slotChain (3);
    pump (3000);
    CHECK (controller.tones().slotChain (3) == chain);
}

TEST_CASE ("SyncService: on the server's own machine there is nothing to sync")
{
    TempFolder shared;
    addSong (shared.folder, "a", "A", 32.0, false);

    SyncService server (shared.folder, nullptr, {});
    SyncService app (shared.folder, nullptr, {});
    server.setHosting (true, testPort + 2);
    REQUIRE (server.isHosting());

    const auto outcome = syncAndWait (app, "127.0.0.1:" + juce::String (testPort + 2), server.pairingCode());
    CHECK (outcome.succeeded);
    CHECK (outcome.message.containsIgnoreCase ("server's own"));
    CHECK (! shared.folder.getChildFile (".guitarrero/conflicts").exists());
}

TEST_CASE ("SyncService: with a server saved, syncing happens without being asked")
{
    TempFolder mac, phone, settingsFolder;
    addSong (mac.folder, "a", "A", 32.0, false);

    SyncService server (mac.folder, nullptr, {});
    server.setHosting (true, testPort + 3);
    REQUIRE (server.isHosting());

    juce::PropertiesFile::Options options;
    options.millisecondsBeforeSaving = -1;
    juce::PropertiesFile settings (settingsFolder.folder.getChildFile ("phone.settings"), options);
    settings.setValue ("syncHost", "127.0.0.1:" + juce::String (testPort + 3));
    settings.setValue ("syncCode", server.pairingCode());

    int changes = 0;
    bool allowed = false;
    SyncService client (phone.folder, &settings, [&] { ++changes; });
    client.setAutoSync (true, [&] { return allowed; });

    // Held off while the app says no (a song is playing)...
    pump (3500);
    CHECK (! phone.folder.getChildFile ("songs/a/song.json").existsAsFile());

    // ...and it goes ahead by itself once it may.
    allowed = true;
    CHECK (pumpUntil ([&] { return phone.folder.getChildFile ("songs/a/song.json").existsAsFile(); }, 12000));
    CHECK (pumpUntil ([&] { return changes == 1; }, 3000));
    CHECK (client.lastOutcome().isNotEmpty());

    // A local edit asks for a sync soon, rather than waiting for the next round.
    phone.folder.getChildFile ("tones/new.json").create();
    phone.folder.getChildFile ("tones/new.json").replaceWithText (R"({ "id": "new", "name": "New" })");
    client.syncSoon();
    CHECK (pumpUntil ([&] { return mac.folder.getChildFile ("tones/new.json").existsAsFile(); }, 8000));
}

// --- Presets, pedalboards and the mod strip ---------------------------------------------------

TEST_CASE ("Library: presets are given once and never put back or overwritten")
{
    TempFolder temp;

    // A library from before presets existed: it has tones of its own already.
    temp.folder.getChildFile ("tones/my-lead.json").create();
    temp.folder.getChildFile ("tones/my-lead.json").replaceWithText (R"({ "format": 1, "id": "my-lead", "name": "My lead", "amp": "boogie-mark" })");
    temp.folder.getChildFile ("tones/glass-clean.json").replaceWithText (R"({ "format": 2, "id": "glass-clean", "name": "My own glass clean", "chain": [] })");

    Library library (temp.folder);
    library.scan();
    library.installPresets();
    CHECK (library.findTone ("my-lead") != nullptr);
    CHECK (library.findTone ("metalcore-rhythm") != nullptr);
    CHECK (library.findTone ("reggae-lead") != nullptr);
    CHECK (library.findBoard ("metalcore-board") != nullptr);
    CHECK (library.findTone ("glass-clean")->name == "My own glass clean");      // the player's tone with that id is left alone
    CHECK (library.tones().size() == guitarrero::presetTones().size() + 1);

    // Every board's tones are there to be found.
    for (const auto& board : library.boards())
        for (const auto& slot : board.slots)
            CHECK (library.findTone (slot.tone) != nullptr);

    // The player deletes one and changes another; the next start leaves both as they are.
    library.deleteTone ("punk-crunch");
    auto edited = *library.findTone ("punk-lead");
    edited.set ("amp.gain", 0.11f);
    library.saveTone (edited);
    library.deleteBoard ("punk-board");

    Library again (temp.folder);
    again.scan();
    again.installPresets();
    CHECK (again.findTone ("punk-crunch") == nullptr);
    CHECK_NEAR (again.findTone ("punk-lead")->get ("amp.gain"), 0.11, 1e-6);
    CHECK (again.findBoard ("punk-board") == nullptr);
    CHECK (! again.changedOutside());
}

TEST_CASE ("Library: a library that has the first presets is given only the ones added since")
{
    TempFolder temp;
    {
        Library library (temp.folder);
        library.scan();
        library.installPresets();
        library.deleteTone ("reggae-skank");
        library.deleteTone ("punk-crunch");
    }
    // As the first version of the presets left it.
    temp.folder.getChildFile (".guitarrero/presets.json").replaceWithText (R"({ "version": 1 })");

    Library library (temp.folder);
    library.scan();
    CHECK (library.findTone ("reggae-skank") == nullptr);
    library.installPresets();
    REQUIRE (library.findTone ("reggae-skank") != nullptr);
    CHECK (library.findTone ("reggae-skank")->style == "Reggae");
    CHECK (library.findTone ("punk-crunch") == nullptr);        // deleted by the player, and not a new one
    CHECK (library.tones().size() == guitarrero::presetTones().size() - 1);
}

TEST_CASE ("Library: pedalboards can be created, changed and deleted")
{
    TempFolder temp;
    Library library (temp.folder);
    library.scan();

    const auto id = library.createBoard ("Live rig", { { "a", 0.8f }, { "", 1.0f }, { "c", 1.0f }, { "d", 1.0f }, { "e", 1.0f } });
    CHECK (id == "live-rig");
    REQUIRE (library.findBoard (id) != nullptr);
    CHECK (library.findBoard (id)->slots.size() == 4);          // a board holds four
    CHECK (library.createBoard ("Live rig", {}) == "live-rig-2");
    CHECK (library.createBoard ("", {}) == "new-board");

    auto board = *library.findBoard (id);
    board.name = "Live rig, louder";
    board.slots[0].fader = 1.5f;
    CHECK (library.saveBoard (board));

    Library again (temp.folder);
    again.scan();
    REQUIRE (again.findBoard (id) != nullptr);
    CHECK (again.findBoard (id)->name == "Live rig, louder");
    CHECK_NEAR (again.findBoard (id)->slots[0].fader, 1.5, 1e-6);
    CHECK (again.findBoard (id)->slots[1].tone.empty());
    CHECK (again.boards().size() == 3);

    CHECK (library.deleteBoard (id));
    CHECK (! library.deleteBoard (id));
    CHECK (! temp.folder.getChildFile ("boards/live-rig.json").existsAsFile());

    // Boards sync like the rest of the library.
    DiskSyncStorage storage (temp.folder, "Test");
    guitarrero::SyncIndex index;
    REQUIRE (storage.index (index));
    CHECK (index.find ("boards/live-rig-2.json") != nullptr);
}

TEST_CASE ("Controller: a board saved in one song is recalled in another")
{
    Rig rig;
    auto& controller = *rig.controller;

    // A new library starts every song on the first preset board, mod strip and all.
    REQUIRE (controller.tones().slotTone (0) != nullptr);
    CHECK (controller.tones().slotTone (0)->id == "metalcore-rhythm");
    CHECK (controller.tones().mod (0).available);
    CHECK (controller.tones().mod (0).name == "Amp Gain");
    CHECK (controller.tones().mod (1).name == "Delay Mix");
    CHECK (controller.tones().slotTone (3)->id == "metalcore-ambient");

    // Build a set of four in song 1 and keep it.
    controller.tones().assignTone (0, "reggae-rhythm");
    controller.tones().assignTone (1, "reggae-lead");
    controller.tones().assignTone (2, "glass-clean");
    controller.tones().assignTone (3, {});
    controller.mixer().setSlotFader (1, 1.4f);
    const auto id = controller.tones().saveBoard ("Sunday set");
    CHECK (id == "sunday-set");
    REQUIRE (rig.library->findBoard (id) != nullptr);
    CHECK (rig.library->findBoard (id)->slots.size() == 3);

    // Song 2 has other tones; recall the board there.
    controller.selectSong (1);
    CHECK (controller.tones().slotTone (0)->id == "metalcore-rhythm");
    controller.tones().selectSlot (3);
    controller.document().edit ([] (guitarrero::SongUserData& data) { data.slots[1].colour = 0x00e0d6; });
    controller.tones().loadBoard (id);
    CHECK (controller.songData().slots[1].colour == 0x00e0d6);     // the board brings tones and levels, not colours
    CHECK (controller.tones().slotTone (0)->id == "reggae-rhythm");
    CHECK (controller.tones().slotTone (1)->id == "reggae-lead");
    CHECK (controller.tones().slotTone (2)->id == "glass-clean");
    CHECK (controller.tones().slotTone (3) == nullptr);
    CHECK_NEAR (controller.mixer().slotFader (1), 1.4, 1e-6);
    CHECK (controller.tones().liveSlot() == 0);                 // the slot that was live is empty now: the first tone takes over
    REQUIRE (controller.tones().slotChain (1) != nullptr);
    CHECK (controller.tones().slotChain (1)->findBlock ("delay") >= 0);

    // The board is a set of references: the songs are independent of it afterwards.
    controller.tones().deleteBoard (id);
    CHECK (rig.library->findBoard (id) == nullptr);
    CHECK (controller.tones().slotTone (0)->id == "reggae-rhythm");
    controller.tones().loadBoard ("no-such-board");
    CHECK (controller.tones().slotTone (0)->id == "reggae-rhythm");

    // And it is saved with the song.
    rig.stop();
    Library reopened (rig.temp.folder);
    reopened.scan();
    CHECK (reopened.loadUserData ("song-2").slots[1].tone == "reggae-lead");
}

TEST_CASE ("Controller: the mod strip moves the live tone's mod control without rewriting the tone")
{
    Rig rig;
    auto& controller = *rig.controller;
    controller.tones().assignTone (0, "metalcore-lead");        // its mod control is the delay mix, 5% to 50%

    auto mod = controller.tones().mod (0);
    REQUIRE (mod.available);
    CHECK (mod.name == "Delay Mix");
    CHECK (mod.reading == "22%");
    CHECK_NEAR (mod.position, (0.22 - 0.05) / 0.45, 1e-3);

    controller.tones().setModPosition (0, 1.0f);
    CHECK_NEAR (controller.tones().controlValue (0, "delay.mix"), 0.5, 1e-6);
    CHECK_NEAR (controller.tones().mod (0).position, 1.0, 1e-6);
    CHECK (controller.tones().mod (0).reading == "50%");
    controller.tones().setModPosition (0, 0.0f);
    CHECK_NEAR (controller.tones().controlValue (0, "delay.mix"), 0.05, 1e-6);

    // A performance, not an edit: the tone in the library is as it was.
    CHECK_NEAR (rig.library->findTone ("metalcore-lead")->get ("delay.mix"), 0.22, 1e-6);
    CHECK (controller.songData().lanes.empty());

    // Moved while the song plays, it is still a performance: nothing is written into the song.
    controller.playhead().padTapped (0.0);
    runAudio (*rig.host, 0.6);
    controller.tones().setModPosition (0, 1.0f);
    runAudio (*rig.host, 0.6);
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);
    CHECK (controller.songData().lanes.empty());
    CHECK_NEAR (rig.library->findTone ("metalcore-lead")->get ("delay.mix"), 0.22, 1e-6);

    // An empty slot, a tone without a mod control, and nonsense slots have no strip.
    controller.tones().assignTone (3, {});
    CHECK (! controller.tones().mod (3).available);
    CHECK (! controller.tones().mod (9).available);
    controller.tones().setModPosition (3, 0.5f);
    controller.tones().setModPosition (-1, 0.5f);

    // Choosing another control, or none, in the tone builder is followed at once.
    controller.tones().editTone ("metalcore-lead", [] (guitarrero::Tone& tone) { tone.mod = { "amp.gain", 0.2f, 0.8f }; });
    CHECK (controller.tones().mod (0).name == "Amp Gain");
    controller.tones().setModPosition (0, 0.5f);
    CHECK_NEAR (controller.tones().controlValue (0, "amp.gain"), 0.5, 1e-6);
    controller.tones().editTone ("metalcore-lead", [] (guitarrero::Tone& tone) { tone.mod = {}; });
    CHECK (! controller.tones().mod (0).available);

    // A mod control whose block has been removed from the chain simply goes quiet.
    controller.tones().editTone ("metalcore-lead", [] (guitarrero::Tone& tone)
    {
        tone.mod = { "delay.mix", 0.0f, 1.0f };
        tone.chain.erase (std::remove_if (tone.chain.begin(), tone.chain.end(), [] (const guitarrero::BlockState& b) { return b.id == "delay"; }), tone.chain.end());
    });
    CHECK (! controller.tones().mod (0).available);
}

TEST_CASE ("Controller: an expression pedal moves the live tone's mod control from the MIDI thread")
{
    Rig rig;
    auto& controller = *rig.controller;
    controller.tones().assignTone (0, "metalcore-lead");        // delay mix, 5% to 50%
    controller.tones().assignTone (1, "glass-clean");           // reverb mix, 0% to 60%
    CHECK (controller.rigSettings().expressionController() == 11);
    CHECK (controller.rigSettings().lastControllerReceived() == "none yet");

    std::thread pedal ([&controller] { controller.handleController (1, 11, 127); });
    pedal.join();
    CHECK_NEAR (controller.tones().controlValue (0, "delay.mix"), 0.5, 1e-6);
    CHECK_NEAR (controller.tones().mod (0).position, 1.0, 1e-6);
    CHECK (controller.rigSettings().lastControllerReceived() == "controller 11 at 127");

    controller.handleController (1, 11, 0);
    CHECK_NEAR (controller.tones().controlValue (0, "delay.mix"), 0.05, 1e-6);

    // Other controllers are not the pedal.
    controller.handleController (1, 7, 127);
    CHECK_NEAR (controller.tones().controlValue (0, "delay.mix"), 0.05, 1e-6);

    // It follows whichever tone is live, and leaves the others where they are.
    controller.tones().selectSlot (1);
    controller.handleController (3, 11, 127);
    CHECK_NEAR (controller.tones().controlValue (1, "reverb.mix"), 0.6, 1e-6);
    CHECK_NEAR (controller.tones().controlValue (0, "delay.mix"), 0.05, 1e-6);

    // The pedal's controller number can be changed to suit the pedal.
    controller.rigSettings().setExpressionController (4);
    controller.handleController (1, 11, 0);
    CHECK_NEAR (controller.tones().controlValue (1, "reverb.mix"), 0.6, 1e-6);
    controller.handleController (1, 4, 0);
    CHECK_NEAR (controller.tones().controlValue (1, "reverb.mix"), 0.0, 1e-6);
    controller.rigSettings().setExpressionController (900);
    CHECK (controller.rigSettings().expressionController() == 127);

    // While tuning there is no live tone, and nothing to move.
    controller.tones().setTuning (true);
    controller.handleController (1, 127, 64);
    controller.tones().setTuning (false);

    // Moved while the song plays, the pedal is a performance too: the song gets no lane.
    controller.rigSettings().setExpressionController (11);
    controller.tones().selectSlot (0);
    controller.playhead().padTapped (0.0);
    runAudio (*rig.host, 0.6);
    controller.handleController (1, 11, 127);
    runAudio (*rig.host, 0.6);
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);
    CHECK (controller.songData().findLane (0, "delay.mix") == nullptr);
}

TEST_CASE ("Controller: a control given to an LFO in the tone builder moves at once, and stops when taken off")
{
    Rig rig;
    auto& controller = *rig.controller;
    controller.tones().assignTone (0, "metalcore-lead");        // its delay mix is set at 22%
    controller.tones().editTone ("metalcore-lead", [] (guitarrero::Tone& tone) { guitarrero::moveWithLfo (tone, "delay.mix", 1.0f); });

    const auto movedBy = [&controller]
    {
        const auto chain = controller.tones().slotChain (0);
        int block = 0, param = 0;
        return chain != nullptr && chain->resolve ("delay.mix", block, param) && chain->isMoved (block, param)
                   ? chain->offset (block, param) : -1.0f;
    };

    // Over a bar, even with the song stopped, it pushes the mix up and lets it back.
    float lowest = 1.0f, highest = -1.0f;
    for (int i = 0; i < 30; ++i)
    {
        runAudio (*rig.host, 0.1);
        lowest = std::min (lowest, movedBy());
        highest = std::max (highest, movedBy());
    }
    CHECK (lowest >= 0.0f);
    CHECK (highest - lowest > 0.5f);
    CHECK_NEAR (controller.tones().controlValue (0, "delay.mix"), 0.22, 1e-6);         // the setting stays where it was

    // How far is a setting like any other: the chain takes it up as it is.
    const auto chain = controller.tones().slotChain (0);
    controller.tones().editTone ("metalcore-lead", [] (guitarrero::Tone& tone) { tone.set ("lfo.amount1", 0.4f); });
    CHECK (controller.tones().slotChain (0) == chain);
    CHECK_NEAR (chain->get ("lfo.amount1"), 0.4, 1e-6);

    // So is where its range starts: set to the end too, the LFO holds the control there.
    controller.tones().editTone ("metalcore-lead", [] (guitarrero::Tone& tone)
    {
        guitarrero::setRouteRange (tone, guitarrero::routesTo (tone, "delay.mix").front(), -0.1f, -0.1f);
    });
    CHECK (controller.tones().slotChain (0) == chain);
    runAudio (*rig.host, 0.1);
    CHECK_NEAR (movedBy(), -0.1, 1e-4);

    // Taken off, the control is left alone.
    controller.tones().editTone ("metalcore-lead", [] (guitarrero::Tone& tone) { guitarrero::stopMoving (tone, "delay.mix"); });
    runAudio (*rig.host, 0.1);
    CHECK (movedBy() == -1.0f);
    int block = 0, param = 0;
    REQUIRE (controller.tones().slotChain (0)->resolve ("delay.mix", block, param));
    CHECK (controller.tones().slotChain (0)->offset (block, param) == 0.0f);
}

TEST_CASE ("Controller: fades, levels and faders are undone and redone, a fader's move as one step")
{
    Rig rig;
    auto& controller = *rig.controller;
    CHECK (! controller.canUndo());
    CHECK (! controller.undo());

    controller.playhead().setRange ({ 8.0, 16.0 });
    REQUIRE (controller.arranger().fadeRange (Arranger::Fade::in));
    REQUIRE (controller.arranger().setVolumeAcross ({ 0.0, 4.0 }, 0.3f));
    CHECK (controller.arranger().rangeFades (Arranger::Fade::in));
    CHECK_NEAR (controller.arranger().volumeAt ({ 0.0, 4.0 }), 0.3, 1e-6);

    REQUIRE (controller.undo());
    CHECK_NEAR (controller.arranger().volumeAt ({ 0.0, 4.0 }), guitarrero::fullVolume, 1e-6);
    CHECK (controller.arranger().rangeFades (Arranger::Fade::in));
    REQUIRE (controller.undo());
    CHECK (! controller.arranger().rangeFades (Arranger::Fade::in));
    CHECK (controller.songData().volume.empty());
    CHECK (! controller.canUndo());

    REQUIRE (controller.redo());
    CHECK (controller.arranger().rangeFades (Arranger::Fade::in));
    CHECK (controller.canRedo());

    // A new edit leaves nothing to redo.
    REQUIRE (controller.arranger().giveRangeTo (1));
    CHECK (! controller.canRedo());

    // Moving a fader is one step, however many times it moved on the way.
    const float before = controller.mixer().slotFader (0);
    for (int i = 1; i <= 10; ++i)
        controller.mixer().setSlotFader (0, 0.1f * (float) i);
    REQUIRE (controller.undo());
    CHECK_NEAR (controller.mixer().slotFader (0), before, 1e-6);
    CHECK_NEAR (controller.session().rack().fader (0), before, 1e-6);
    CHECK (guitarrero::slotAt (controller.songData().switches, 10.0) == 1);
}

TEST_CASE ("Controller: edits wait for a save, and are kept with their song until then")
{
    Rig rig;
    auto& controller = *rig.controller;
    const auto onDisk = [&rig] { Library reopened (rig.temp.folder); reopened.scan(); return reopened.loadUserData ("song-1"); };
    CHECK (! controller.hasUnsavedChanges());

    controller.playhead().setRange ({ 8.0, 16.0 });
    REQUIRE (controller.arranger().fadeRange (Arranger::Fade::out));
    CHECK (controller.hasUnsavedChanges());
    pump (1500);
    CHECK (onDisk().volume.empty());

    // Another song and back: the edit and the step to undo it are still there, and still not saved.
    controller.selectSong (1);
    CHECK (! controller.canUndo());
    CHECK (controller.hasUnsavedChanges());
    controller.selectSong (0);
    controller.playhead().setRange ({ 8.0, 16.0 });
    CHECK (controller.arranger().rangeFades (Arranger::Fade::out));
    CHECK (controller.canUndo());
    CHECK (onDisk().volume.empty());

    // An edit to a song left behind is saved with the rest.
    controller.selectSong (1);
    controller.document().edit ([] (guitarrero::SongUserData& data) { data.programChange = 12; });
    controller.selectSong (2);
    controller.save();
    CHECK (! controller.hasUnsavedChanges());
    CHECK (! onDisk().volume.empty());
    Library reopened (rig.temp.folder);
    reopened.scan();
    CHECK (reopened.loadUserData ("song-2").programChange == 12);

    // Undone after the save, it is unsaved again.
    controller.selectSong (0);
    REQUIRE (controller.undo());
    CHECK (controller.hasUnsavedChanges());

    // Quitting without saving leaves the library as it was saved.
    rig.controller.reset();
    CHECK (! onDisk().volume.empty());
}

TEST_CASE ("Controller: a recording and a copy of the range are undone with the reference take")
{
    Rig rig;
    auto& controller = *rig.controller;
    controller.setMode (Controller::Mode::playback);

    controller.playhead().setTakeRecording (true);
    controller.playhead().togglePlay();
    runAudio (*rig.host, 4.0 + 15.5, 0.2f);
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);
    REQUIRE (controller.arranger().hasTake());
    const auto recorded = controller.session().take();
    REQUIRE (recorded != nullptr);

    // Copying bars 3-4 over bars 6-7, after a quiet punch into them.
    controller.playhead().setRange ({ 20.0, 28.0 });
    controller.playhead().setTakeRecording (true);
    controller.playhead().togglePlay();
    runAudio (*rig.host, 4.0 + 8.5, 0.0f);
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);
    CHECK (takeLevel (*controller.session().take(), 20.1, 27.9) < 0.01);
    controller.playhead().setRange ({ 8.0, 16.0 });
    REQUIRE (! controller.arranger().copyRangeTo (20.0).isEmpty());
    CHECK (takeLevel (*controller.session().take(), 20.1, 27.9) > 0.1);

    // The copy goes in one step, the punch in another, the first recording in a third.
    REQUIRE (controller.undo());
    CHECK (takeLevel (*controller.session().take(), 20.1, 27.9) < 0.01);
    REQUIRE (controller.undo());
    CHECK (controller.session().take() == recorded);
    CHECK (takeLevel (*recorded, 20.1, 27.9) > 0.1);       // the punch went into a copy of it
    REQUIRE (controller.undo());
    CHECK (controller.session().take() == nullptr);
    CHECK (! controller.arranger().hasTake());

    REQUIRE (controller.redo());
    CHECK (controller.session().take() == recorded);
    CHECK (controller.arranger().hasTake());
}

TEST_CASE ("Controller: the recorded guitar is cleared across the range")
{
    Rig rig;
    auto& controller = *rig.controller;
    controller.setMode (Controller::Mode::playback);

    controller.playhead().setTakeRecording (true);
    controller.playhead().togglePlay();
    runAudio (*rig.host, 4.0 + 15.5, 0.2f);
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);

    CHECK ((! controller.arranger().clearTakeInRange()));                   // no range yet
    controller.playhead().setRange ({ 8.0, 16.0 });
    REQUIRE (controller.arranger().clearTakeInRange());

    auto take = controller.session().take();
    REQUIRE (take != nullptr);
    CHECK (takeLevel (*take, 8.1, 15.9) < 1.0e-6);
    CHECK (takeLevel (*take, 4.1, 7.9) > 0.1);
    CHECK (takeLevel (*take, 16.1, 19.9) > 0.1);
}

namespace
{
    /// A bounce read back: its channels, and how loud a stretch of seconds of the left one is.
    struct ReadBack
    {
        double sampleRate = 0.0;
        int channels = 0;
        juce::AudioBuffer<float> audio;

        double level (double fromSecond, double toSecond) const
        {
            const int first = (int) (fromSecond * sampleRate), last = juce::jmin (audio.getNumSamples(), (int) (toSecond * sampleRate));
            return last > first ? audio.getRMSLevel (0, first, last - first) : 0.0;
        }
    };

    ReadBack readBounce (const juce::File& file)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        ReadBack back;
        if (reader == nullptr)
            return back;
        back.sampleRate = reader->sampleRate;
        back.channels = (int) reader->numChannels;
        back.audio.setSize (back.channels, (int) reader->lengthInSamples);
        reader->read (&back.audio, 0, (int) reader->lengthInSamples, 0, true, true);
        return back;
    }
}

TEST_CASE ("Controller: a song is bounced to a file, as the full mix or the guitar through its tones alone")
{
    Rig rig;
    auto& controller = *rig.controller;

    // The guitar alone needs a take to bounce.
    CHECK (controller.bounce (Controller::BounceKind::guitarOnly).isNotEmpty());
    CHECK (! controller.isBouncing());

    // A second of guitar from the top of the song, the backing's two seconds playing under it.
    controller.setMode (Controller::Mode::playback);
    controller.playhead().setTakeRecording (true);
    controller.playhead().padTapped (0.0);
    runAudio (*rig.host, 5.0, 0.2f);
    controller.playhead().stop();
    runAudio (*rig.host, 0.2);
    REQUIRE (controller.arranger().hasTake());

    const auto bounceOf = [&] (Controller::BounceKind kind)
    {
        REQUIRE (controller.bounce (kind).isEmpty());
        CHECK (controller.isBouncing());
        CHECK (controller.bounce (kind).isNotEmpty());          // one at a time
        REQUIRE (pumpUntil ([&] { return ! controller.isBouncing(); }, 60000));
        CHECK (controller.lastBounceError().isEmpty());
        CHECK (controller.lastBounce() == controller.bounceFile (kind));
        return readBounce (controller.lastBounce());
    };

    const auto full = bounceOf (Controller::BounceKind::fullMix);
    const auto guitar = bounceOf (Controller::BounceKind::guitarOnly);
    CHECK (controller.bounceFile (Controller::BounceKind::fullMix).getFileName() == "Song 1 - full mix.wav");
    CHECK (controller.bounceFile (Controller::BounceKind::guitarOnly).getFileName() == "Song 1 - guitar.wav");
    CHECK (controller.lastBounce().isAChildOf (rig.temp.folder.getChildFile ("bounces")));

    // The whole song, sixteen seconds, in stereo at the take's rate.
    for (const auto* bounced : { &full, &guitar })
    {
        CHECK (bounced->channels == 2);
        CHECK (bounced->sampleRate == 48000.0);
        CHECK (bounced->audio.getNumSamples() >= 16 * 48000);
    }

    // The guitar is in both; where it has stopped and the backing plays on, only the full mix has anything.
    CHECK (guitar.level (0.2, 0.9) > 0.001);
    CHECK (full.level (0.2, 0.9) > 0.001);
    CHECK (full.level (1.4, 1.9) > 4.0 * guitar.level (1.4, 1.9));
    CHECK (full.level (1.4, 1.9) > 0.01);
}

// --- Rig settings ------------------------------------------------------------------------

TEST_CASE ("RigSettings: what the player sets is kept, within bounds, and is there again next time")
{
    TempFolder temp;
    juce::PropertiesFile::Options options;
    options.storageFormat = juce::PropertiesFile::storeAsXML;
    juce::PropertiesFile file (temp.folder.getChildFile ("settings.xml"), options);

    AudioHost host;
    REQUIRE (host.prepareOffline (48000.0, 512).isEmpty());
    {
        guitarrero::MidiRemote remote (host.session());
        RigSettings rig (host, remote, &file);
        CHECK (rig.launchChannels() == (1u << 15));         // channel 16 when nothing was chosen
        CHECK (rig.expressionController() == 11);
        CHECK (rig.tunerReference() == 440.0);

        int changes = 0;
        struct Counter final : juce::ChangeListener
        {
            explicit Counter (int& n) : count (n) {}
            void changeListenerCallback (juce::ChangeBroadcaster*) override { ++count; }
            int& count;
        } counter (changes);
        rig.addChangeListener (&counter);

        rig.setInputTrim (2.0f);
        rig.setLaunchDelayMs (-60000.0);
        rig.setExpressionController (900);
        rig.setLaunchChannels (1u << 4);
        rig.setTunerReference (500.0);
        rig.setClickChannel (1);
        rig.setMonoOutput (true);
        pump (50);
        rig.removeChangeListener (&counter);

        CHECK (rig.inputTrim() == 1.0f);
        CHECK (rig.launchDelayMs() == -5000.0);
        CHECK (remote.launchDelayMs() == -5000.0);
        CHECK (rig.expressionController() == 127);
        CHECK (rig.launchChannels() == (1u << 4));
        CHECK (rig.tunerReference() == 466.0);
        CHECK (changes > 0);
    }

    // A new start reads them back, into the MIDI remote and the tuner too.
    guitarrero::MidiRemote remote (host.session());
    host.tuner().setReference (440.0);
    RigSettings again (host, remote, &file);
    CHECK (again.inputTrim() == 1.0f);
    CHECK (remote.launchDelayMs() == -5000.0);
    CHECK (remote.expressionController() == 127);
    CHECK (remote.channels() == (1u << 4));
    CHECK (again.tunerReference() == 466.0);
    again.applyToDevice();
    CHECK (host.getClickChannel() == 1);
    CHECK (again.monoOutput());
    CHECK (host.isMonoOutput());
}

TEST_CASE ("AudioHost: mono puts both sides summed on the left output and leaves the right silent")
{
    const std::vector<float> left { 1.0f, 0.5f, -1.0f, 0.25f }, right { 0.0f, 0.5f, 1.0f, -0.25f };
    const auto render = [&] (int outputs, bool mono)
    {
        std::vector<std::vector<float>> bufs ((size_t) outputs, std::vector<float> (4, 9.0f));
        std::vector<float*> ptrs;
        for (auto& b : bufs)
            ptrs.push_back (b.data());
        AudioHost::writeOutputs (left.data(), right.data(), ptrs.data(), outputs, 0, 4, mono);
        return bufs;
    };

    const auto mono = render (2, true);
    for (size_t i = 0; i < 4; ++i)
    {
        CHECK (mono[0][i] == 0.5f * (left[i] + right[i]));
        CHECK (mono[1][i] == 0.0f);
    }

    const auto stereo = render (2, false);
    CHECK (stereo[0] == left);
    CHECK (stereo[1] == right);

    const auto more = render (4, true);
    CHECK (more[2][0] == 0.0f);
    CHECK (more[3][3] == 0.0f);

    // A single output is always the sum, whatever the setting.
    CHECK (render (1, false)[0][0] == 0.5f);
}

// --- Bouncer ------------------------------------------------------------------------------

namespace
{
    /// A bounce of a second of guitar through the library's first tone, over a song of a given length.
    Bouncer::Request guitarBounce (const Library& library, const juce::File& target, double lengthBeats)
    {
        Bouncer::Request request;
        auto take = std::make_shared<guitarrero::AudioClip>();
        take->sampleRate = 48000.0;
        take->pcmFloat.resize (48000);
        for (size_t i = 0; i < take->pcmFloat.size(); ++i)
            take->pcmFloat[i] = 0.2f * (float) std::sin (2.0 * 3.14159265358979323846 * 220.0 * (double) i / 48000.0);
        request.source.take = take;

        const auto& tone = library.tones().front();
        request.tones[tone.id] = tone;
        request.data.slots.push_back ({ tone.id, 1.0f });
        request.song.id = "bounced";
        request.song.bpm = 120.0;
        request.song.lengthBeats = lengthBeats;
        request.song.sections.push_back ({ "All", 0.0, 0x808080 });
        request.target = target;
        return request;
    }
}

TEST_CASE ("Bouncer: one bounce at a time is written to its file, and a stopped one writes none")
{
    Rig rig (1);
    Bouncer bouncer (*rig.library, rig.host->resources());
    int finished = 0;
    bouncer.onFinished = [&finished] { ++finished; };

    const auto target = rig.temp.folder.getChildFile ("bounces/short.wav");
    REQUIRE (bouncer.start (guitarBounce (*rig.library, target, 4.0)));
    CHECK (bouncer.isRunning());
    CHECK (! bouncer.start (guitarBounce (*rig.library, target, 4.0)));
    REQUIRE (pumpUntil ([&] { return ! bouncer.isRunning(); }, 60000));
    CHECK (finished == 1);
    CHECK (bouncer.lastError().isEmpty());
    CHECK (bouncer.lastFile() == target);
    CHECK (target.existsAsFile());
    CHECK (bouncer.progress() > 0.99f);

    // An hour of song, stopped straight away.
    const auto stopped = rig.temp.folder.getChildFile ("bounces/long.wav");
    REQUIRE (bouncer.start (guitarBounce (*rig.library, stopped, 7200.0)));
    bouncer.cancel();
    REQUIRE (pumpUntil ([&] { return ! bouncer.isRunning(); }, 60000));
    CHECK (finished == 2);
    CHECK (bouncer.lastError() == "Bounce stopped");
    CHECK (bouncer.lastFile() == juce::File());
    CHECK (! stopped.existsAsFile());
}

TEST_CASE ("Arranger: what the range does is one step to undo, and nothing is done without a range or while recording")
{
    TempFolder temp;
    addSong (temp.folder, "song-1", "Song 1", 32.0, false);
    AudioHost host;
    REQUIRE (host.prepareOffline (48000.0, 512).isEmpty());
    Library library (temp.folder);
    library.scan();
    const auto clean = library.createTone ("Clean", "clean-glass");
    SongDocument doc (library, host.session());
    juce::ChangeBroadcaster screens;
    Playhead playhead (host, doc, screens);
    Arranger arranger (host, doc, playhead, screens);
    doc.onEdited = [&doc] { doc.layOut(); };

    guitarrero::SongEdits edits;
    edits.data.slots = { { clean, 1.0f } };
    doc.open (*library.findSong ("song-1"), std::move (edits));

    CHECK (! arranger.giveRangeTo (0));
    CHECK (! arranger.fadeRange (Arranger::Fade::in));

    playhead.setRange ({ 8.0, 16.0 });
    CHECK (! arranger.giveRangeTo (1));         // an empty slot
    CHECK (arranger.giveRangeTo (0));
    CHECK (arranger.rangePlays (0));
    CHECK (arranger.fadeRange (Arranger::Fade::out));
    CHECK (arranger.rangeFades (Arranger::Fade::out));
    CHECK (arranger.levelStretchFor ({ 12.0, 14.0 }).start == 8.0);
    CHECK (arranger.levelStretchFor ({ 20.0, 22.0 }).start == 20.0);

    // A lane drawn across a stretch, and the range coloured.
    const Arranger::Lane volume;      // the guitar's volume pedal
    CHECK (arranger.laneExists (volume));
    CHECK (arranger.drawLane (volume, { 0.0, 4.0 }, { { 0.0, 0.5f }, { 4.0, 0.5f } }));
    CHECK (! arranger.lanePoints (volume).empty());
    CHECK (arranger.colourRange (0x00e0d6));
    CHECK (arranger.rangeColour() == 0x00e0d6u);

    // Each was one step: four back, the song is as it was.
    auto& history = doc.edits().history;
    int steps = 0;
    for (; history.canUndo(); ++steps)
        doc.restore (history.undo (doc.state()));
    doc.layOut();
    CHECK (steps == 4);
    CHECK (doc.data().switches.empty());
    CHECK (doc.data().volume.empty());
    CHECK (arranger.rangeColour() != 0x00e0d6u);

    // Not while a take records.
    playhead.allowRecording (true);
    playhead.setTakeRecording (true);
    REQUIRE (playhead.isTakeRecording());
    CHECK (! arranger.setSongLength (40.0));
    CHECK (arranger.copyRangeTo (20.0).isEmpty());
    playhead.setTakeRecording (false);
    CHECK (arranger.setSongLength (40.0));
    CHECK (doc.song().lengthBeats == 40.0);
}

TEST_CASE ("Playhead: the range stays within the song, the loop goes only with one, and recording only where allowed")
{
    TempFolder temp;
    addSong (temp.folder, "song-1", "Song 1", 32.0, false);
    AudioHost host;
    REQUIRE (host.prepareOffline (48000.0, 512).isEmpty());
    Library library (temp.folder);
    library.scan();
    SongDocument doc (library, host.session());
    juce::ChangeBroadcaster screens;
    Playhead playhead (host, doc, screens);

    // With no song there is nothing to pick or record.
    playhead.setRange ({ 4.0, 8.0 });
    CHECK (! playhead.hasRange());

    doc.open (*library.findSong ("song-1"), {});
    playhead.setLoopEnabled (true);
    CHECK (! playhead.isLoopEnabled());
    playhead.setRange ({ 24.0, 40.0 });
    CHECK (playhead.range().end == 32.0);
    playhead.setLoopEnabled (true);
    CHECK (playhead.isLoopEnabled());

    // Phrase by phrase, cut short at the end.
    playhead.setRange ({ 0.0, 8.0 });
    CHECK (playhead.stepRange (1));
    CHECK (playhead.range().start == 8.0);
    CHECK (playhead.stepRange (-1));
    CHECK (playhead.range().start == 0.0);
    CHECK (! playhead.stepRange (-1));

    // Laid out shorter, the range keeps within the song.
    playhead.setRange ({ 24.0, 32.0 });
    doc.edit ([&doc] (guitarrero::SongUserData& data)
    {
        auto laid = guitarrero::structureOf (doc.imported(), data);
        guitarrero::setLength (laid, 28.0);
        data.structure = std::move (laid);
    });
    playhead.songLaidOut();
    CHECK (playhead.range().end == doc.song().lengthBeats);

    // Recording waits for playback mode, and stops when it is left.
    playhead.setTakeRecording (true);
    CHECK (! playhead.isTakeRecording());
    playhead.allowRecording (true);
    playhead.setTakeRecording (true);
    CHECK (playhead.isTakeRecording());
    playhead.allowRecording (false);
    CHECK (! playhead.isTakeRecording());

    // A new song starts with no range.
    playhead.songLoaded();
    CHECK (! playhead.hasRange());
    CHECK (! playhead.isLoopEnabled());
}

TEST_CASE ("Tones: a slot's tone is the song's to undo, a tone's edits the library's, and a reshaped tone asks for new chains")
{
    TempFolder temp;
    addSong (temp.folder, "song-1", "Song 1", 32.0, false);
    AudioHost host;
    REQUIRE (host.prepareOffline (48000.0, 512).isEmpty());
    Library library (temp.folder);
    library.scan();
    guitarrero::MidiRemote remote (host.session());
    SongDocument doc (library, host.session());
    juce::ChangeBroadcaster screens;
    Tones tones (library, host, remote, doc, screens);
    std::vector<bool> chainsChanged;
    tones.onChainsChanged = [&chainsChanged] (bool everySong) { chainsChanged.push_back (everySong); };
    doc.onEdited = [&] { host.session().replaceSong (tones.prepare (doc.song(), doc.data())); tones.songPushed(); };

    const auto clean = library.createTone ("Clean", "clean-glass");
    const auto lead = library.createTone ("Lead", "boogie-mark");
    doc.open (*library.findSong ("song-1"), {});
    host.session().loadSong (tones.prepare (doc.song(), doc.data()));

    tones.assignTone (0, clean);
    tones.assignTone (1, lead);
    REQUIRE (tones.slotTone (1) != nullptr);
    CHECK (tones.slotTone (1)->id == lead);
    CHECK (tones.slotChain (1) != nullptr);
    CHECK (tones.slotTone (2) == nullptr);
    CHECK (tones.moveSlot (1, 2));
    CHECK (tones.slotTone (2)->id == lead);
    CHECK (doc.edits().history.canUndo());

    // Choosing a tone ends tuning.
    tones.selectSlot (2);
    tones.setTuning (true);
    CHECK (tones.liveSlot() == guitarrero::ToneRack::noSlot);
    tones.selectSlot (0);
    CHECK (! tones.isTuning());
    CHECK (tones.liveSlot() == 0);

    // A setting is taken up by the chain there is; a block taken out needs new chains everywhere.
    tones.moveControl (2, "amp.gain", 0.3f);
    CHECK_NEAR (tones.controlValue (2, "amp.gain"), 0.3, 1e-6);
    CHECK (chainsChanged.empty());
    CHECK (tones.hasUnsavedEdits());
    tones.editTone (lead, [] (guitarrero::Tone& t) { t.chain.pop_back(); });
    REQUIRE (chainsChanged.size() == 1);
    CHECK (chainsChanged[0]);
    tones.saveEdits();
    CHECK (! tones.hasUnsavedEdits());

    // Auditioning borrows the live slot; ending it asks for the song's own chain back.
    tones.auditionTone (lead);
    CHECK (tones.auditionChain() != nullptr);
    tones.endAudition();
    REQUIRE (chainsChanged.size() == 2);
    CHECK (! chainsChanged[1]);
}

TEST_CASE ("Mixer: a channel's move is one step of the song, the groups' levels the setlist's")
{
    TempFolder temp;
    addSong (temp.folder, "song-1", "Song 1");
    Library library (temp.folder);
    library.scan();
    guitarrero::Session session;
    SongDocument doc (library, session);
    Mixer mixer (library, nullptr, session, doc);

    guitarrero::SongEdits edits;
    edits.data.slots = { { "a", 1.0f }, { "b", 1.0f } };
    doc.open (*library.findSong ("song-1"), std::move (edits));

    mixer.setSlotFader (1, 0.5f);
    mixer.setSlotFader (1, 0.4f);
    mixer.setStemMix (0, { 0.7f, true });
    CHECK (mixer.slotFader (1) == 0.4f);
    CHECK (mixer.slotFader (3) == 1.0f);
    CHECK (mixer.stemMix (0).mute);
    CHECK (mixer.stemColour (1) == 0x2f6fe6u);      // the song's own
    doc.restore (doc.edits().history.undo (doc.state()));
    CHECK (mixer.stemMix (0).gain == 1.0f);
    doc.restore (doc.edits().history.undo (doc.state()));
    CHECK (mixer.slotFader (1) == 1.0f);

    // The groups' levels go with the setlist, and the backing is not heard live.
    const auto set = library.createSetlist ("Gig");
    mixer.loadLevels (set);
    mixer.setBackingFader (0.5f);
    CHECK (mixer.levelsUnsaved());
    CHECK (session.stems().getLevel() == 0.5f);
    mixer.setBackingHeard (false);
    CHECK (session.stems().getLevel() == 0.0f);
    CHECK (mixer.saveLevels (set));
    CHECK (! mixer.levelsUnsaved());
    CHECK (library.findSetlist (set)->backingLevel == 0.5f);
    mixer.setBackingFader (2.0f);
    mixer.loadLevels (set);
    CHECK (mixer.backingFader() == 0.5f);
}

TEST_CASE ("Mixer: the click is a fader of the song, under the backing's, and silent live")
{
    TempFolder temp;
    addSong (temp.folder, "song-1", "Song 1");
    Library library (temp.folder);
    library.scan();
    guitarrero::Session session;
    SongDocument doc (library, session);
    Mixer mixer (library, nullptr, session, doc);
    doc.open (*library.findSong ("song-1"), guitarrero::SongEdits());
    mixer.applyStemMix();

    CHECK (mixer.clickMix().mute);
    CHECK (session.clickLevel() == 0.0f);

    mixer.setClickMix ({ 0.8f, false });
    CHECK (session.clickLevel() == 0.8f);
    mixer.setBackingFader (0.5f);
    CHECK_NEAR (session.clickLevel(), 0.4, 1e-6);
    mixer.setBackingHeard (false);
    CHECK (session.clickLevel() == 0.0f);
    mixer.setBackingHeard (true);

    doc.restore (doc.edits().history.undo (doc.state()));
    mixer.applyStemMix();
    CHECK (mixer.clickMix().mute);
    CHECK (session.clickLevel() == 0.0f);
}

TEST_CASE ("SongDocument: edits are steps to undo, a smooth move one step, and the take goes in and out with the song")
{
    TempFolder temp;
    addSong (temp.folder, "song-1", "Song 1", 32.0, false);
    Library library (temp.folder);
    library.scan();
    guitarrero::Session session;
    SongDocument doc (library, session);
    int edited = 0;
    doc.onEdited = [&edited] { ++edited; };

    CHECK (! doc.hasSong());
    guitarrero::SongEdits edits;
    edits.data.slots = { { "a", 1.0f } };
    edits.take = std::make_shared<guitarrero::AudioClip>();
    const auto take = edits.take;
    doc.open (*library.findSong ("song-1"), std::move (edits));
    CHECK (doc.hasSong());
    CHECK (session.take() == take);
    CHECK (doc.edits().take == nullptr);

    doc.edit ([] (guitarrero::SongUserData& data) { data.programChange = 3; });
    CHECK (edited == 1);
    CHECK (doc.edits().dataDirty);
    doc.tweak ("fader 0", [] (guitarrero::SongUserData& data) { data.slots[0].fader = 0.5f; });
    doc.tweak ("fader 0", [] (guitarrero::SongUserData& data) { data.slots[0].fader = 0.25f; });
    CHECK (edited == 1);
    {
        const SongDocument::Step step (doc);
        doc.edit ([] (guitarrero::SongUserData& data) { data.programChange = 4; });
        doc.edit ([] (guitarrero::SongUserData& data) { data.programChange = 5; });
    }

    // Three steps: the program change, the fader's move, and the two edits made as one.
    auto& history = doc.edits().history;
    doc.restore (history.undo (doc.state()));
    CHECK (doc.data().programChange == 3);
    CHECK (doc.data().slots[0].fader == 0.25f);
    doc.restore (history.undo (doc.state()));
    CHECK (doc.data().slots[0].fader == 1.0f);
    doc.restore (history.undo (doc.state()));
    CHECK (doc.data().programChange == 0);
    CHECK (! history.canUndo());

    // Closed, the song's edits take its take with them.
    const auto closed = doc.close();
    CHECK (closed.take == take);
    CHECK (closed.history.canRedo());
    CHECK (! doc.edits().history.canRedo());
}

TEST_CASE ("SongStore: edits are kept while another song plays, written in turn, and read back after their writes")
{
    TempFolder temp;
    addSong (temp.folder, "song-1", "Song 1", 32.0, false);
    Library library (temp.folder);
    library.scan();
    library.installPresets();
    SongStore store (library, nullptr);
    const auto* song = library.findSong ("song-1");
    REQUIRE (song != nullptr);

    // Never set up, a song starts with the usual tones.
    auto edits = store.open (song);
    CHECK (! edits.data.slots.empty());
    CHECK (edits.data.slots.size() == store.freePlayData().slots.size());
    CHECK (! edits.takeAvailable);

    // Left with nothing to keep, nothing is kept.
    store.park ("song-1", edits);
    CHECK (store.parkedData ("song-1") == nullptr);

    edits.data.slots[0].fader = 0.5f;
    edits.dataDirty = true;
    store.park ("song-1", edits);
    REQUIRE (store.parkedData ("song-1") != nullptr);
    CHECK (store.anyParkedUnsaved());
    auto kept = store.unpark ("song-1");
    REQUIRE (kept.has_value());
    CHECK (kept->data.slots[0].fader == 0.5f);
    CHECK (store.parkedData ("song-1") == nullptr);

    // The take is written on the store's thread, and a load asked for after it reads it back.
    auto take = std::make_shared<guitarrero::AudioClip>();
    take->sampleRate = 48000.0;
    take->pcmFloat.assign (48000, 0.25f);
    kept->take = take;
    kept->takeDirty = true;
    store.write ("song-1", *kept);
    CHECK (! kept->dirty());
    CHECK (library.loadUserData ("song-1").slots[0].fader == 0.5f);

    bool done = false;
    SongStore::Loaded loaded;
    store.load (*song, { false, true, {} }, [&] (SongStore::Loaded l) { loaded = std::move (l); done = true; });
    REQUIRE (pumpUntil ([&] { return done; }));
    REQUIRE (loaded.take != nullptr);
    CHECK (store.open (song).takeAvailable);
}

// --- Play screen header ---------------------------------------------------------------

namespace
{
    // Every control the header shows, within it and apart from every other.
    void checkFitsApart (const ui::HeaderLayout& layout, juce::Rectangle<int> area, int cornerWidth)
    {
        // The save and mute buttons' corner is clear on the first row; any line below is the header's to the edge.
        const auto room = area.withHeight (layout.height);
        const auto corner = area.withHeight (52).removeFromRight (cornerWidth);
        std::vector<juce::Rectangle<int>> shown;
        for (auto r : { layout.previous, layout.next, layout.zoomOut, layout.zoomIn, layout.section, layout.range,
                        layout.copy, layout.curves, layout.sectionName, layout.mode })
            if (! r.isEmpty())
                shown.push_back (r);
        for (size_t i = 0; i < shown.size(); ++i)
        {
            CHECK (room.contains (shown[i]));
            CHECK (! corner.intersects (shown[i]));
            for (size_t j = i + 1; j < shown.size(); ++j)
                CHECK (! shown[i].intersects (shown[j]));
        }
        CHECK (layout.title.getWidth() > 0);
    }
}

TEST_CASE ("Header: on a phone, previous and next and the modes go down with the title and none is left out")
{
    // An iPhone on its side, beside the sidebar.
    const juce::Rectangle<int> area (0, 0, 720, 400);
    ui::HeaderNeeds needs;
    needs.cornerWidth = 170;
    needs.section = true;

    const auto idle = ui::layoutHeader (area, needs);
    CHECK (! idle.previous.isEmpty());
    CHECK (! idle.next.isEmpty());
    CHECK (! idle.zoomIn.isEmpty());
    CHECK (idle.previous.getY() >= 52);              // on the title's line
    CHECK (idle.mode.getY() >= 52);
    CHECK (idle.title.getY() >= 52);
    CHECK (idle.range.getY() < 52);
    checkFitsApart (idle, area, needs.cornerWidth);

    needs.rangeTools = true;
    needs.sectionNameWidth = 90;
    const auto picked = ui::layoutHeader (area, needs);
    CHECK (! picked.previous.isEmpty());
    CHECK (! picked.copy.isEmpty());
    CHECK (! picked.curves.isEmpty());
    CHECK (! picked.section.isEmpty());
    CHECK (picked.height == idle.height);            // the pads stay put
    checkFitsApart (picked, area, needs.cornerWidth);

    needs.drawing = true;
    const auto drawing = ui::layoutHeader (area, needs);
    CHECK (drawing.zoomIn.isEmpty());
    CHECK (! drawing.previous.isEmpty());
    checkFitsApart (drawing, area, needs.cornerWidth);
}

TEST_CASE ("Header: wide, it is one row, and a little narrower the title takes a line of its own")
{
    ui::HeaderNeeds needs;
    needs.cornerWidth = 170;

    const juce::Rectangle<int> wide (0, 0, 1400, 800);
    const auto one = ui::layoutHeader (wide, needs);
    CHECK (one.height == 52);
    CHECK (one.title.getY() == 0);
    CHECK (! one.previous.isEmpty());
    checkFitsApart (one, wide, needs.cornerWidth);

    const juce::Rectangle<int> narrower (0, 0, 1000, 800);
    const auto two = ui::layoutHeader (narrower, needs);
    CHECK (two.height > 52);
    CHECK (two.previous.getY() < 52);                 // the controls keep the first row
    CHECK (two.mode.getY() < 52);
    CHECK (two.title.getY() >= 52);
    checkFitsApart (two, narrower, needs.cornerWidth);

    needs.rangeTools = true;
    checkFitsApart (ui::layoutHeader (narrower, needs), narrower, needs.cornerWidth);
}

// --- Pad presses ----------------------------------------------------------------------

TEST_CASE ("Pad press: a finger dragged without holding scrolls, and sets no level")
{
    ui::PadPress press;
    using Outcome = ui::PadPress::Outcome;
    press.begin (1000, true);
    CHECK (! press.drag (0.0f, 5.0f));
    CHECK (! press.drag (0.0f, 40.0f));
    CHECK (! press.tick (1000 + ui::PadPress::holdMilliseconds));     // too late: it is scrolling
    CHECK (! press.drag (0.0f, 120.0f));
    CHECK (press.end() == Outcome::none);
}

TEST_CASE ("Pad press: a finger held still arms the pad, and past the dead zone sets the level without a jump")
{
    ui::PadPress press;
    using Outcome = ui::PadPress::Outcome;
    press.begin (1000, true);
    CHECK (! press.drag (2.0f, 3.0f));                                 // a wobble
    CHECK (! press.tick (1000 + ui::PadPress::holdMilliseconds - 1));
    CHECK (press.tick (1000 + ui::PadPress::holdMilliseconds));
    CHECK (press.isArmed());
    CHECK (! press.tick (5000));                                       // armed once

    CHECK (! press.drag (0.0f, -ui::PadPress::deadZone));
    CHECK (! press.drag (30.0f, -20.0f));                              // more across than up
    CHECK (press.drag (0.0f, -ui::PadPress::deadZone - 10.0f));
    CHECK_NEAR (press.levelTravel(), -10.0f, 1.0e-4f);
    CHECK (press.end() == Outcome::level);
}

TEST_CASE ("Pad press: held and let go without a drag shows the takes; let go before the hold it is a tap")
{
    ui::PadPress press;
    using Outcome = ui::PadPress::Outcome;
    press.begin (0, true);
    press.tick (ui::PadPress::holdMilliseconds);
    press.drag (0.0f, 6.0f);
    CHECK (press.end() == Outcome::takes);

    press.begin (0, true);
    press.tick (100);
    CHECK (press.end() == Outcome::tap);
}

TEST_CASE ("Pad press: a mouse dragged up or down sets the level at once; sideways it does nothing")
{
    ui::PadPress press;
    using Outcome = ui::PadPress::Outcome;
    press.begin (0, false);
    CHECK (press.drag (0.0f, 20.0f));
    CHECK_NEAR (press.levelTravel(), 20.0f, 1.0e-4f);
    CHECK (press.end() == Outcome::level);

    press.begin (0, false);
    CHECK (! press.drag (30.0f, 4.0f));
    CHECK (press.end() == Outcome::none);
}
