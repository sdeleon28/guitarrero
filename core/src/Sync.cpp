#include "guitarrero/Sync.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "JsonUtil.h"

namespace guitarrero
{

using jsonutil::Json;

// --- Index and base ---------------------------------------------------------------

const SyncFile* SyncIndex::find (const std::string& path) const noexcept
{
    for (const auto& file : files)
        if (file.path == path)
            return &file;
    return nullptr;
}

bool parseSyncIndex (const std::string& text, SyncIndex& index, std::string* errorMessage)
{
    Json doc;
    if (! jsonutil::parseObject (text, doc, errorMessage))
        return false;

    SyncIndex parsed;
    parsed.device = jsonutil::stringOr (doc, "device");
    parsed.library = jsonutil::stringOr (doc, "library");

    if (const auto files = doc.find ("files"); files != doc.end() && files->is_array())
    {
        for (const auto& item : *files)
        {
            if (! item.is_object())
                continue;
            SyncFile file;
            file.path = jsonutil::stringOr (item, "path");
            file.hash = jsonutil::stringOr (item, "hash");
            file.size = (std::uint64_t) std::max (0.0, jsonutil::numberOr (item, "size", 0.0));
            file.modified = (std::int64_t) jsonutil::numberOr (item, "modified", 0.0);

            // Never trust a path from the network.
            if (isSyncPath (file.path) && ! file.hash.empty())
                parsed.files.push_back (std::move (file));
        }
    }

    index = std::move (parsed);
    return true;
}

std::string toJson (const SyncIndex& index)
{
    Json doc = Json::object();
    doc["format"] = 1;
    doc["device"] = index.device;
    if (! index.library.empty())
        doc["library"] = index.library;

    Json files = Json::array();
    for (const auto& file : index.files)
        files.push_back ({ { "path", file.path }, { "size", file.size }, { "modified", file.modified }, { "hash", file.hash } });
    doc["files"] = std::move (files);
    return jsonutil::write (doc);
}

bool parseSyncBase (const std::string& text, SyncBase& base)
{
    Json doc;
    if (! jsonutil::parseObject (text, doc, nullptr))
        return false;

    SyncBase parsed;
    if (const auto files = doc.find ("files"); files != doc.end() && files->is_object())
        for (const auto& [path, hash] : files->items())
            if (hash.is_string() && isSyncPath (path))
                parsed[path] = hash.get<std::string>();

    base = std::move (parsed);
    return true;
}

std::string toJson (const SyncBase& base)
{
    Json doc = Json::object();
    doc["format"] = 1;
    Json files = Json::object();
    for (const auto& [path, hash] : base)
        files[path] = hash;
    doc["files"] = std::move (files);
    return jsonutil::write (doc);
}

// --- Hash and paths -----------------------------------------------------------------

void ContentHash::add (const void* data, std::size_t size) noexcept
{
    const auto* bytes = static_cast<const unsigned char*> (data);
    std::uint64_t h = state;
    for (std::size_t i = 0; i < size; ++i)
    {
        h ^= bytes[i];
        h *= 0x100000001b3ull;
    }
    state = h;
}

std::string ContentHash::hex() const
{
    char buffer[17];
    std::snprintf (buffer, sizeof (buffer), "%016llx", (unsigned long long) state);
    return buffer;
}

std::string hashOf (std::string_view data)
{
    ContentHash hash;
    hash.add (data.data(), data.size());
    return hash.hex();
}

bool isSyncPath (std::string_view path) noexcept
{
    const bool inLibrary = path.starts_with ("songs/") || path.starts_with ("setlists/") || path.starts_with ("tones/")
                           || path.starts_with ("boards/");
    if (! inLibrary || path.size() > 512 || path.back() == '/')
        return false;

    std::size_t start = 0;
    while (start <= path.size())
    {
        const std::size_t end = std::min (path.find ('/', start), path.size());
        const std::string_view part = path.substr (start, end - start);
        if (part.empty() || part.front() == '.')
            return false;
        for (const char c : part)
            if (c == '\\' || c == ':' || (unsigned char) c < 0x20)
                return false;
        start = end + 1;
    }
    return true;
}

// --- Reconcile -----------------------------------------------------------------------

SyncPlan reconcile (const SyncIndex& here, const SyncIndex& host, const SyncBase& base)
{
    std::map<std::string, const SyncFile*> hereFiles, hostFiles;
    std::set<std::string> paths;
    for (const auto& file : here.files) { hereFiles[file.path] = &file; paths.insert (file.path); }
    for (const auto& file : host.files) { hostFiles[file.path] = &file; paths.insert (file.path); }
    for (const auto& entry : base)
        paths.insert (entry.first);

    SyncPlan plan;
    std::map<std::string, std::uint64_t> sizes;

    for (const auto& path : paths)
    {
        const auto hereIt = hereFiles.find (path);
        const auto hostIt = hostFiles.find (path);
        const auto baseIt = base.find (path);
        const SyncFile* mine = hereIt != hereFiles.end() ? hereIt->second : nullptr;
        const SyncFile* theirs = hostIt != hostFiles.end() ? hostIt->second : nullptr;
        const std::string* shared = baseIt != base.end() ? &baseIt->second : nullptr;

        const auto add = [&] (SyncAction action, bool conflict = false)
        {
            plan.steps.push_back ({ action, path, conflict });
            sizes[path] = action == SyncAction::upload && mine != nullptr ? mine->size
                          : action == SyncAction::download && theirs != nullptr ? theirs->size : 0;
        };

        if (mine != nullptr && theirs != nullptr)
        {
            if (mine->hash == theirs->hash)
            {
                plan.settled[path] = mine->hash;
                continue;
            }

            const bool changedHere = shared == nullptr || *shared != mine->hash;
            const bool changedOnHost = shared == nullptr || *shared != theirs->hash;

            if (changedHere && ! changedOnHost)
                add (SyncAction::upload);
            else if (! changedHere && changedOnHost)
                add (SyncAction::download);
            else
                // Both changed: the more recent edit wins, the host on a tie.
                add (mine->modified > theirs->modified ? SyncAction::upload : SyncAction::download, true);
        }
        else if (mine != nullptr)
        {
            // Not on the host. It is either new here, or the host deleted it.
            if (shared != nullptr && *shared == mine->hash)
                add (SyncAction::deleteHere);
            else
                add (SyncAction::upload);    // new, or edited here since: an edit outlives a delete
        }
        else if (theirs != nullptr)
        {
            if (shared != nullptr && *shared == theirs->hash)
                add (SyncAction::deleteOnHost);
            else
                add (SyncAction::download);
        }
        // Gone from both sides: nothing to do, and it drops out of the base.
    }

    // Deletions first, then transfers from small to large.
    std::stable_sort (plan.steps.begin(), plan.steps.end(), [&sizes] (const SyncStep& a, const SyncStep& b)
    {
        const bool aDeletes = a.action == SyncAction::deleteHere || a.action == SyncAction::deleteOnHost;
        const bool bDeletes = b.action == SyncAction::deleteHere || b.action == SyncAction::deleteOnHost;
        if (aDeletes != bDeletes)
            return aDeletes;
        return sizes[a.path] < sizes[b.path];
    });

    return plan;
}

SyncDifference compareLibraries (const SyncIndex& here, const SyncIndex& host)
{
    SyncDifference difference;
    for (const auto& file : here.files)
    {
        if (const auto* theirs = host.find (file.path); theirs == nullptr)
            ++difference.onlyHere;
        else if (theirs->hash != file.hash)
            ++difference.different;
    }
    for (const auto& file : host.files)
        if (here.find (file.path) == nullptr)
            ++difference.onlyOnHost;
    return difference;
}

SyncPlan reconcileFirst (const SyncIndex& here, const SyncIndex& host, SyncStart start)
{
    if (start == SyncStart::merge)
        return reconcile (here, host, {});

    // Pretend the side that is to be replaced has not changed since a last sync
    // that left it as it is: then everything about the other side is an edit to
    // be copied over, deletions included, and nothing on it is a conflict.
    const SyncIndex& kept = start == SyncStart::sendThisLibrary ? host : here;
    SyncBase base;
    for (const auto& file : kept.files)
        base[file.path] = file.hash;

    SyncPlan plan = reconcile (here, host, base);
    for (auto& step : plan.steps)
        if (step.action == SyncAction::upload || step.action == SyncAction::download)
            step.conflict = here.find (step.path) != nullptr && host.find (step.path) != nullptr;
    return plan;
}

SyncResult runSync (SyncStorage& here, SyncStorage& host, SyncBase& base, const SyncProgress& progress, SyncStart start)
{
    SyncResult result;
    SyncIndex hostIndex, hereIndex;

    if (! host.index (hostIndex))
    {
        result.errors.push_back ("The host could not be reached.");
        return result;
    }
    result.reachedHost = true;
    result.hostName = hostIndex.device;

    if (! here.index (hereIndex))
    {
        result.failed = 1;
        result.errors.push_back ("This device's library could not be read.");
        return result;
    }

    const SyncPlan plan = start == SyncStart::merge ? reconcile (hereIndex, hostIndex, base)
                                                    : reconcileFirst (hereIndex, hostIndex, start);

    // Start from what is already known to match, keeping the old record of
    // anything still to be done so that a failed step is retried next time.
    SyncBase updated = plan.settled;
    for (const auto& step : plan.steps)
        if (const auto it = base.find (step.path); it != base.end())
            updated[step.path] = it->second;
    base = updated;

    const int total = (int) plan.steps.size();
    for (int i = 0; i < total; ++i)
    {
        const SyncStep& step = plan.steps[(size_t) i];
        if (progress && ! progress (step, i, total))
        {
            result.errors.push_back ("Sync was stopped before it finished.");
            ++result.failed;
            break;
        }

        const auto fail = [&] (const char* what)
        {
            ++result.failed;
            result.errors.push_back (std::string (what) + " " + step.path);
        };

        std::string data, losing;
        std::int64_t modified = 0, losingModified = 0;

        switch (step.action)
        {
            case SyncAction::upload:
                if (! here.read (step.path, data, modified))        { fail ("Could not read"); break; }
                if (step.conflict && host.read (step.path, losing, losingModified))
                    here.keepConflict (step.path, losing);
                if (! host.write (step.path, data, modified))       { fail ("Could not upload"); break; }
                base[step.path] = hashOf (data);
                ++result.uploaded;
                break;

            case SyncAction::download:
                if (! host.read (step.path, data, modified))        { fail ("Could not download"); break; }
                if (step.conflict && here.read (step.path, losing, losingModified))
                    here.keepConflict (step.path, losing);
                if (! here.write (step.path, data, modified))       { fail ("Could not save"); break; }
                base[step.path] = hashOf (data);
                ++result.downloaded;
                break;

            case SyncAction::deleteHere:
                if (! here.remove (step.path))                      { fail ("Could not delete"); break; }
                base.erase (step.path);
                ++result.deletedHere;
                break;

            case SyncAction::deleteOnHost:
                if (! host.remove (step.path))                      { fail ("Could not delete on the host"); break; }
                base.erase (step.path);
                ++result.deletedOnHost;
                break;
        }

        if (step.conflict)
            ++result.conflicts;
    }

    return result;
}

// --- HTTP ---------------------------------------------------------------------------

namespace
{
    std::string lowerCase (std::string_view text)
    {
        std::string out (text);
        for (auto& c : out)
            if (c >= 'A' && c <= 'Z')
                c = (char) (c - 'A' + 'a');
        return out;
    }

