#include "SyncService.h"

namespace
{
    constexpr std::size_t largestBody = 512u * 1024u * 1024u;
    constexpr int ioTimeoutMs = 15000;

    /// Reads from a socket until either a whole HTTP message has arrived or the
    /// peer closes. parseHead reports the size of the head once it is complete.
    template <typename ParseHead>
    bool readMessage (juce::StreamingSocket& socket, std::string& head, std::string& body, ParseHead&& parseHead,
                      std::size_t& expectedBody, const std::function<bool()>& shouldStop)
    {
        std::string data;
        int headSize = 0;
        juce::HeapBlock<char> buffer (1 << 16);

        for (;;)
        {
            if (shouldStop && shouldStop())
                return false;

            if (headSize == 0)
            {
                headSize = parseHead (data, expectedBody);
                if (headSize < 0 || expectedBody > largestBody)
                    return false;
            }
            if (headSize > 0 && data.size() >= (std::size_t) headSize + expectedBody)
                break;

            const int ready = socket.waitUntilReady (true, ioTimeoutMs);
            if (ready <= 0)
                return false;
            const int n = socket.read (buffer, 1 << 16, false);
            if (n <= 0)
                return false;
            data.append (buffer, (std::size_t) n);
        }

        head = data.substr (0, (std::size_t) headSize);
        body = data.substr ((std::size_t) headSize, expectedBody);
        return true;
    }

    bool writeAll (juce::StreamingSocket& socket, const std::string& data)
    {
        std::size_t sent = 0;
        while (sent < data.size())
        {
            if (socket.waitUntilReady (false, ioTimeoutMs) <= 0)
                return false;
            const int n = socket.write (data.data() + sent, (int) juce::jmin<std::size_t> (data.size() - sent, 1 << 18));
            if (n <= 0)
                return false;
            sent += (std::size_t) n;
        }
        return true;
    }

    juce::String describe (const guitarrero::SyncResult& result)
    {
        if (! result.reachedHost)
            return "Could not reach the other device.";

        juce::StringArray parts;
        if (result.downloaded > 0)      parts.add (juce::String (result.downloaded) + " received");
        if (result.uploaded > 0)        parts.add (juce::String (result.uploaded) + " sent");
        if (result.deletedHere + result.deletedOnHost > 0)
            parts.add (juce::String (result.deletedHere + result.deletedOnHost) + " removed");
        if (result.conflicts > 0)       parts.add (juce::String (result.conflicts) + " edited on both (newer kept)");

        juce::String text = parts.isEmpty() ? "Already up to date" : parts.joinIntoString (", ");
        if (result.hostName.empty() == false)
            text += " with " + juce::String::fromUTF8 (result.hostName.c_str());
        if (result.failed > 0)
            text += ". " + juce::String (result.failed) + " could not be synced: "
                    + juce::String::fromUTF8 (result.errors.empty() ? "" : result.errors.front().c_str());
        return text;
    }
}

// --- the system's HTTP stack ------------------------------------------------------------

