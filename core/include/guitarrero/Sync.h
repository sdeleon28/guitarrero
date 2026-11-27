#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace guitarrero
{

// Two-way sync of a library between two devices. See docs/library-format.md.
//
// Everything here is independent of files and sockets: a library is reached
// through SyncStorage, which the app implements for a folder on disk, and a
// remote device is reached through an HTTP transport the app provides.

/// One file of a library as listed for sync.
struct SyncFile
{
    std::string path;              // relative, forward slashes: "songs/x/song.json"
    std::uint64_t size = 0;
    std::int64_t modified = 0;     // milliseconds since the Unix epoch
    std::string hash;              // 16 hex digits, see hashOf()
};

struct SyncIndex
{
    std::string device;            // a name for the device, shown to the user
    std::string library;           // where the library lives on that device, to recognise one's own folder
    std::vector<SyncFile> files;

    const SyncFile* find (const std::string& path) const noexcept;
};

bool parseSyncIndex (const std::string& json, SyncIndex& index, std::string* errorMessage = nullptr);
std::string toJson (const SyncIndex& index);

/// What both devices held after the last successful sync: path to hash.
using SyncBase = std::map<std::string, std::string>;

bool parseSyncBase (const std::string& json, SyncBase& base);
std::string toJson (const SyncBase& base);

/// FNV-1a 64-bit hash, fed in pieces. Used to tell whether a file changed, not for security.
class ContentHash
{
public:
    void add (const void* data, std::size_t size) noexcept;
    std::string hex() const;

private:
    std::uint64_t state = 0xcbf29ce484222325ull;
};

std::string hashOf (std::string_view data);

/// Whether a path may be synced: inside songs/, setlists/, tones/ or boards/, with no
/// empty, hidden or parent components and no backslashes.
bool isSyncPath (std::string_view path) noexcept;

enum class SyncAction { upload, download, deleteHere, deleteOnHost };

struct SyncStep
{
    SyncAction action = SyncAction::download;
    std::string path;
    bool conflict = false;   // both sides had changed it; the copy that loses is kept aside
};

struct SyncPlan
{
    std::vector<SyncStep> steps;
    SyncBase settled;        // files already identical on both sides
};

/// Compares this device, the host and what they shared after the last sync,
/// and works out what has to move. Small files come before large ones so that
/// song structure arrives before audio.
SyncPlan reconcile (const SyncIndex& here, const SyncIndex& host, const SyncBase& base);

/// How a device's first sync with a server starts when both already hold
/// libraries that differ: put the two together, make the server a copy of this
/// device, or make this device a copy of the server.
enum class SyncStart { merge, sendThisLibrary, takeServers };

/// How two libraries differ, file by file.
struct SyncDifference
{
    int onlyHere = 0, onlyOnHost = 0, different = 0;

    bool same() const noexcept { return onlyHere + onlyOnHost + different == 0; }
};

SyncDifference compareLibraries (const SyncIndex& here, const SyncIndex& host);

/// The plan for a first sync that starts as chosen. With sendThisLibrary the host
/// ends up holding exactly this library: what only it has is deleted there and
/// what differs is sent. takeServers is the other way round. A file replaced
/// either way counts as a conflict, so the copy it replaces is kept aside.
/// merge is reconcile with no history.
SyncPlan reconcileFirst (const SyncIndex& here, const SyncIndex& host, SyncStart start);

/// A library as sync sees it.
class SyncStorage
{
public:
    virtual ~SyncStorage() = default;

    /// Lists every syncable file. Returns false when the library cannot be reached.
    virtual bool index (SyncIndex& out) = 0;
    virtual bool read (const std::string& path, std::string& data, std::int64_t& modified) = 0;
    virtual bool write (const std::string& path, const std::string& data, std::int64_t modified) = 0;
    virtual bool remove (const std::string& path) = 0;

    /// Keeps a copy that lost a conflict out of harm's way. Optional.
    virtual void keepConflict (const std::string& /*path*/, const std::string& /*data*/) {}
};

struct SyncResult
{
    bool reachedHost = false;
    int uploaded = 0, downloaded = 0, deletedHere = 0, deletedOnHost = 0, conflicts = 0, failed = 0;
    std::string hostName;
    std::vector<std::string> errors;

    bool succeeded() const noexcept { return reachedHost && failed == 0; }
    int changes() const noexcept { return uploaded + downloaded + deletedHere + deletedOnHost; }
};

/// Called before each step with its position (from 0) and the total.
/// Return false to stop the sync; what was done so far is kept.
using SyncProgress = std::function<bool (const SyncStep& step, int index, int total)>;

/// Syncs this device's library with a host's. base is the state remembered
/// from the last sync with that host and is brought up to date step by step,
/// so an interrupted sync simply carries on next time.
///
/// start is for a first sync with a host (see reconcileFirst); later syncs leave it as merge.
SyncResult runSync (SyncStorage& here, SyncStorage& host, SyncBase& base, const SyncProgress& progress = {},
                    SyncStart start = SyncStart::merge);

// --- HTTP ----------------------------------------------------------------------

struct HttpRequest
{
    std::string method, path;                        // path is decoded and has no leading slash
    std::map<std::string, std::string> headers;      // names in lower case
    std::string body;
};

struct HttpResponse
{
    int status = 200;
    std::map<std::string, std::string> headers;      // names in lower case
    std::string body;
};

/// Reads the request line and headers from the start of data. Returns the
/// number of bytes they take, 0 when more data is needed, -1 when malformed.
int parseHttpRequestHead (std::string_view data, HttpRequest& request);
int parseHttpResponseHead (std::string_view data, HttpResponse& response);

/// The Content-Length of a message, or 0 when it has none.
std::size_t contentLength (const std::map<std::string, std::string>& headers) noexcept;

/// The bytes to put on the wire, with Content-Length and Connection: close set.
std::string toWire (const HttpRequest& request, const std::string& host);
std::string toWire (const HttpResponse& response);

/// The target of a request, as on its request line: "/" and the path, percent-encoded.
std::string requestTarget (const HttpRequest& request);

/// Where a host is, as typed in the settings: "studio.local", "192.168.1.20:7355",
/// or, for a server on the internet, "https://203.0.113.7" or "https://host:8443".
struct SyncAddress
{
    bool secure = false;     // https: through the system's HTTP stack, which checks the certificate
    std::string host;        // without brackets for IPv6
    int port = 0;

    /// "https://host:port", with brackets for an IPv6 host.
    std::string url() const;
};

/// Reads a typed address. Without a scheme, or with http://, it is plain HTTP
/// on defaultPort unless one is given; https:// is on 443 unless one is given.
/// A path after the host is ignored. Returns false when there is no host or the
/// port is not a number from 1 to 65535.
bool parseSyncAddress (std::string_view text, int defaultPort, SyncAddress& address);

/// Whether a code is the home network's six-digit pairing code rather than an
/// access key, which the app sends only over https.
bool isPairingCode (std::string_view code) noexcept;

/// Answers one sync request against a library. pairingKey must match the
/// request's X-Guitarrero-Key header.
HttpResponse handleSyncRequest (const HttpRequest& request, SyncStorage& library, const std::string& pairingKey);

/// Sends a request to the host and fills in its response. Returns false when the host could not be reached.
using HttpTransport = std::function<bool (const HttpRequest& request, HttpResponse& response)>;

/// A host's library, reached over HTTP.
class RemoteLibrary : public SyncStorage
{
public:
    RemoteLibrary (HttpTransport transportToUse, std::string pairingKey);

    bool index (SyncIndex& out) override;
    bool read (const std::string& path, std::string& data, std::int64_t& modified) override;
    bool write (const std::string& path, const std::string& data, std::int64_t modified) override;
    bool remove (const std::string& path) override;

    /// The status of the last response, or 0 when the host could not be reached.
    /// 401 means the pairing code is wrong.
    int lastStatus() const noexcept { return status; }

private:
    bool send (HttpRequest& request, HttpResponse& response);

    HttpTransport transport;
    std::string key;
    int status = 0;
    std::map<std::string, std::int64_t> modifiedTimes;   // from the last index, for read()
};

} // namespace guitarrero
