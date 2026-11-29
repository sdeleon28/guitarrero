#pragma once

#include <juce_events/juce_events.h>

#include "guitarrero/SongLanes.h"

#include "Playhead.h"

/// Edits the current song over stretches of it: which tone plays where, the guitar's volume,
/// the automation lanes, the song's length and colours, copies of the range, the reference
/// take and the takes recorded round a loop. Each edit is a step that can be undone.
///
/// Used from the message thread. Tells the screens when something changed through screens.
class Arranger final
{
public:
    Arranger (AudioHost& audioHost, SongDocument& document, Playhead& playheadToUse, juce::ChangeBroadcaster& screensToTell);

    /// The song it arranges.
    const SongDocument& document() const noexcept { return doc; }

    // --- the range -------------------------------------------------------------------------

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

    /// Takes every tone switch, control lane and guitar volume change out of the song.
    void clearAutomation();

    // --- drawing lanes ---------------------------------------------------------------

    /// A lane of the song: a control of a slot's tone ("blockId.paramId", or "blockId.on"),
    /// or with volumeSlot the guitar's volume pedal.
    using Lane = guitarrero::LaneRef;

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

    // --- the reference take and the takes round a loop ---------------------------------

    /// Whether the song has a reference take of the dry guitar, loaded or still to load.
    bool hasTake() const noexcept { return doc.edits().takeAvailable; }

    /// With the loop on, a recording goes round the range into a take per pass
    /// instead of into the reference take. The passes that went all the way round
    /// are kept as a group of takes to choose from (added to the group already
    /// there for that very range), the newest playing across the range; the
    /// reference take has whatever is chosen in it. A recording over part of a
    /// group (or a loop over another stretch that overlaps one) settles that group
    /// first, as it sounds then.
    const guitarrero::SongTakes& takes() const noexcept { return doc.edits().takes; }

    /// A take's waveform, or null while it is still loading.
    std::shared_ptr<const guitarrero::TakePeaks> peaksOfTake (const std::string& file) const;

    /// Plays a take of a group across a stretch of its range, and puts it into the
    /// reference take there now. Not while recording.
    bool chooseTake (int group, guitarrero::BeatRange stretch, int take);

    /// Whether any group of takes lies (even partly) in a stretch.
    bool hasTakesIn (guitarrero::BeatRange stretch) const;

    /// Settles the groups of takes that lie in a stretch as they sound now: the
    /// reference take keeps what they play, and the takes go, from memory and disk.
    /// Not while recording. Returns how many groups were settled.
    int commitTakes (guitarrero::BeatRange stretch);

private:
    guitarrero::SongLanes lanes() const;
    bool renderGroup (int index);
    void changed() { screens.sendChangeMessage(); }

    AudioHost& host;
    SongDocument& doc;
    Playhead& head;
    juce::ChangeBroadcaster& screens;
};