    std::string_view trimmed (std::string_view text)
    {
        while (! text.empty() && (text.front() == ' ' || text.front() == '\t'))
            text.remove_prefix (1);
        while (! text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r'))
            text.remove_suffix (1);
        return text;
    }

    int hexDigit (char c) noexcept
    {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    std::string percentDecode (std::string_view text)
    {
        std::string out;
        for (std::size_t i = 0; i < text.size(); ++i)
        {
            if (text[i] == '%' && i + 2 < text.size() && hexDigit (text[i + 1]) >= 0 && hexDigit (text[i + 2]) >= 0)
            {
                out += (char) (hexDigit (text[i + 1]) * 16 + hexDigit (text[i + 2]));
                i += 2;
            }
            else
            {
                out += text[i];
            }
        }
        return out;
    }

    std::string percentEncode (std::string_view path)
    {
        static const char* const digits = "0123456789ABCDEF";
        std::string out;
        for (const char c : path)
        {
            const auto u = (unsigned char) c;
            const bool plain = (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9')
                               || u == '-' || u == '_' || u == '.' || u == '~' || u == '/';
            if (plain)
                out += c;
            else
            {
                out += '%';
                out += digits[u >> 4];
                out += digits[u & 15];
            }
        }
        return out;
    }

    /// Splits off the head (up to the blank line) and parses its header lines.
    /// Returns the head's size, 0 when incomplete, -1 when malformed.
    int parseHead (std::string_view data, std::string_view& firstLine, std::map<std::string, std::string>& headers)
    {
        constexpr std::size_t largestHead = 16 * 1024;
        const std::size_t end = data.find ("\r\n\r\n");
        if (end == std::string_view::npos)
            return data.size() > largestHead ? -1 : 0;
        if (end > largestHead)
            return -1;

        const std::string_view head = data.substr (0, end);
        const std::size_t firstEnd = head.find ("\r\n");
        firstLine = head.substr (0, firstEnd);

        headers.clear();
        std::size_t pos = firstEnd == std::string_view::npos ? head.size() : firstEnd + 2;
        while (pos < head.size())
        {
            const std::size_t lineEnd = std::min (head.find ("\r\n", pos), head.size());
            const std::string_view line = head.substr (pos, lineEnd - pos);
            const std::size_t colon = line.find (':');
            if (colon == std::string_view::npos || colon == 0)
                return -1;
            headers[lowerCase (trimmed (line.substr (0, colon)))] = std::string (trimmed (line.substr (colon + 1)));
            pos = lineEnd + 2;
        }
        return (int) (end + 4);
    }

    const char* reasonFor (int status) noexcept
    {
        switch (status)
        {
            case 200: return "OK";
            case 204: return "No Content";
            case 400: return "Bad Request";
            case 401: return "Unauthorized";
            case 404: return "Not Found";
            case 405: return "Method Not Allowed";
            case 500: return "Internal Server Error";
            default:  return "Status";
        }
    }

    HttpResponse plainResponse (int status, const std::string& text = {})
    {
        HttpResponse response;
        response.status = status;
        if (! text.empty())
        {
            response.headers["content-type"] = "text/plain; charset=utf-8";
            response.body = text;
        }
        return response;
    }
}

int parseHttpRequestHead (std::string_view data, HttpRequest& request)
{
    std::string_view line;
    std::map<std::string, std::string> headers;
    const int size = parseHead (data, line, headers);
    if (size <= 0)
        return size;

    // METHOD SP target SP HTTP/1.x
    const std::size_t firstSpace = line.find (' ');
    const std::size_t lastSpace = line.rfind (' ');
    if (firstSpace == std::string_view::npos || lastSpace == firstSpace || ! line.substr (lastSpace + 1).starts_with ("HTTP/"))
        return -1;

    std::string_view target = line.substr (firstSpace + 1, lastSpace - firstSpace - 1);
    if (target.empty() || target.front() != '/')
        return -1;
    target.remove_prefix (1);
    if (const std::size_t query = target.find ('?'); query != std::string_view::npos)
        target = target.substr (0, query);

    request.method = std::string (line.substr (0, firstSpace));
    request.path = percentDecode (target);
    request.headers = std::move (headers);
    request.body.clear();
    return size;
}

int parseHttpResponseHead (std::string_view data, HttpResponse& response)
{
    std::string_view line;
    std::map<std::string, std::string> headers;
    const int size = parseHead (data, line, headers);
    if (size <= 0)
        return size;

    // HTTP/1.x SP status SP reason
    if (! line.starts_with ("HTTP/"))
        return -1;
    const std::size_t space = line.find (' ');
    if (space == std::string_view::npos || space + 4 > line.size())
        return -1;
    const std::string code (line.substr (space + 1, 3));
    const int status = std::atoi (code.c_str());
    if (status < 100 || status > 599)
        return -1;

    response.status = status;
    response.headers = std::move (headers);
    response.body.clear();
    return size;
}

std::size_t contentLength (const std::map<std::string, std::string>& headers) noexcept
{
    const auto it = headers.find ("content-length");
    if (it == headers.end())
        return 0;
    char* end = nullptr;
    const unsigned long long value = std::strtoull (it->second.c_str(), &end, 10);
    return end != it->second.c_str() ? (std::size_t) value : 0;
}

std::string toWire (const HttpRequest& request, const std::string& host)
{
    std::string out = request.method + " /" + percentEncode (request.path) + " HTTP/1.1\r\n";
    out += "Host: " + host + "\r\n";
    for (const auto& [name, value] : request.headers)
        if (name != "host" && name != "content-length" && name != "connection")
            out += name + ": " + value + "\r\n";
    out += "Content-Length: " + std::to_string (request.body.size()) + "\r\n";
    out += "Connection: close\r\n\r\n";
    out += request.body;
    return out;
}

std::string requestTarget (const HttpRequest& request)
{
    return "/" + percentEncode (request.path);
}

std::string SyncAddress::url() const
{
    const bool ipv6 = host.find (':') != std::string::npos;
    return std::string (secure ? "https://" : "http://") + (ipv6 ? "[" + host + "]" : host) + ":" + std::to_string (port);
}

bool parseSyncAddress (std::string_view text, int defaultPort, SyncAddress& address)
{
    text = trimmed (text);
    SyncAddress parsed;

    const auto startsWith = [&text] (std::string_view scheme)
    {
        return text.size() >= scheme.size() && lowerCase (text.substr (0, scheme.size())) == scheme;
    };
    if (startsWith ("https://"))
    {
        parsed.secure = true;
        text.remove_prefix (8);
    }
    else if (startsWith ("http://"))
    {
        text.remove_prefix (7);
    }
    text = text.substr (0, std::min (text.find ('/'), text.size()));

    std::string_view portText;
    if (! text.empty() && text.front() == '[')
    {
        const std::size_t close = text.find (']');
        if (close == std::string_view::npos)
            return false;
        parsed.host = std::string (text.substr (1, close - 1));
        const std::string_view rest = text.substr (close + 1);
        if (! rest.empty())
        {
            if (rest.front() != ':')
                return false;
            portText = rest.substr (1);
        }
    }
    else if (const std::size_t colon = text.find (':'); colon != std::string_view::npos)
    {
        if (text.find (':', colon + 1) != std::string_view::npos)
            return false;     // an IPv6 address must be in brackets
        parsed.host = std::string (text.substr (0, colon));
        portText = text.substr (colon + 1);
    }
    else
    {
        parsed.host = std::string (text);
    }

    if (parsed.host.empty())
        return false;

    parsed.port = parsed.secure ? 443 : defaultPort;
    if (! portText.empty())
    {
        if (portText.size() > 5 || ! std::all_of (portText.begin(), portText.end(), [] (char c) { return c >= '0' && c <= '9'; }))
            return false;
        parsed.port = std::atoi (std::string (portText).c_str());
        if (parsed.port < 1 || parsed.port > 65535)
            return false;
    }

    address = std::move (parsed);
    return true;
}

bool isPairingCode (std::string_view code) noexcept
{
    code = trimmed (code);
    return code.size() == 6 && std::all_of (code.begin(), code.end(), [] (char c) { return c >= '0' && c <= '9'; });
}

std::string toWire (const HttpResponse& response)
{
    std::string out = "HTTP/1.1 " + std::to_string (response.status) + " " + reasonFor (response.status) + "\r\n";
    for (const auto& [name, value] : response.headers)
        if (name != "content-length" && name != "connection")
            out += name + ": " + value + "\r\n";
    out += "Content-Length: " + std::to_string (response.body.size()) + "\r\n";
    out += "Connection: close\r\n\r\n";
    out += response.body;
    return out;
}

HttpResponse handleSyncRequest (const HttpRequest& request, SyncStorage& library, const std::string& pairingKey)
{
    const auto key = request.headers.find ("x-guitarrero-key");
    if (pairingKey.empty() || key == request.headers.end() || key->second != pairingKey)
        return plainResponse (401, "Wrong pairing code.");

    if (request.path == "index.json")
    {
        if (request.method != "GET")
            return plainResponse (405);
        SyncIndex index;
        if (! library.index (index))
            return plainResponse (500, "The library could not be read.");
        HttpResponse response;
        response.headers["content-type"] = "application/json";
        response.body = toJson (index);
        return response;
    }

    constexpr std::string_view filesPrefix = "files/";
    if (! std::string_view (request.path).starts_with (filesPrefix))
        return plainResponse (404);

    const std::string path = request.path.substr (filesPrefix.size());
    if (! isSyncPath (path))
        return plainResponse (400, "Not a library path.");

    if (request.method == "GET")
    {
        HttpResponse response;
        std::int64_t modified = 0;
        if (! library.read (path, response.body, modified))
            return plainResponse (404);
        response.headers["content-type"] = "application/octet-stream";
        response.headers["x-guitarrero-modified"] = std::to_string (modified);
        return response;
    }

    if (request.method == "PUT")
    {
        std::int64_t modified = 0;
        if (const auto it = request.headers.find ("x-guitarrero-modified"); it != request.headers.end())
            modified = std::strtoll (it->second.c_str(), nullptr, 10);
        return plainResponse (library.write (path, request.body, modified) ? 204 : 500);
    }

    if (request.method == "DELETE")
        return plainResponse (library.remove (path) ? 204 : 404);

    return plainResponse (405);
}

// --- Remote library -----------------------------------------------------------------

RemoteLibrary::RemoteLibrary (HttpTransport transportToUse, std::string pairingKey)
    : transport (std::move (transportToUse)), key (std::move (pairingKey))
{
}

bool RemoteLibrary::send (HttpRequest& request, HttpResponse& response)
{
    request.headers["x-guitarrero-key"] = key;
    status = 0;
    if (! transport || ! transport (request, response))
        return false;
    status = response.status;
    return true;
}

bool RemoteLibrary::index (SyncIndex& out)
{
    HttpRequest request { "GET", "index.json", {}, {} };
    HttpResponse response;
    if (! send (request, response) || response.status != 200 || ! parseSyncIndex (response.body, out))
        return false;

    modifiedTimes.clear();
    for (const auto& file : out.files)
        modifiedTimes[file.path] = file.modified;
    return true;
}

bool RemoteLibrary::read (const std::string& path, std::string& data, std::int64_t& modified)
{
    HttpRequest request { "GET", "files/" + path, {}, {} };
    HttpResponse response;
    if (! send (request, response) || response.status != 200)
        return false;

    data = std::move (response.body);
    if (const auto it = response.headers.find ("x-guitarrero-modified"); it != response.headers.end())
        modified = std::strtoll (it->second.c_str(), nullptr, 10);
    else if (const auto known = modifiedTimes.find (path); known != modifiedTimes.end())
        modified = known->second;
    return true;
}

bool RemoteLibrary::write (const std::string& path, const std::string& data, std::int64_t modified)
{
    HttpRequest request { "PUT", "files/" + path, {}, data };
    request.headers["x-guitarrero-modified"] = std::to_string (modified);
    request.headers["content-type"] = "application/octet-stream";
    HttpResponse response;
    return send (request, response) && (response.status == 200 || response.status == 204);
}

bool RemoteLibrary::remove (const std::string& path)
{
    HttpRequest request { "DELETE", "files/" + path, {}, {} };
    HttpResponse response;
    return send (request, response) && (response.status == 200 || response.status == 204 || response.status == 404);
}

} // namespace guitarrero
