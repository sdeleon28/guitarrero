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
SyncResult runSync (SyncStorage& here, SyncStorage& host, SyncBase& base, const SyncProgress& progress = {});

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
