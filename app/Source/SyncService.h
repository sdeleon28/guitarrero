#pragma once

#include <map>
#include <optional>

#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>
#include <juce_events/juce_events.h>

#include "Library.h"

/// Sync between this device's library and another's, over the local network or,
/// with an https:// address and an access key, over the internet.
///
/// Hosting serves the library to other devices (the computer does this); syncing
/// brings this library and a host's into line (the phone does this). Both run on
/// their own threads. See docs/library-format.md for the protocol.
class SyncService final : private juce::Timer
{
public:
    static constexpr int defaultPort = 7355;

    /// onLibraryChanged is called on the message thread after files of this
    /// library were changed by a sync, in either role.
    SyncService (const juce::File& libraryRoot, juce::PropertiesFile* settings, std::function<void()> onLibraryChanged);
    ~SyncService();

    // --- hosting ---------------------------------------------------------------
    void setHosting (bool shouldHost, int port = defaultPort);
    bool isHosting() const noexcept { return listener != nullptr; }

    /// The code another device must enter to sync with this one.
    juce::String pairingCode() const { return hostKey; }

    /// The addresses this device can be reached at, most convenient first.
    juce::StringArray addresses() const;

    /// What the host last did, for display ("Santi's iPhone synced 3 files").
    juce::String hostActivity() const;

    // --- syncing ---------------------------------------------------------------
    struct Outcome
    {
        bool succeeded = false;
        juce::String message;

        /// A first sync with a server whose library differs from this one's
        /// waits for the player to choose how it starts (see syncWith).
        bool needsStartChoice = false;
        guitarrero::SyncDifference difference;
    };

    /// Starts a sync with a host: "studio.local" or "192.168.1.20", optionally
    /// with ":port", with the pairing code; or "https://203.0.113.7" with the
    /// server's access key. progress and done are called on the message thread.
    ///
    /// The first sync with a server, when both sides already hold libraries that
    /// differ, does nothing until asked how to start: it ends with needsStartChoice,
    /// and is then started again with start set. That choice is kept until a first
    /// sync completes, so one that is stopped part way carries on as chosen.
    void syncWith (const juce::String& hostAddress, const juce::String& code,
                   std::function<void (const juce::String&)> progress, std::function<void (Outcome)> done,
                   std::optional<guitarrero::SyncStart> start = std::nullopt);
    bool isSyncing() const noexcept { return syncing.load(); }

    /// Keeps the library in step with the saved server without being asked:
    /// every so often, and soon after syncSoon() is called. mayRun is asked
    /// first each time, so the app can hold syncing off while a song plays.
    void setAutoSync (bool shouldSync, std::function<bool()> mayRun = {});

    /// Asks for a sync in a few seconds, after something was saved here.
    void syncSoon();

    /// Brings this library up to date with the saved server before the player
    /// starts: the app calls it when it opens and when it comes back to the
    /// front. Does nothing without a saved server, while held, while a sync is
    /// already running, or while syncing must wait (see setAutoSync).
    /// isCatchingUp() is true from then until that sync ends or the player
    /// skips the wait; the sync itself carries on either way.
    void catchUp (std::optional<guitarrero::SyncStart> start = std::nullopt);
    bool isCatchingUp() const noexcept { return catchingUp; }
    void skipCatchUp() noexcept { catchingUp = false; }
    /// How long the catch-up has been running, and the step it is on.
    double catchUpSeconds() const;
    juce::String catchUpProgress() const { return catchUpLine; }
    /// How the last catch-up ended, handed over once, so the app can ask how a
    /// first sync with a server should start.
    std::optional<Outcome> takeCatchUpOutcome();

    /// Holds all syncing while shouldHold says so; the app holds it in live mode,
    /// where nothing may touch the disk, the network or the loaded tones. No sync
    /// starts, by itself or when asked; one under way stops at once and the rest
    /// waits; devices syncing with this one are turned away; and changes that had
    /// already arrived are loaded only once the hold is over. Checked a few times
    /// a second, and whenever a sync is asked for.
    void holdWhile (std::function<bool()> shouldHold);
    bool isHeld() const noexcept { return held.load(); }

    /// How the last sync went, for display.
    juce::String lastOutcome() const { return outcomeText; }

    juce::String savedHost() const;
    juce::String savedCode() const;

private:
    class Listener;
    class Client;

    juce::File root;
    juce::PropertiesFile* props;
    std::function<void()> libraryChanged;
    juce::String hostKey, deviceName;
    std::unique_ptr<Listener> listener;
    std::unique_ptr<Client> client;
    std::atomic<bool> syncing { false };
    bool autoSync = false;
    std::function<bool()> autoSyncAllowed;
    int ticksUntilSync = 0;
    juce::String outcomeText;
    std::function<bool()> holdCondition;
    std::atomic<bool> held { false };
    bool reloadWaiting = false;
    int quarterSeconds = 0;

    std::map<std::string, guitarrero::SyncStart> chosenStarts;     // by host, for when there are no settings
    bool catchingUp = false;
    double catchUpStarted = 0.0;
    juce::String catchUpLine;
    std::optional<Outcome> catchUpResult;

    void timerCallback() override;
    void updateHold();
    std::optional<guitarrero::SyncStart> chosenStart (const std::string& hostKey) const;
    void setChosenStart (const std::string& hostKey, std::optional<guitarrero::SyncStart> start);
    void runTimerIfNeeded();
    /// Tells the app its library changed on disk, or, while held, remembers to.
    void notifyLibraryChanged();

    JUCE_DECLARE_WEAK_REFERENCEABLE (SyncService)
};

/// Sends a sync request through the system's HTTP stack (NSURLSession on Apple
/// platforms), which speaks HTTPS and checks the server's certificate as a
/// browser does. baseUrl is "https://host:port". Returns false when the host
/// could not be reached securely, or when shouldStop says so while the answer
/// is arriving.
bool sendThroughSystem (const juce::String& baseUrl, const guitarrero::HttpRequest& request,
                        guitarrero::HttpResponse& response, const std::function<bool()>& shouldStop = {});