bool sendThroughSystem (const juce::String& baseUrl, const guitarrero::HttpRequest& request,
                        guitarrero::HttpResponse& response, const std::function<bool()>& shouldStop)
{
    auto url = juce::URL::createWithoutParsing (baseUrl + juce::String::fromUTF8 (guitarrero::requestTarget (request).c_str()));
    if (! request.body.empty())
        url = url.withPOSTData (juce::MemoryBlock (request.body.data(), request.body.size()));

    juce::String headers;
    for (const auto& [name, value] : request.headers)
        if (name != "host" && name != "content-length" && name != "connection")
            headers << juce::String::fromUTF8 (name.c_str()) << ": " << juce::String::fromUTF8 (value.c_str()) << "\r\n";

    juce::WebInputStream stream (url, false);
    stream.withCustomRequestCommand (request.method)
          .withExtraHeaders (headers)
          .withConnectionTimeout (ioTimeoutMs)
          .withNumRedirectsToFollow (0);     // never be sent on elsewhere, least of all to plain http

    if (! stream.connect (nullptr) || stream.getStatusCode() == 0)
        return false;

    response.status = stream.getStatusCode();
    response.headers.clear();
    const auto received = stream.getResponseHeaders();
    for (const auto& name : received.getAllKeys())
        response.headers[name.toLowerCase().toStdString()] = received[name].toStdString();

    std::string body;
    juce::HeapBlock<char> buffer (1 << 16);
    while (! stream.isExhausted())
    {
        if (shouldStop && shouldStop())
            return false;
        const int n = stream.read (buffer, 1 << 16);
        if (n < 0 || (n == 0 && stream.isError()))
            return false;
        if (n == 0)
            break;
        body.append (buffer, (std::size_t) n);
        if (body.size() > largestBody)
            return false;
    }
    if (stream.isError())
        return false;

    response.body = std::move (body);
    return true;
}

// --- hosting -------------------------------------------------------------------------

class SyncService::Listener final : private juce::Thread
{
public:
    Listener (SyncService& ownerToUse, int portToUse) : Thread ("Guitarrero sync host"), owner (ownerToUse), port (portToUse)
    {
        started = socket.createListener (port);
        if (started)
            startThread();
    }

    ~Listener() override
    {
        signalThreadShouldExit();
        socket.close();
        stopThread (3000);
    }

    bool isRunning() const noexcept { return started; }

    juce::String activity() const
    {
        const juce::ScopedLock sl (activityLock);
        return lastActivity;
    }

private:
    void run() override
    {
        DiskSyncStorage storage (owner.root, owner.deviceName);

        while (! threadShouldExit())
        {
            std::unique_ptr<juce::StreamingSocket> connection (socket.waitForNextConnection());
            if (connection == nullptr)
                break;
            serve (*connection, storage);
        }
    }

    void serve (juce::StreamingSocket& connection, DiskSyncStorage& storage)
    {
        guitarrero::HttpRequest request;
        std::string head, body;
        std::size_t expected = 0;

        const auto parse = [&request] (const std::string& data, std::size_t& bodySize)
        {
            const int size = guitarrero::parseHttpRequestHead (data, request);
            if (size > 0)
                bodySize = guitarrero::contentLength (request.headers);
            return size;
        };

        if (! readMessage (connection, head, body, parse, expected, [this] { return threadShouldExit(); }))
            return;
        request.body = std::move (body);

        // In live mode this machine is on stage: nothing may write to its library.
        guitarrero::HttpResponse response;
        if (owner.isHeld())
        {
            response.status = 503;
            response.headers["content-type"] = "text/plain; charset=utf-8";
            response.body = "In live mode: try again later.";
        }
        else
        {
            response = guitarrero::handleSyncRequest (request, storage, owner.hostKey.toStdString());
        }
        writeAll (connection, guitarrero::toWire (response));

        const bool changed = (request.method == "PUT" || request.method == "DELETE") && response.status < 300;
        {
            const juce::ScopedLock sl (activityLock);
            if (response.status == 401)
                lastActivity = "A device tried a wrong pairing code";
            else if (changed)
                lastActivity = "Receiving changes, " + juce::Time::getCurrentTime().toString (false, true, false);
            else
                lastActivity = "Last contact " + juce::Time::getCurrentTime().toString (false, true, false);
        }

        if (changed)
        {
            juce::WeakReference<SyncService> weak (&owner);
            juce::MessageManager::callAsync ([weak]
            {
                if (auto* service = weak.get())
                    service->notifyLibraryChanged();
            });
        }
    }

    SyncService& owner;
    const int port;
    juce::StreamingSocket socket;
    bool started = false;
    juce::CriticalSection activityLock;
    juce::String lastActivity;
};

// --- syncing -----------------------------------------------------------------------------

