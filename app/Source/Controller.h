#pragma once

#include <juce_data_structures/juce_data_structures.h>
#include <juce_events/juce_events.h>

#include <set>

#include "guitarrero/ChainCache.h"
#include "guitarrero/EditHistory.h"
#include "guitarrero/MidiRemote.h"
#include "guitarrero/SongEdits.h"
#include "guitarrero/SongLanes.h"
#include "guitarrero/TakeRecorder.h"

#include "AudioHost.h"
#include "Bouncer.h"
#include "RigSettings.h"
#include "Library.h"
#include "Arranger.h"
#include "Mixer.h"
#include "Playhead.h"
#include "SongDocument.h"
#include "SongStore.h"
#include "Tones.h"

/// What the app is doing: which setlist and song are current and in which mode they
/// play, kept in step with the audio session, the library on disk and the saved
/// settings. The work on the current song is done by its parts, which the screens
/// reach through it: the playhead, the arranger, the tones and the mixer. It sends a
/// change message whenever something other than the playhead changes.
///
/// Used from the message thread, except handleLaunchNote() and handleController().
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
    /// brings the song list, the list of launching notes and the screens up to date.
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

    /// The current song and the player's edits of it; an edit made through it updates what is playing.
    SongDocument& document() noexcept { return doc; }
    bool hasSong() const noexcept { return doc.hasSong(); }
    const guitarrero::Song& song() const noexcept { return doc.song(); }
    const guitarrero::SongUserData& songData() const noexcept { return doc.data(); }

    /// The note that launches a song of the current list: its own number
    /// (the player's, or else the one it was imported with), or its position;
    /// 0 when another song has claimed its position's number.
    int programFor (int indexInList) const;

    // --- the transport, the range and recording ----------------------------------------

    /// Where the song is played from: the transport, the range and the loop round it, and
    /// recording the reference take.
    Playhead& playhead() noexcept { return head; }

    // --- edits over stretches of the song ------------------------------------------------

    /// What the song does over its stretches: tones given to the range, fades and levels,
    /// the lanes, its length and colours, copies of the range, and the takes.
    Arranger& arranger() noexcept { return arrange; }

    // --- tones -------------------------------------------------------------------

    /// The song's slots, the library's tones as they are edited and auditioned, the
    /// pedalboards, the mod strip and tuning.
    Tones& tones() noexcept { return desk; }

    /// The faders of the song's tones and stems, and of the tones and the backing as groups.
    Mixer& mixer() noexcept { return faders; }

    /// A MIDI controller moved: the expression pedal moves the live tone's mod
    /// control. Called on the MIDI thread.
    void handleController (int channel, int controller, int value);

    // --- bouncing -------------------------------------------------------------------

    /// What a bounce has in it: the song as Playback plays it, the reference take through
    /// the tones over the backing, or the guitar through its tones alone.
    enum class BounceKind { fullMix = 0, guitarOnly };

    /// Renders the current song offline, as the faders have it, into a WAV file in the
    /// library's bounces folder, on a thread of its own; the tones ring out after the end.
    /// Not while a take records or another bounce runs. Returns why it could not start,
    /// or an empty string. The screens hear when it ends with a change message.
    juce::String bounce (BounceKind kind);
    bool isBouncing() const noexcept { return bouncer.isRunning(); }
    void cancelBounce() noexcept { bouncer.cancel(); }

    /// How far along the bounce is, 0..1.
    float bounceProgress() const noexcept { return bouncer.progress(); }

    /// The file the last bounce wrote, or, when it wrote none, why: empty with neither.
    const juce::File& lastBounce() const noexcept { return bouncer.lastFile(); }
    const juce::String& lastBounceError() const noexcept { return bouncer.lastError(); }

    /// Where bounces are written: beside the library, where sync leaves them alone.
    juce::File bounceFile (BounceKind kind) const;

    // --- backing ----------------------------------------------------------------
    Mode mode() const noexcept { return currentMode; }
    void setMode (Mode newMode);
    bool areStemsLoading() const noexcept { return stemsLoading; }

    // --- launching notes ------------------------------------------------------------

    /// Launches the song whose number a note-on is; note 0 is ignored. A song launched
    /// this way puts the app in live mode, so its backing never reaches the PA.
    /// Called on the MIDI thread; does no file access and waits for nothing.
    void handleLaunchNote (int channel, int note);

    /// How many songs notes have launched, counted once the interface has caught up with
    /// each, so the screens can flash its name while it counts in.
    int launchCount() const noexcept { return launches; }

    /// The beat the last song a note launched started from: negative while it counts in.
    double launchBeat() const noexcept { return remote.lastLaunchBeat(); }

    // --- the rig ----------------------------------------------------------------------

    /// The audio interface, MIDI and tuner settings, which belong to no song.
    RigSettings& rigSettings() noexcept { return rig; }

    /// Applies the saved device settings once the audio device is running, and builds the
    /// tones again for its sample rate and with the amps' captures and cabinets.
    void audioStarted();

    juce::PropertiesFile* settings() noexcept { return props; }

    // --- undo and save -------------------------------------------------------------------

    /// Edits to a song (its tones, faders, fades, levels, automation, the reference take
    /// and the takes round a loop) are steps that can be undone and redone, song by song.
    /// Not while a take records.
    bool canUndo() const noexcept { return ! head.isTakeRecording() && doc.edits().history.canUndo(); }
    bool canRedo() const noexcept { return ! head.isTakeRecording() && doc.edits().history.canRedo(); }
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
    void timerCallback() override;
    void handleAsyncUpdate() override;

    void loadSong (const guitarrero::Song* songToLoad, bool alreadyInSession);

    /// Lays the current song out from its data's structure, keeping the range within it.
    void layOutSong();
    void pushSongToSession (bool reload);
    void restoreState (guitarrero::SongState state);
    void rebuildLaunchList();
    void loadBackingAndTake();
    void applyGuitarSource();
    void saveLevels();

    AudioHost& host;
    Library& lib;
    juce::PropertiesFile* props;

    std::string setlistId;
    int currentIndex = -1;
    Mode currentMode = Mode::practice;
    bool stemsLoading = false;
    int loadGeneration = 0;
    int ticksUntilFolderCheck = 0;

    // What songs were saved with, the edits of songs switched away from, and the file work.
    SongStore store { lib, props };

    // The current song and the player's edits of it, with the steps to undo them, and its parts.
    SongDocument doc { lib, host.session() };
    Playhead head { host, doc, *this };
    Arranger arrange { host, doc, head, *this };
    Mixer faders { lib, props, host.session(), doc };

    // Launching notes and the expression pedal, on the MIDI thread.
    guitarrero::MidiRemote remote { host.session() };
    std::atomic<int> launchedIndex { -1 };      // a song a note launched, for the interface to catch up with
    int launches = 0;
    RigSettings rig { host, remote, props };
    Tones desk { lib, host, remote, doc, *this };

    // Last, so it is the first to go: a bounce still running is stopped and waited for
    // while everything it reads is still there.
    Bouncer bouncer { lib, host.resources() };
};
