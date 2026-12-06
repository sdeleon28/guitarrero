#pragma once

#include <juce_data_structures/juce_data_structures.h>

#include "SongDocument.h"

/// The faders: each slot's tone, the click and each of the backing's stems, and on top of them the
/// tones and the backing as groups.
///
/// A slot's and a stem's level belong to the song, as steps to undo. The groups' levels
/// belong to the setlist (to the app with no setlist chosen), so a tone at a level sounds
/// the same in every song of the set; they are saved along with the songs' edits.
///
/// Used from the message thread.
class Mixer final
{
public:
    Mixer (Library& libraryToUse, juce::PropertiesFile* settingsFile, guitarrero::Session& sessionToUse, SongDocument& document);

    // --- the song's channels ---------------------------------------------------------------
    float slotFader (int slot) const;

    /// Straight to the rack for a smooth move; one move of the fader is one step to undo.
    void setSlotFader (int slot, float gain);

    guitarrero::StemMix stemMix (int stemIndex) const;
    void setStemMix (int stemIndex, guitarrero::StemMix mix);

    /// The colour of a stem's fader: the player's choice, else the one the song came with,
    /// else guitarrero::noColour.
    std::uint32_t stemColour (int stemIndex) const;

    /// The metronome's fader, the first of the backing: under the backing's group fader,
    /// so it is not heard live either. A song's click is silent until unmuted.
    guitarrero::StemMix clickMix() const { return doc.data().click; }
    void setClickMix (guitarrero::StemMix mix);

    /// Gives the stems playing the song's levels.
    void applyStemMix();

    // --- the groups ---------------------------------------------------------------------------

    /// The level of the tones as a group, on top of each slot's own: what goes out to the
    /// front of house, the master in live mode.
    float guitarFader() const noexcept { return guitarLevel; }
    void setGuitarFader (float gain);

    /// The level of the backing's stems as a group, on top of each stem's own.
    float backingFader() const noexcept { return backingLevel; }
    void setBackingFader (float gain);

    /// Live sends out the guitar alone, whatever the backing's fader says.
    void setBackingHeard (bool heard);

    // --- the master ---------------------------------------------------------------------------

    /// The level of everything that goes out, on top of the groups: unity leaves the output
    /// as it was, and it goes down to silence or up to +12 dB. It belongs to the device, as
    /// the room it plays in does, not to a setlist.
    float masterFader() const noexcept { return masterLevel; }
    void setMasterFader (float gain);

    /// Takes up the groups' levels a setlist keeps (empty for none).
    void loadLevels (const std::string& setlistId);

    /// Writes the groups' levels into the setlist they belong to, when they changed.
    /// Returns whether a setlist was written, which syncs.
    bool saveLevels (const std::string& setlistId);
    bool levelsUnsaved() const noexcept { return levelsDirty; }

private:
    void applyBackingLevel();

    Library& lib;
    juce::PropertiesFile* props;
    guitarrero::Session& session;
    SongDocument& doc;

    float guitarLevel = 1.0f, backingLevel = 1.0f, masterLevel = 1.0f;
    bool levelsDirty = false, backingHeard = true;
};