class SyncService::Client final : private juce::Thread
{
public:
    Client (SyncService& ownerToUse, guitarrero::SyncAddress addressToUse, juce::String codeToUse,
            std::optional<guitarrero::SyncStart> startToUse,
            std::function<void (const juce::String&)> progressToUse, std::function<void (Outcome)> doneToUse)
        : Thread ("Guitarrero sync"), owner (ownerToUse), address (std::move (addressToUse)),
          hostName (juce::String::fromUTF8 (address.host.c_str())), port (address.port),
          code (std::move (codeToUse)), chosen (startToUse),
          progress (std::move (progressToUse)), done (std::move (doneToUse))
    {
        startThread();
    }

    ~Client() override
    {
        stopThread (20000);
    }

    /// Stops the sync at its next step, or sooner in the middle of a transfer.
    void stop() { signalThreadShouldExit(); }

private:
    bool send (const guitarrero::HttpRequest& request, guitarrero::HttpResponse& response)
    {
        if (address.secure)
            return sendThroughSystem (juce::String::fromUTF8 (address.url().c_str()), request, response,
                                      [this] { return threadShouldExit(); });

        juce::StreamingSocket socket;
        if (! socket.connect (hostName, port, 5000))
            return false;
        if (! writeAll (socket, guitarrero::toWire (request, hostName.toStdString() + ":" + std::to_string (port))))
            return false;

        std::string head, body;
        std::size_t expected = 0;
        const auto parse = [&response] (const std::string& data, std::size_t& bodySize)
        {
            const int size = guitarrero::parseHttpResponseHead (data, response);
            if (size > 0)
                bodySize = guitarrero::contentLength (response.headers);
            return size;
        };

        if (! readMessage (socket, head, body, parse, expected, [this] { return threadShouldExit(); }))
            return false;
        response.body = std::move (body);
        return true;
    }

