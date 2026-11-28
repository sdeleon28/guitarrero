#pragma once

#include <juce_data_structures/juce_data_structures.h>
#include <juce_events/juce_events.h>

#include <set>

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
    /// Practice plays the backing under the guitar; playback plays it under the
    /// song's reference take, through the tones, so they can be worked on hands
    /// free, and is where the take is recorded; live sends out the guitar alone.
    enum class Mode { practice = 0, playback, live };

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

    /// The current song, laid out as the player laid it out (see layOutSong). With no
    /// song loaded this is an empty stand-in that still has tone slots, so the app is
    /// always a playable amp.
    const guitarrero::Song& song() const noexcept { return currentSong; }
    const guitarrero::SongUserData& songData() const noexcept { return currentData; }

    /// Changes the current song's data, as a step that can be undone, and updates what is playing.
    void editSongData (const std::function<void (guitarrero::SongUserData&)>& edit);

    /// The program change that launches a song of the current list: its own
    /// (the player's, or else the one it was imported with), or its position;
    /// 0 when another song has claimed its position's number.
    int programFor (int indexInList) const;

    // --- transport ----------------------------------------------------------
    bool isPlaying() const noexcept;
    double position() const noexcept;

    /// Plays from where the playhead is, or stops. With a take armed, it counts
    /// in first: see play().
    void togglePlay();

    /// Plays from a beat. With a take armed it counts in for two bars first,
    /// starting that far before the beat, so the backing before it is heard and
    /// a click counts the beats before the song's start. What is recorded is the
    /// range if there is one (Play starts at the range then), or else the song
    /// from that beat on.
    void play (double fromBeat);
    void stop();

    static constexpr int countInBars = 2;

    /// A pad was tapped: starts playing from there, or while playing jumps there at the next bar line.
    void padTapped (double beat);

    // --- the range and the loop ----------------------------------------------

    /// The stretch of the song the player picked: what holding a tone or a fade
    /// acts on, what a recording punches in and out of, and what the loop goes
    /// round. Empty for none. A new song starts with none.
    guitarrero::BeatRange range() const noexcept { return currentRange; }
    bool hasRange() const noexcept { return ! currentRange.isEmpty(); }

    /// Picks a stretch; an empty one clears it, and with it the loop. Picking
    /// another leaves the loop on or off as it was.
    void setRange (guitarrero::BeatRange range);

    /// Whether playback goes round the range. Only with a range.
    bool isLoopEnabled() const noexcept { return loopOn; }
    void setLoopEnabled (bool enabled);

    /// Gives the range to a slot's tone, or with silentSlot to none, leaving the
    /// guitar silent there: the song does so from now on and carries on as before
    /// after it. Only to a slot that has a tone. Returns whether the song now does so.
    bool giveRangeTo (int slot);

    /// Whether the whole range already plays a slot (with silentSlot: is silent).
    bool rangePlays (int slot) const;

    /// How the guitar's volume goes across the range: up from silence to full,
    /// down from full to silence, or at full throughout.
    enum class Fade { none = 0, in, out };

    /// Draws a fade across the range on the guitar's volume pedal, which sits
    /// after every tone and leaves the faders alone; Fade::none puts it back at
    /// full. Before and after the range the song does as it did. Returns whether
    /// the song now does so.
    bool fadeRange (Fade fade);

    /// Whether the guitar's volume already goes that way across the range.
    bool rangeFades (Fade fade) const;

    /// The stretch a pad's level is set over: the whole range when the pad lies
    /// in it, so a range's pads are turned up or down together; else the pad.
    guitarrero::BeatRange levelStretchFor (guitarrero::BeatRange pad) const noexcept;

    /// The guitar's volume pedal position at the start of a stretch, 0 silent to 1 full.
    float volumeAt (guitarrero::BeatRange range) const noexcept;

    /// Holds the guitar's volume pedal at one position across a stretch, as a pad's
    /// level: whatever fade was there is replaced, and before and after it the song
    /// does as it did. Returns whether the song now does so.
    bool setVolumeAcross (guitarrero::BeatRange range, float position);

    /// Copies what the range does onto the stretch of the same length that starts at
    /// a beat: which tone plays, the automation, the guitar's volume and the reference
    /// take, crossfaded into what is there at either end. What the stretch had is
    /// replaced, and loop takes in it are committed first, as recording over them
    /// would. Cut short at the end of the song; not while a take records. Returns
    /// the stretch written, empty when nothing was.
    guitarrero::BeatRange copyRangeTo (double beat);

    /// Silences the reference take across the range, after committing the loop takes in it.
    /// Returns false when there is no range, a take records or the take holds nothing there.
    bool clearTakeInRange();

    // --- tones ---------------------------------------------------------------
    int liveSlot() const noexcept;
    void selectSlot (int slot);

    /// The tone in a slot of the current song, or nullptr for an empty slot.
    const guitarrero::Tone* slotTone (int slot) const;
    void assignTone (int slot, const std::string& toneId);

    /// Moves a slot's tone to another slot, with its level, automation and the
    /// switches that go to it; a tone already there takes the other's place.
    /// The tone that was playing keeps playing.
    bool moveSlot (int from, int to);

    /// Puts a copy of a slot's tone, made in the library under a name of its
    /// own, in another slot, replacing what was there.
    bool duplicateSlot (int from, int to);

    /// Takes a slot's tone out of the song, with its level, colour and automation;
    /// the tone stays in the library. The bars the song played it in are silent
    /// from now on, at once if the song is playing one.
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

    /// The player moved a control of a slot: it edits the tone itself, in the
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

    /// The player moved the strip: it lasts until the tone is loaded again, and is not saved.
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

    /// Takes every tone switch, control lane and guitar volume change out of the song.
    void clearAutomation();

    // --- drawing lanes ---------------------------------------------------------------

    /// A lane of the song: a control of a slot's tone ("blockId.paramId", or "blockId.on"),
    /// or with volumeSlot the guitar's volume pedal.
    struct Lane
    {
        static constexpr int volumeSlot = -1;
        int slot = volumeSlot;
        std::string key;

        bool isVolume() const noexcept { return slot == volumeSlot; }
        bool operator== (const Lane& other) const noexcept { return slot == other.slot && key == other.key; }
        bool operator!= (const Lane& other) const noexcept { return ! (*this == other); }
    };

    /// The lanes that move somewhere in a stretch: the slots' controls in slot order,
    /// then the volume.
    std::vector<Lane> lanesIn (guitarrero::BeatRange stretch) const;

    /// Whether a control of a tone moves somewhere in a stretch (the volume is not one).
    bool anyControlMovesIn (guitarrero::BeatRange stretch) const;

    /// Whether a lane can be drawn: the volume, or a control of a slot's tone that its chain has.
    bool laneExists (const Lane& lane) const;

    /// A lane's points; empty when it is not automated.
    std::vector<guitarrero::AutomationPoint> lanePoints (const Lane& lane) const;

    /// What a lane holds before its first point: the tone's own setting, or full volume.
    float laneBase (const Lane& lane) const;

    /// How many choices a lane steps between: 2 for an on/off switch, the control's
    /// own for one that is one of a few choices, 0 for a lane that glides.
    int laneSteps (const Lane& lane) const;

    /// A lane's name ("Delay Mix", "Volume") and how a value of it reads ("32%", "-6.0 dB").
    juce::String laneName (const Lane& lane) const;
    juce::String laneReading (const Lane& lane, float value) const;

    /// Puts drawn points in place of a stretch of a lane, the lane going back to what it
    /// did after it (see guitarrero::writeStretch). One undo step. Returns whether the song
    /// now does so.
    bool drawLane (const Lane& lane, guitarrero::BeatRange stretch, const std::vector<guitarrero::AutomationPoint>& points);

    /// A stretch of a lane put back to what came into it. One undo step.
    bool resetLane (const Lane& lane, guitarrero::BeatRange stretch);

    /// Gives a lane points edited one by one. One undo step. An empty list takes the lane out.
    bool setLanePoints (const Lane& lane, std::vector<guitarrero::AutomationPoint> points);

    /// Moves the range its own length on or back, a bar at the least and in whole bars,
    /// to work through a song phrase by phrase. Cut short at the end of the song.
    bool stepRange (int direction);

    // --- laying the song out ---------------------------------------------------------

    /// Makes the song longer or shorter at its end: bars added carry on its last section,
    /// sections past a new end go. Kept with the song's data, in place of how it was
    /// imported; one undo step. Not while a take records.
    bool setSongLength (double lengthBeats);

    /// Gives the range a colour from guitarrero::sectionPalette(), cutting the sections at
    /// its ends as needed. One undo step.
    bool colourRange (std::uint32_t colour);

    /// The colour of the range when it is all one, or guitarrero::noColour.
    std::uint32_t rangeColour() const;

    // --- the reference take of the dry guitar -----------------------------------
    bool hasTake() const noexcept { return takeAvailable; }

    /// Arms recording the take: the guitar is written into it while the song
    /// plays, inside the take window, and the take is saved when the song stops
    /// or recording is turned off. Only in playback mode. Turned on while the
    /// song plays, it punches in at once (or at the range); see play() for
    /// starting from stopped.
    bool isTakeRecording() const noexcept { return takeArmed; }
    void setTakeRecording (bool shouldRecord);

    /// Where the take is being written: the range punched into, or the song
    /// from where recording started. Only meaningful while recording.
    guitarrero::BeatRange takeWindow() const noexcept { return recordWindow; }

    // --- takes recorded round a loop ------------------------------------------------

    /// With the loop on, a recording goes round the range into a take per pass
    /// instead of into the reference take. The passes that went all the way round
    /// are kept as a group of takes to choose from (added to the group already
    /// there for that very range), the newest playing across the range; the
    /// reference take has whatever is chosen in it. A recording over part of a
    /// group (or a loop over another stretch that overlaps one) settles that group
    /// first, as it sounds then.
    const guitarrero::SongTakes& takes() const noexcept { return songTakes; }

    /// A take's waveform, or null while it is still loading.
    std::shared_ptr<const guitarrero::TakePeaks> peaksOfTake (const std::string& file) const;

    /// The loop being recorded now, to draw its passes as they come; null when none is.
    std::shared_ptr<const guitarrero::LoopRecording> loopBeingRecorded() const noexcept { return loopTakes; }

    /// Plays a take of a group across a stretch of its range, and puts it into the
    /// reference take there now. Not while recording.
    bool chooseTake (int group, guitarrero::BeatRange stretch, int take);

    /// Whether any group of takes lies (even partly) in a stretch.
    bool hasTakesIn (guitarrero::BeatRange stretch) const;

    /// Settles the groups of takes that lie in a stretch as they sound now: the
    /// reference take keeps what they play, and the takes go, from memory and disk.
    /// Not while recording. Returns how many groups were settled.
    int commitTakes (guitarrero::BeatRange stretch);

    // --- bouncing -------------------------------------------------------------------

    /// What a bounce has in it: the song as Playback plays it, the reference take through
    /// the tones over the backing, or the guitar through its tones alone.
    enum class BounceKind { fullMix = 0, guitarOnly };

    /// Renders the current song offline, as the faders have it, into a WAV file in the
    /// library's bounces folder, on a thread of its own; the tones ring out after the end.
    /// Not while a take records or another bounce runs. Returns why it could not start,
    /// or an empty string. The screens hear when it ends with a change message.
    juce::String bounce (BounceKind kind);
    bool isBouncing() const noexcept { return bouncing; }
    void cancelBounce() noexcept { bounceCancelled.store (true); }

    /// How far along the bounce is, 0..1.
    float bounceProgress() const noexcept { return bounceDone.load(); }

    /// The file the last bounce wrote, or, when it wrote none, why: empty with neither.
    const juce::File& lastBounce() const noexcept { return bouncedFile; }
    const juce::String& lastBounceError() const noexcept { return bounceError; }

    /// Where bounces are written: beside the library, where sync leaves them alone.
    juce::File bounceFile (BounceKind kind) const;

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

    /// Launches the song a program change asks for; program 0 is ignored.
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

    // --- undo and save -------------------------------------------------------------------

    /// Edits to a song (its tones, faders, fades, levels, automation, the reference take
    /// and the takes round a loop) are steps that can be undone and redone, song by song.
    /// Not while a take records.
    bool canUndo() const noexcept { return ! takeArmed && ! history.undo.empty(); }
    bool canRedo() const noexcept { return ! takeArmed && ! history.redo.empty(); }
    bool undo();
    bool redo();

    /// Edits stay in memory until saved, song by song: another song can be chosen and
    /// the edits (and the steps to undo them) are there again on coming back.
    bool hasUnsavedChanges() const;

    /// Writes every edit not saved yet: every song's data and takes, the tones edited
    /// and the groups' levels. A take being recorded is saved once it is finished and
    /// saved again.
    void save();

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
    void loadBackingAndTake();
    void applyStemMix();
    void applyBackingLevel();
    void applyGuitarSource();
    void finishTake();
    void startTakeFrom (double beat);
    void setRecordWindow (guitarrero::BeatRange window);
    void rearmTake();
    void keepLoopTakes (const guitarrero::LoopRecording& loop);
    void commitGroup (int index);
    void commitGroupsOverlapping (guitarrero::BeatRange stretch, guitarrero::BeatRange keepingRange = {});
    bool renderGroup (int index);
    void saveTakeOf (const std::string& songId, std::shared_ptr<guitarrero::AudioClip> take);
    guitarrero::SongUserData loadJamData() const;
    int slotCount() const noexcept { return guitarrero::ToneRack::numSlots; }

    AudioHost& host;
    Library& lib;
    juce::PropertiesFile* props;

    std::string setlistId;
    int currentIndex = -1;
    guitarrero::Song importedSong;      // the current song as the library has it
    guitarrero::Song currentSong;       // and as the player laid it out: see layOutSong
    guitarrero::SongUserData currentData;

    /// Lays the current song out from its data's structure, keeping the range within it.
    void layOutSong();
    bool dataDirty = false;

    /// A song's state as an undo step keeps it. The reference take is never written in
    /// place once set (edits and recordings go into a copy), so steps share it.
    struct SongState
    {
        guitarrero::SongUserData data;
        std::shared_ptr<guitarrero::AudioClip> take;
        bool takeAvailable = false;     // with no take in memory: whether one is still to load
        guitarrero::SongTakes takes;
    };

    struct History
    {
        std::vector<SongState> undo, redo;
        std::string lastKey;            // what the last step was, to make one step of a fader's move
        juce::uint32 lastAt = 0;
    };

    /// What a song switched away from keeps until saved: its edits and their history.
    struct SongEdits
    {
        SongState state;
        History history;
        bool dataDirty = false, takeDirty = false, takesDirty = false;
        std::map<std::string, std::shared_ptr<const guitarrero::AudioClip>> clips;
        std::map<std::string, std::shared_ptr<const guitarrero::TakePeaks>> peaks;
        std::set<std::string> knownClips;

        bool dirty() const noexcept { return dataDirty || takeDirty || takesDirty; }
    };

    /// Every edit made within it is one step to undo.
    struct UndoStep
    {
        explicit UndoStep (Controller& c) : controller (c) { controller.checkpoint(); ++controller.stepDepth; }
        ~UndoStep() { --controller.stepDepth; }
        Controller& controller;
    };

    SongState currentState() const;
    void checkpoint (const std::string& key = {});
    void pushUndo (SongState before);
    void restoreState (SongState state);
    SongEdits takeCurrentEdits();
    void putCurrentEdits (SongEdits edits);
    void parkCurrentSong();
    bool unparkSong (const std::string& songId);
    void writeSong (const std::string& songId, SongEdits& edits);

    History history;
    int stepDepth = 0;
    SongState stateBeforeTake;
    std::map<std::string, SongEdits> parked;
    std::set<std::string> knownClips;   // the loop takes' files this song has on disk
    std::set<std::string> editedTones;

    // The groups' levels, as the current setlist keeps them; saved along with the song's data.
    float guitarLevel = 1.0f, backingLevel = 1.0f;
    bool levelsDirty = false;
    void loadLevels();
    void saveLevels();

    Mode currentMode = Mode::practice;
    float trim = 0.5f;
    std::string auditionId;
    int auditionSlot = 0;
    bool tuning = false;
    int slotBeforeTuning = 0;

    bool takeArmed = false, takeAvailable = false, takeDirty = false;
    bool stemsLoading = false;
    int loadGeneration = 0;
    guitarrero::BeatRange currentRange, recordWindow;
    double recordReach = 0.0;           // the furthest the playhead got while recording

    guitarrero::SongTakes songTakes;
    std::map<std::string, std::shared_ptr<const guitarrero::AudioClip>> takeClips;
    std::map<std::string, std::shared_ptr<const guitarrero::TakePeaks>> takeClipPeaks;
    std::shared_ptr<guitarrero::LoopRecording> loopTakes;
    bool takesDirty = false;
    bool loopOn = false;
    int ticksUntilFolderCheck = 0;
    bool wasPlaying = false;

    // One chain per tone and use ("0" for its first slot in a song, "1" for a
    // second slot with the same tone, "audition"), shared by every song.
    std::map<std::string, CachedChain> chains;
    double chainRate = 0.0;
    bool chainAssets = false;       // whether the chains were built with the amps' captures and the cabinets

    // One thread, so files are read and written in the order asked for: a song's take
    // is never read back before the save of it that was asked for first.
    juce::ThreadPool background { 1 };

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

    juce::CriticalSection launchLock;
    std::shared_ptr<const LaunchList> launchList;
    std::atomic<std::uint32_t> channelMask { 0 };
    std::atomic<double> launchDelay { 0.0 };
    std::atomic<int> launchedIndex { -1 }, lastChannel { 0 }, lastProgram { -1 };

    bool bouncing = false;
    juce::File bouncedFile;
    juce::String bounceError;
    std::atomic<float> bounceDone { 0.0f };
    std::atomic<bool> bounceCancelled { false };

    // Last, so it is the first to go: a bounce still running is stopped and waited for
    // while everything it reads is still there.
    juce::ThreadPool bouncer { 1 };

    JUCE_DECLARE_WEAK_REFERENCEABLE (Controller)
};
