#pragma once

#include <juce_events/juce_events.h>

#include <set>

#include "guitarrero/ChainCache.h"
#include "guitarrero/MidiRemote.h"

#include "AudioHost.h"
#include "SongDocument.h"

/// The tones: which the current song has in its slots and which is live, the library's
/// tones as they are edited and auditioned, the pedalboards, the mod strip, and the
/// chains every tone plays through.
///
/// Edits to a slot are edits to the song, steps to undo. Edits to a tone are edits to the
/// library, heard at once wherever the tone plays and written to disk with the next save.
///
/// Used from the message thread. Tells the screens when something changed through screens.
class Tones final
{
public:
    Tones (Library& libraryToUse, AudioHost& audioHost, guitarrero::MidiRemote& midiRemote,
           SongDocument& document, juce::ChangeBroadcaster& screensToTell);

    /// The chains a song plays through changed: the current song is to be put in the
    /// session again and, with everySong, so is every song a program change can launch.
    std::function<void (bool everySong)> onChainsChanged;

    /// The library gained a tone or a board, or lost a board.
    std::function<void()> onLibraryEdited;

    const Library& library() const noexcept { return lib; }
    const SongDocument& document() const noexcept { return doc; }

    // --- the song's slots --------------------------------------------------------------------
    int liveSlot() const noexcept;

    /// Plays a slot's tone, or with ToneRack::noSlot none. Ends tuning.
    void selectSlot (int slot);

    /// The tone in a slot of the current song, or nullptr for an empty slot.
    const guitarrero::Tone* slotTone (int slot) const { return doc.slotTone (slot); }
    void assignTone (int slot, const std::string& toneId);

    /// Moves a slot's tone to another slot, with its level, automation and the switches that
    /// go to it; a tone already there takes the other's place. The tone that was playing keeps playing.
    bool moveSlot (int from, int to);

    /// Puts a copy of a slot's tone, made in the library under a name of its own, in another
    /// slot, replacing what was there.
    bool duplicateSlot (int from, int to);

    /// Takes a slot's tone out of the song, with its level, colour and automation; the tone
    /// stays in the library. The bars the song played it in are silent from now on, at once
    /// if the song is playing one.
    bool removeSlot (int slot);

    /// The running chain of a slot, or nullptr for an empty slot.
    std::shared_ptr<guitarrero::Chain> slotChain (int slot) const;

    /// Where a control of a slot stands right now, automation included. The key is
    /// "blockId.paramId", or "blockId.on" for a block's switch.
    float controlValue (int slot, const std::string& key) const;

    /// The player moved a control of a slot: it edits the tone itself, for every song that uses it.
    void moveControl (int slot, const std::string& key, float value);

    // --- the library's tones -----------------------------------------------------------------

    /// Changes a tone of the library: a control, or its chain (blocks added, removed, moved,
    /// given another variant).
    void editTone (const std::string& toneId, const std::function<void (guitarrero::Tone&)>& edit);
    void deleteTone (const std::string& toneId);

    /// While a tone is auditioned it replaces the live slot's sound until endAudition(),
    /// without touching the song.
    void auditionTone (const std::string& toneId);
    void endAudition();
    const std::string& auditionedTone() const noexcept { return auditionId; }

    /// The chain an auditioned tone is playing through.
    std::shared_ptr<guitarrero::Chain> auditionChain() const;

    bool hasUnsavedEdits() const noexcept { return ! editedTones.empty(); }
    void saveEdits();

    /// Reads the library from disk again, keeping the tones edited here and not saved yet as
    /// they were edited.
    void rescanLibrary();

    // --- pedalboards -----------------------------------------------------------------------------

    /// Saves the current song's tones and their levels as a board. Returns its id.
    std::string saveBoard (const juce::String& name);

    /// Puts a board's tones in the current song's slots.
    void loadBoard (const std::string& boardId);
    void deleteBoard (const std::string& boardId);

    // --- the mod strip ---------------------------------------------------------------------------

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

    // --- tuning ------------------------------------------------------------------------------------

    /// While tuning the guitar is silent, as a tuner pedal would make it; the live tone
    /// returns when tuning ends.
    void setTuning (bool shouldTune);
    bool isTuning() const noexcept { return tuning; }

    // --- chains ------------------------------------------------------------------------------------

    /// A song made ready to play, through chains of its tones.
    std::shared_ptr<const guitarrero::PreparedSong> prepare (const guitarrero::Song& song, const guitarrero::SongUserData& data);

    /// The current song went into the session: an auditioned tone keeps the slot it borrowed,
    /// and the mod strip and the pedal follow the slots' tones.
    void songPushed();
    void refreshModTargets();

    /// Another song is loaded: the audition ends without giving the slot back.
    void forgetAudition() noexcept { auditionId.clear(); }

    /// Whether the chains were built for another sample rate, or before the amps' captures
    /// and cabinets could load.
    bool chainsAreStale() const;
    void forgetChains() { chains.clear(); }

private:
    std::shared_ptr<guitarrero::Chain> chainFor (const guitarrero::Tone& tone, const std::string& use);
    guitarrero::ChainCache::Target chainTarget() const;
    void changed() { screens.sendChangeMessage(); }

    Library& lib;
    AudioHost& host;
    guitarrero::MidiRemote& remote;
    SongDocument& doc;
    juce::ChangeBroadcaster& screens;

    guitarrero::ChainCache chains;
    std::set<std::string> editedTones;
    std::string auditionId;
    int auditionSlot = 0;
    bool tuning = false;
    int slotBeforeTuning = 0;
};