    void run() override
    {
        DiskSyncStorage here (owner.root, owner.deviceName);
        guitarrero::RemoteLibrary host ([this] (const guitarrero::HttpRequest& request, guitarrero::HttpResponse& response)
                                     { return send (request, response); },
                                     code.toStdString());

        // What the two libraries shared after the last sync with this host. There
        // is none before the first sync with it.
        const auto baseFile = owner.root.getChildFile (".guitarrero").getChildFile ("sync-" + hostKey() + ".json");
        const bool first = ! baseFile.existsAsFile();
        guitarrero::SyncBase base;
        guitarrero::parseSyncBase (baseFile.loadFileAsString().toStdString(), base);

        juce::WeakReference<SyncService> weak (&owner);

        // On the server's own machine the app and the server share one folder:
        // there is nothing to sync, and the app picks changes up from the folder itself.
        guitarrero::SyncIndex theirs;
        const bool listed = host.index (theirs);
        if (listed && theirs.device == owner.deviceName.toStdString()
            && theirs.library == owner.root.getFullPathName().toStdString())
        {
            const auto finished = done;
            juce::MessageManager::callAsync ([weak, finished]
            {
                auto* service = weak.get();
                if (service == nullptr)
                    return;
                service->syncing.store (false);
                service->outcomeText = "This library is the server's own: always up to date";
                if (finished)
                    finished ({ true, service->outcomeText });
            });
            return;
        }

        // A first sync between two libraries that differ starts as the player chose.
        auto start = guitarrero::SyncStart::merge;
        guitarrero::SyncIndex mine;
        if (first && listed && here.index (mine))
        {
            const auto difference = guitarrero::compareLibraries (mine, theirs);
            if (chosen.has_value())
                start = *chosen;
            else if (! difference.same() && ! mine.files.empty() && ! theirs.files.empty())
            {
                Outcome outcome;
                outcome.needsStartChoice = true;
                outcome.difference = difference;
                outcome.message = "This device and the server hold different libraries. Choose how to start syncing.";
                finish (outcome, false);
                return;
            }

            // Never make one side a copy of nothing.
            if ((start == guitarrero::SyncStart::sendThisLibrary && mine.files.empty())
                || (start == guitarrero::SyncStart::takeServers && theirs.files.empty()))
                start = guitarrero::SyncStart::merge;
        }

        const auto report = progress;
        const auto result = guitarrero::runSync (here, host, base, [&] (const guitarrero::SyncStep& step, int index, int total)
        {
            const char* verb = step.action == guitarrero::SyncAction::upload ? "Sending"
                             : step.action == guitarrero::SyncAction::download ? "Receiving" : "Removing";
            const juce::String line = juce::String (verb) + " " + juce::String (index + 1) + " of " + juce::String (total) + ": "
                                      + juce::String::fromUTF8 (step.path.c_str()).fromLastOccurrenceOf ("/", false, false);
            juce::MessageManager::callAsync ([weak, report, line]
            {
                if (weak.get() != nullptr && report)
                    report (line);
                // Each step is a moment to notice the player has gone live.
                if (auto* service = weak.get())
                    service->updateHold();
            });
            return ! threadShouldExit();
        }, start);

        // A first sync that makes one side a copy of the other is only remembered
        // once it is complete: until then the next sync starts it over, as chosen.
        const bool remember = result.reachedHost && (start == guitarrero::SyncStart::merge || result.succeeded());
        if (remember)
        {
            baseFile.getParentDirectory().createDirectory();
            baseFile.replaceWithText (juce::String (guitarrero::toJson (base)));
        }

        Outcome outcome;
        outcome.succeeded = result.succeeded();
        outcome.message = describe (result);
        if (threadShouldExit())
            outcome.message = "Stopped for live mode. The rest syncs afterwards.";
        else if (! result.reachedHost && host.lastStatus() == 503)
            outcome.message = "The other device is in live mode. It syncs afterwards.";
        else if (! result.reachedHost && host.lastStatus() == 401)
            outcome.message = guitarrero::isPairingCode (code.toStdString())
                                  ? "The pairing code is not the one shown on the other device."
                                  : "The server did not take the access key.";
        else if (! result.reachedHost && address.secure)
            outcome.message = "Could not reach the server securely. Check the address, and that the server has a valid certificate.";

        finish (outcome, result.downloaded + result.deletedHere > 0, first && remember);
    }

    /// The name the base and the chosen start are kept under for this host.
    std::string hostKey() const { return guitarrero::slugify (hostName.toStdString()); }

    /// Reports the outcome on the message thread.
    void finish (Outcome outcome, bool changedHere, bool startSettled = false)
    {
        juce::WeakReference<SyncService> weak (&owner);
        const auto finished = done;
        const auto key = hostKey();
        juce::MessageManager::callAsync ([weak, finished, outcome, changedHere, startSettled, key]
        {
            auto* service = weak.get();
            if (service == nullptr)
                return;
            service->syncing.store (false);
            service->outcomeText = outcome.message;
            if (startSettled)
                service->setChosenStart (key, std::nullopt);
            if (changedHere)
                service->notifyLibraryChanged();
            if (finished)
                finished (outcome);
        });
    }

    SyncService& owner;
    const guitarrero::SyncAddress address;
    const juce::String hostName;
    const int port;
    const juce::String code;
    const std::optional<guitarrero::SyncStart> chosen;
    std::function<void (const juce::String&)> progress;
    std::function<void (Outcome)> done;
};

// --- service ---------------------------------------------------------------------------------

SyncService::SyncService (const juce::File& libraryRoot, juce::PropertiesFile* settings, std::function<void()> onLibraryChanged)
    : root (libraryRoot), props (settings), libraryChanged (std::move (onLibraryChanged))
{
    deviceName = juce::SystemStats::getComputerName();
    if (deviceName.isEmpty())
        deviceName = juce::SystemStats::getDeviceDescription();

    if (props != nullptr)
        hostKey = props->getValue ("pairingCode");
    if (hostKey.length() != 6)
    {
        juce::Random random;
        hostKey = juce::String (100000 + random.nextInt (900000));
        if (props != nullptr)
            props->setValue ("pairingCode", hostKey);
    }

    if (props != nullptr && props->getBoolValue ("hosting", false))
        setHosting (true);
}

