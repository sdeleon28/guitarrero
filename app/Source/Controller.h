#pragma once

#include <juce_data_structures/juce_data_structures.h>
#include <juce_events/juce_events.h>

#include "AudioHost.h"
#include "Library.h"

/// What the app is doing: which setlist and song are current, what is playing,
/// which tone is live, what is being recorded. The screens read it and call it;
/// it keeps the audio session, the library on disk and the saved settings in
/// step. It sends a change message whenever something other than the playhead
/// changes.
///
/// Used from the message thread, except handleProgramChange().
class Controller final : public juce::ChangeBroadcaster,
                         private juce::Timer,
                         private juce::AsyncUpdater
{
public:
    enum class Mode { practice = 0, live };

    Controller (AudioHost& audioHost, Library& libraryToUse, juce::PropertiesFile* settingsFile);
    ~Controller() override;

    AudioHost& audio() noexcept { return host; }
    Library& library() noexcept { return lib; }
    guitarrero::Session& session() noexcept { return host.session(); }

    /// A setlist or the tone library was edited through the library directly:
    /// brings the song list, the program change list and the screens up to date.
    void libraryEdited();

    /// Reads the library from disk again (after a sync or an import) and
    /// reloads the current song.
    void reloadLibrary();

    // --- setlist and song ---------------------------------------------------

    /// The setlist being played; empty when browsing every song.
    const std::string& currentSetlistId() const noexcept { return setlistId; }
    juce::String currentSetlistName() const;
    void selectSetlist (const std::string& id);

    /// The songs of the current setlist in playing order (every song when no setlist is chosen).
    std::vector<const guitarrero::Song*> songList() const;

    /// Position of the current song in songList(), or -1 when no song is loaded.
    int songIndex() const noexcept { return currentIndex; }
    void selectSong (int index);
    void selectSongById (const std::string& id);

    bool hasSong() const noexcept { return ! currentSong.id.empty(); }

    /// The current song. With no song loaded this is an empty stand-in that
    /// still has tone slots, so the app is always a playable amp.
    const guitarrero::Song& song() const noexcept { return currentSong; }
    const guitarrero::SongUserData& songData() const noexcept { return currentData; }

    /// Changes the current song's data, saves it and updates what is playing.
    void editSongData (const std::function<void (guitarrero::SongUserData&)>& edit);

    /// The program change that launches a song of the current list: its own
    /// (the player's, or else the one it was imported with), or its position;
    /// 0 when another song has claimed its position's number.
    int programFor (int indexInList) const;

    // --- transport ----------------------------------------------------------
    bool isPlaying() const noexcept;
    double position() const noexcept;
    void togglePlay();
    void play (double fromBeat);
    void stop();

    /// A pad was tapped: starts playing from there, or while playing jumps there at the next bar line.
    void padTapped (double beat);

    guitarrero::BeatRange loop() const noexcept;
    bool isLoopEnabled() const noexcept;
    void setLoop (guitarrero::BeatRange range);
    void setLoopEnabled (bool enabled);

    /// Gives the looped stretch to a slot's tone, or with silentSlot to none, leaving
    /// the guitar silent there: the song does so from now on and carries on as before
    /// after it. Not while recording, and only to a slot that has a tone. Returns
    /// whether the song now does so.
    bool giveLoopTo (int slot);

    /// Whether the whole looped stretch already plays a slot (with silentSlot: is silent).
    bool loopPlays (int slot) const;

    /// How the guitar's volume goes across the looped stretch: up from silence to
    /// full, down from full to silence, or at full throughout.
    enum class Fade { none = 0, in, out };

    /// Draws a fade across the looped stretch on the guitar's volume pedal, which
    /// sits after every tone and leaves the faders alone; Fade::none puts it back
    /// at full. Before and after the loop the song does as it did. Not while
    /// recording. Returns whether the song now does so.
    bool fadeLoop (Fade fade);

    /// Whether the guitar's volume already goes that way across the looped stretch.
    bool loopFades (Fade fade) const;

    /// The stretch a pad's level is set over: the whole loop when it is on and the
    /// pad lies in it, so a loop's pads are turned up or down together; else the pad.
    guitarrero::BeatRange levelStretchFor (guitarrero::BeatRange pad) const noexcept;

    /// The guitar's volume pedal position at the start of a stretch, 0 silent to 1 full.
    float volumeAt (guitarrero::BeatRange range) const noexcept;

    /// Holds the guitar's volume pedal at one position across a stretch, as a pad's
    /// level: whatever fade was there is replaced, and before and after it the song
    /// does as it did. Not while recording. Returns whether the song now does so.
    bool setVolumeAcross (guitarrero::BeatRange range, float position);

    // --- tones ---------------------------------------------------------------
    int liveSlot() const noexcept;
    void selectSlot (int slot);

    /// The tone in a slot of the current song, or nullptr for an empty slot.
    const guitarrero::Tone* slotTone (int slot) const;
    void assignTone (int slot, const std::string& toneId);

    /// Moves a slot's tone to another slot, with its level, automation and the
    /// switches that go to it; a tone already there takes the other's place.
    /// The tone that was playing keeps playing. Not while recording.
    bool moveSlot (int from, int to);

    /// Puts a copy of a slot's tone, made in the library under a name of its
    /// own, in another slot, replacing what was there. Not while recording.
    bool duplicateSlot (int from, int to);

    /// Takes a slot's tone out of the song, with its level, colour and automation;
    /// the tone stays in the library. The bars the song played it in are silent
    /// from now on, at once if the song is playing one. Not while recording.
    bool removeSlot (int slot);
    float slotFader (int slot) const;
    void setSlotFader (int slot, float gain);

    /// The level of the tones as a group, on top of each slot's own: what goes
    /// out to the front of house, the master in live mode. It belongs to the
    /// setlist (to the app with no setlist chosen), so a tone at a level sounds
    /// the same in every song of the set.
    float guitarFader() const noexcept { return guitarLevel; }
    void setGuitarFader (float gain);

    /// The level of the backing's stems as a group, on top of each stem's own;
    /// the setlist's too.
    float backingFader() const noexcept { return backingLevel; }
    void setBackingFader (float gain);

    /// The running chain of a slot, or nullptr for an empty slot.
    std::shared_ptr<guitarrero::Chain> slotChain (int slot) const;

    /// Where a control of a slot stands right now, automation included. The
    /// key is "blockId.paramId", or "blockId.on" for a block's switch.
    float controlValue (int slot, const std::string& key) const;

    /// The player moved a control of a slot. While recording this is captured
    /// as automation of the song; otherwise it edits the tone itself, in the
    /// library, for every song that uses it.
    void moveControl (int slot, const std::string& key, float value);

    /// Tone library editing. While a tone is auditioned it replaces the live
    /// slot's sound until endAudition(), without touching the song.
    void auditionTone (const std::string& toneId);
    void endAudition();
    const std::string& auditionedTone() const noexcept { return auditionId; }

    /// Changes a tone of the library: a control, or its chain (blocks added,
    /// removed, moved, given another variant). Heard at once wherever the tone
    /// is playing, and written to disk a moment later.
    void editTone (const std::string& toneId, const std::function<void (guitarrero::Tone&)>& edit);
    void deleteTone (const std::string& toneId);

    /// The chain an auditioned tone is playing through.
    std::shared_ptr<guitarrero::Chain> auditionChain() const;

    // --- pedalboards ------------------------------------------------------------

    /// Saves the current song's four tones and their levels as a board. Returns its id.
    std::string saveBoard (const juce::String& name);

    /// Puts a board's tones in the current song's slots.
    void loadBoard (const std::string& boardId);
    void deleteBoard (const std::string& boardId);

    // --- the mod strip -------------------------------------------------------------

    /// What the mod strip does for a slot's tone right now.
    struct Mod
    {
        bool available = false;     // the tone has a mod control that exists in its chain
        juce::String name;          // "Delay Mix"
        juce::String reading;       // "32%"
        float position = 0.0f;      // 0 at the bottom of the strip, 1 at the top
    };

    Mod mod (int slot) const;

    /// The player moved the strip. Recorded as automation during a pass;
    /// otherwise it lasts until the tone is loaded again, and is not saved.
    void setModPosition (int slot, float position);

    /// A MIDI controller moved: the expression pedal moves the live tone's mod
    /// control. Called on the MIDI thread.
    void handleController (int channel, int controller, int value);

    int expressionController() const noexcept { return expressionCc.load(); }
    void setExpressionController (int controllerNumber);
    juce::String lastControllerReceived() const;

    /// While tuning the guitar is silent, as a tuner pedal would make it; the
    /// live tone returns when tuning ends.
    void setTuning (bool shouldTune);
    bool isTuning() const noexcept { return tuning; }

    // --- recording tone switches and control moves ------------------------------
    bool isRecording() const noexcept { return recorder.isRecording() || recordArmed; }
    void setRecording (bool shouldRecord);
    double recordGrid() const noexcept { return recorder.getGrid(); }
    void setRecordGrid (double beats);
    void clearAutomation();

    // --- the reference take of the dry guitar -----------------------------------
    bool hasTake() const noexcept { return takeAvailable; }
    bool isTakeRecording() const noexcept { return takeArmed; }
    void setTakeRecording (bool shouldRecord);
    bool isPlayingTake() const noexcept;
    void setPlayingTake (bool shouldPlayTake);
    void deleteTake();

    // --- backing ----------------------------------------------------------------
    Mode mode() const noexcept { return currentMode; }
    void setMode (Mode newMode);
    bool areStemsLoading() const noexcept { return stemsLoading; }
    guitarrero::StemMix stemMix (int stemIndex) const;
    void setStemMix (int stemIndex, guitarrero::StemMix mix);

    /// The colour of a stem's fader: the player's choice, else the one the song
    /// came with, else guitarrero::noColour.
    std::uint32_t stemColour (int stemIndex) const;

    // --- program change -----------------------------------------------------------

    /// Launches the song a program change asks for, or stops on program 0.
    /// Called on the MIDI thread; does no file access and waits for nothing.
    void handleProgramChange (int channel, int program);

    std::uint32_t programChannels() const noexcept { return channelMask.load(); }
    void setProgramChannels (std::uint32_t mask);

    /// How long after a program change the band's first beat falls, in milliseconds.
    /// Negative when the program change arrives after the beat: the song then starts that far in.
    double launchDelayMs() const noexcept { return launchDelay.load(); }
    void setLaunchDelayMs (double ms);

    /// The last program change received, as "channel:program", for the settings screen.
    juce::String lastProgramChange() const;

    // --- device settings ------------------------------------------------------------
    float inputTrim() const noexcept { return trim; }
    void setInputTrim (float value);
    void setGuitarChannel (int index);
    void setClickChannel (int index);
    void setBufferSize (int samples);
    void setInputDevice (const juce::String& id);

    /// Applies the saved device settings once the audio device is running.
    void audioStarted();

    juce::PropertiesFile* settings() noexcept { return props; }

    /// Called after edits were written to disk, so they can be synced.
    std::function<void()> onSaved;

private:
    struct LaunchList
    {
        std::vector<std::shared_ptr<const guitarrero::PreparedSong>> songs;
        std::vector<int> programs;       // each song's own program change, 0 for none
        std::vector<double> bpms;
    };

    void timerCallback() override;
    void handleAsyncUpdate() override;

    struct CachedChain
    {
        std::string shape;                  // the tone's blocks: ids, kinds and variants, in order
        std::shared_ptr<guitarrero::Chain> chain;
    };

    void loadSong (const guitarrero::Song* songToLoad, bool alreadyInSession);
    std::shared_ptr<const guitarrero::PreparedSong> prepare (const guitarrero::Song& song, const guitarrero::SongUserData& data);
    std::shared_ptr<guitarrero::Chain> chainFor (const guitarrero::Tone& tone, const std::string& use);
    void dropChains();
    void refreshModTargets();
    void pushSongToSession (bool reload);
    void rebuildLaunchList();
    void saveSongDataSoon();
    void flushSongData();
    void loadBackingAndTake();
    void applyStemMix();
    void applyBackingLevel();
    void finishRecordingPass();
    void finishTake();
    guitarrero::SongUserData loadJamData() const;
    int slotCount() const noexcept { return guitarrero::ToneRack::numSlots; }

    AudioHost& host;
    Library& lib;
    juce::PropertiesFile* props;

    std::string setlistId;
    int currentIndex = -1;
    guitarrero::Song currentSong;
    guitarrero::SongUserData currentData;
    bool dataDirty = false;

    // The groups' levels, as the current setlist keeps them; saved along with the song's data.
    float guitarLevel = 1.0f, backingLevel = 1.0f;
    bool levelsDirty = false;
    void loadLevels();
    void saveLevels();
    int saveCountdown = 0;

    Mode currentMode = Mode::practice;
    float trim = 0.5f;
    std::string auditionId;
    int auditionSlot = 0;
    bool tuning = false;
    int slotBeforeTuning = 0;

    guitarrero::AutomationRecorder recorder;
    bool recordArmed = false;          // record was pressed while stopped: starts with playback

    bool takeArmed = false, takeAvailable = false, takeDirty = false;
    bool stemsLoading = false;
    int loadGeneration = 0;
    int lastFinishedCount = 0;
    int ticksUntilFolderCheck = 0;
    bool wasPlaying = false;

    // One chain per tone and use ("0" for its first slot in a song, "1" for a
    // second slot with the same tone, "audition"), shared by every song.
    std::map<std::string, CachedChain> chains;
    double chainRate = 0.0;

    juce::ThreadPool background { 2 };

    /// Where each slot's mod control lives, for the MIDI thread to move without lookups.
    struct ModTargets
    {
        struct Target
        {
            std::shared_ptr<guitarrero::Chain> chain;
            std::string key;
            int block = 0, param = 0;
            guitarrero::ModControl range;
        };
        std::array<Target, (size_t) guitarrero::ToneRack::numSlots> slots;
    };

    // Shared with the MIDI thread
    juce::CriticalSection modLock;
    std::shared_ptr<const ModTargets> modTargets;
    std::atomic<int> expressionCc { 11 }, lastCc { -1 }, lastCcValue { 0 };
    std::atomic<int> pedalSlot { -1 };          // a pedal move waiting to be noted by a recording pass
    std::atomic<float> pedalValue { 0.0f };
    std::atomic<double> pedalBeat { 0.0 };      // where the song was when the pedal moved

    juce::CriticalSection launchLock;
    std::shared_ptr<const LaunchList> launchList;
    std::atomic<std::uint32_t> channelMask { 0 };
    std::atomic<double> launchDelay { 0.0 };
    std::atomic<int> launchedIndex { -1 }, lastChannel { 0 }, lastProgram { -1 };

    JUCE_DECLARE_WEAK_REFERENCEABLE (Controller)
};