SyncService::~SyncService()
{
    stopTimer();
    client.reset();
    listener.reset();
    masterReference.clear();
}

void SyncService::setHosting (bool shouldHost, int port)
{
    if (shouldHost == isHosting())
        return;

    listener.reset();
    if (shouldHost)
    {
        auto started = std::make_unique<Listener> (*this, port);
        if (started->isRunning())
            listener = std::move (started);
    }
    if (props != nullptr)
        props->setValue ("hosting", isHosting());
}

juce::StringArray SyncService::addresses() const
{
    juce::StringArray result;
    const auto name = juce::SystemStats::getComputerName().replaceCharacter (' ', '-').retainCharacters (
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-");
    if (name.isNotEmpty())
        result.add (name + ".local");
    for (const auto& address : juce::IPAddress::getAllAddresses (false))
        if (address != juce::IPAddress::local (false))
            result.add (address.toString());
    return result;
}

juce::String SyncService::hostActivity() const
{
    return listener != nullptr ? listener->activity() : juce::String();
}

void SyncService::syncWith (const juce::String& hostAddress, const juce::String& code,
                            std::function<void (const juce::String&)> progress, std::function<void (Outcome)> done,
                            std::optional<guitarrero::SyncStart> start)
{
    if (syncing.exchange (true))
        return;

    const auto typed = hostAddress.trim();
    if (props != nullptr)
    {
        props->setValue ("syncHost", typed);
        props->setValue ("syncCode", code.trim());
    }

    // An access key opens the library to anyone who has it, so it never
    // travels in the clear: only the home network's pairing code goes over plain HTTP.
    guitarrero::SyncAddress address;
    juce::String refusal;
    updateHold();
    if (isHeld())
        refusal = "Not in live mode. Syncing waits until you leave it.";
    else if (! guitarrero::parseSyncAddress (typed.toStdString(), defaultPort, address))
        refusal = "The server address is not one the app can use.";
    else if (! address.secure && ! guitarrero::isPairingCode (code.toStdString()))
        refusal = "An access key is only sent over https: start the address with https://";

    if (refusal.isNotEmpty())
    {
        juce::WeakReference<SyncService> weak (this);
        juce::MessageManager::callAsync ([weak, refusal, done = std::move (done)]
        {
            auto* service = weak.get();
            if (service == nullptr)
                return;
            service->syncing.store (false);
            service->outcomeText = refusal;
            if (done)
                done ({ false, refusal });
        });
        return;
    }

    const auto key = guitarrero::slugify (address.host);
    if (start.has_value())
        setChosenStart (key, start);

    client.reset();
    client = std::make_unique<Client> (*this, std::move (address), code.trim(), chosenStart (key),
                                       std::move (progress), std::move (done));
}

namespace
{
    const char* nameOf (guitarrero::SyncStart start)
    {
        switch (start)
        {
            case guitarrero::SyncStart::sendThisLibrary: return "send";
            case guitarrero::SyncStart::takeServers:     return "take";
            case guitarrero::SyncStart::merge:           break;
        }
        return "merge";
    }
}

std::optional<guitarrero::SyncStart> SyncService::chosenStart (const std::string& key) const
{
    if (props == nullptr)
    {
        const auto it = chosenStarts.find (key);
        return it != chosenStarts.end() ? std::optional (it->second) : std::nullopt;
    }
    const auto value = props->getValue ("syncStart-" + juce::String (key));
    for (const auto start : { guitarrero::SyncStart::merge, guitarrero::SyncStart::sendThisLibrary, guitarrero::SyncStart::takeServers })
        if (value == nameOf (start))
            return start;
    return std::nullopt;
}

void SyncService::setChosenStart (const std::string& key, std::optional<guitarrero::SyncStart> start)
{
    if (props == nullptr)
    {
        if (start.has_value())
            chosenStarts[key] = *start;
        else
            chosenStarts.erase (key);
        return;
    }
    if (start.has_value())
        props->setValue ("syncStart-" + juce::String (key), nameOf (*start));
    else
        props->removeValue ("syncStart-" + juce::String (key));
}

juce::String SyncService::savedHost() const { return props != nullptr ? props->getValue ("syncHost") : juce::String(); }
juce::String SyncService::savedCode() const { return props != nullptr ? props->getValue ("syncCode") : juce::String(); }

void SyncService::setAutoSync (bool shouldSync, std::function<bool()> mayRun)
{
    autoSync = shouldSync;
    autoSyncAllowed = std::move (mayRun);
    ticksUntilSync = 2;     // soon after start-up
    runTimerIfNeeded();
}

void SyncService::catchUp (std::optional<guitarrero::SyncStart> start)
{
    updateHold();
    if (savedHost().isEmpty() || savedCode().isEmpty() || isHeld() || isSyncing())
        return;
    if (autoSyncAllowed && ! autoSyncAllowed())
        return;

    catchingUp = true;
    catchUpStarted = juce::Time::getMillisecondCounterHiRes();
    catchUpLine = "Connecting";
    catchUpResult.reset();

    juce::WeakReference<SyncService> weak (this);
    syncWith (savedHost(), savedCode(),
              [weak] (const juce::String& line)
              {
                  if (auto* service = weak.get())
                      service->catchUpLine = line;
              },
              [weak] (Outcome outcome)
              {
                  auto* service = weak.get();
                  if (service == nullptr)
                      return;
                  service->catchingUp = false;
                  service->catchUpResult = outcome;
                  service->ticksUntilSync = 20;     // just synced: the next one in the usual while
              },
              start);
}

double SyncService::catchUpSeconds() const
{
    return catchingUp ? (juce::Time::getMillisecondCounterHiRes() - catchUpStarted) / 1000.0 : 0.0;
}

std::optional<SyncService::Outcome> SyncService::takeCatchUpOutcome()
{
    auto outcome = std::move (catchUpResult);
    catchUpResult.reset();
    return outcome;
}

void SyncService::holdWhile (std::function<bool()> shouldHold)
{
    holdCondition = std::move (shouldHold);
    updateHold();
    runTimerIfNeeded();
}

void SyncService::runTimerIfNeeded()
{
    if (autoSync || holdCondition)
        startTimer (250);
    else
        stopTimer();
}

void SyncService::updateHold()
{
    const bool shouldHold = holdCondition && holdCondition();
    if (shouldHold == held.load())
        return;
    held.store (shouldHold);

    if (shouldHold)
    {
        if (client != nullptr)
            client->stop();
    }
    else if (reloadWaiting)
    {
        reloadWaiting = false;
        if (libraryChanged)
            libraryChanged();
    }
}

void SyncService::notifyLibraryChanged()
{
    if (isHeld())
        reloadWaiting = true;
    else if (libraryChanged)
        libraryChanged();
}

void SyncService::syncSoon()
{
    if (autoSync)
        ticksUntilSync = juce::jmin (ticksUntilSync, 3);
}

void SyncService::timerCallback()
{
    updateHold();
    if (! autoSync || ++quarterSeconds < 4)
        return;
    quarterSeconds = 0;

    constexpr int secondsBetweenSyncs = 20;
    if (--ticksUntilSync > 0)
        return;
    ticksUntilSync = secondsBetweenSyncs;

    if (isSyncing() || isHeld() || savedHost().isEmpty() || savedCode().isEmpty())
        return;
    if (autoSyncAllowed && ! autoSyncAllowed())
    {
        ticksUntilSync = 5;     // try again shortly
        return;
    }
    syncWith (savedHost(), savedCode(), {}, {});
}
