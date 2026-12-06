#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "Song.h"
#include "SongGrid.h"
#include "Tone.h"

namespace guitarrero
{

/// Everything the app adds to an imported song (songs/<id>/user.json): which
/// tones it uses, when they switch, parameter automation, the guitar's volume,
/// the practice mix, the colours of the mixer's faders and the program change
/// that launches it. See docs/library-format.md.
///
/// Automation written before tones became chains named controls differently
/// ("delayMix"); it is converted to keys ("delay.mix") when read.

constexpr int maxSongSlots = 4;

/// What a switch names for a stretch with no tone at all: from there the guitar is
/// not heard, while whatever the tone before it left ringing rings out.
constexpr int silentSlot = -1;

struct SlotAssignment
{
    std::string tone;      // id of a tone in the library; empty for an unused slot
    float fader = 1.0f;    // linear mix level, not automatable
    std::uint32_t colour = noColour;   // of its fader in the mixer, when the player chose one
};

/// From this beat on, this slot is live (silentSlot: none is, and the guitar is silent).
struct ToneSwitch
{
    double beat = 0.0;
    int slot = 0;
};

struct AutomationPoint
{
    double beat = 0.0;
    float value = 0.0f;    // normalised 0..1
};

/// The automation of one parameter of one slot.
struct AutomationLane
{
    int slot = 0;
    std::string param;     // the control's key: "blockId.paramId", or "blockId.on" for a block's switch
    std::vector<AutomationPoint> points;
};

/// The guitar's volume is a pedal after every tone, before the guitars' group
/// fader: a lane of its own, the same whichever tone is playing, that leaves
/// every fader where the player put it. Its points are pedal positions, 0 silent
/// and 1 full; before its first point the guitar is at full volume.
constexpr float fullVolume = 1.0f;

/// The gain of a volume pedal position: silent at 0, unity at 1, -12 dB halfway,
/// so a straight fade sounds even rather than all at one end.
constexpr float volumeGain (float position) noexcept
{
    return position <= 0.0f ? 0.0f : position >= 1.0f ? 1.0f : position * position;
}

struct StemMix
{
    float gain = 1.0f;
    bool mute = false;
    std::uint32_t colour = noColour;   // of its fader, when the player chose one over the song's own
};

/// The song laid out here rather than as it was imported: how long it is and its
/// sections, coloured as the player coloured them. Bars added at its end belong to
/// the last section.
struct SongStructure
{
    double lengthBeats = 0.0;
    std::vector<Section> sections;   // sorted, never empty, the first at beat 0
};

struct SongUserData
{
    int programChange = 0;                       // the player's own, 1..127, or 0 for none
    std::vector<SlotAssignment> slots;           // at most maxSongSlots
    std::uint32_t guitarColour = noColour;       // of the guitars' group fader, when the player chose one
    std::uint32_t backingColour = noColour;      // of the backing's group fader, when the player chose one
    std::vector<ToneSwitch> switches;            // sorted by beat
    std::vector<AutomationLane> lanes;
    std::vector<AutomationPoint> volume;         // the guitar's volume pedal; empty for full throughout
    std::map<std::string, StemMix> stems;        // keyed by stem file
    StemMix click { 1.0f, true };                // the metronome's fader, the first of the backing; silent until unmuted
    std::map<double, std::string> sectionNames;  // the player's names for sections, keyed by their beat
    std::optional<SongStructure> structure;      // in place of the imported song's length and sections
    std::string extra;                           // unknown keys, kept for writing back

    /// The lane of a slot's parameter, or nullptr when it is not automated.
    AutomationLane* findLane (int slot, const std::string& param) noexcept;
    const AutomationLane* findLane (int slot, const std::string& param) const noexcept;

    /// The mix of a stem; the default when nothing was saved for it.
    StemMix stemMix (const std::string& file) const;
};

bool parseSongUserData (const std::string& json, SongUserData& data, std::string* errorMessage = nullptr);
std::string toJson (const SongUserData& data);

/// The program change a song has of its own: the one the player gave it, or
/// else the one it was imported with; 0 when it has neither and so answers to
/// its place in the setlist.
int programChangeOf (const Song& song, const SongUserData& data) noexcept;

/// A section's name: the player's, when they gave it one, or else the one it was imported with.
std::string sectionNameOf (const Song& song, const SongUserData& data, int index);

/// Gives a section the player's name; an empty name, or the imported one, goes back to the imported one.
void renameSection (const Song& song, SongUserData& data, int index, const std::string& name);

// --- Laying the song out ----------------------------------------------------------

/// The colours a stretch of a song can be given: the 27 Bitwig gives markers and
/// tracks, which GroupCtl lights the Launchpad with, in the order Bitwig's picker
/// lays them out, three rows of nine.
const std::vector<std::uint32_t>& sectionPalette();

/// The song's structure: the player's, or else the one it was imported with.
SongStructure structureOf (const Song& song, const SongUserData& data);

/// The song as the player laid it out: its length and sections from data's structure, when it has one.
Song withStructure (Song song, const SongUserData& data);

/// Gives a stretch a colour. A section cut by its start or end goes on either side
/// with its own name, and only its colour changes inside the stretch; a cut that
/// leaves the same section on both sides is healed.
void colourStretch (SongStructure& structure, BeatRange range, std::uint32_t colour);

/// Makes the song longer, its last section going on, or shorter, the sections
/// that start past the new end going. Never shorter than a beat.
void setLength (SongStructure& structure, double lengthBeats);

// --- Reading automation -------------------------------------------------------

/// The slot that is live at a beat: that of the last switch at or before it,
/// or slot 0 before the first switch. silentSlot where the song leaves the guitar silent.
int slotAt (const std::vector<ToneSwitch>& switches, double beat) noexcept;

/// The beat of the first switch after a beat, or a negative number when there is none.
double nextSwitchAfter (const std::vector<ToneSwitch>& switches, double beat) noexcept;

/// The slots that are live at some point of a stretch, in the order they come,
/// each once (a slot left and come back to is listed once, where it first comes).
std::vector<int> slotsIn (const std::vector<ToneSwitch>& switches, BeatRange range);

/// The value of a lane at a beat. Before the first point the tone's own value
/// (base) applies; between points the value glides, or steps for a switch-type
/// parameter; after the last point it holds.
float valueAt (const std::vector<AutomationPoint>& points, double beat, float base, bool isSwitch) noexcept;

// --- Editing automation ---------------------------------------------------------

/// The nearest multiple of grid, or the beat unchanged when grid is not positive.
double quantizeBeat (double beat, double grid) noexcept;

/// Sorts switches, keeps the last of those on the same beat and drops the ones
/// that would not change the live slot.
void tidy (std::vector<ToneSwitch>& switches);

/// Sorts points and keeps at most two on the same beat (the value arriving and
/// the value leaving, which is how a lane jumps).
void tidy (std::vector<AutomationPoint>& points);

/// Replaces what happens inside range with a performance. slotAtStart is the
/// slot that was live when the pass began. After range.end the song carries on
/// exactly as it did before the pass.
std::vector<ToneSwitch> commitSwitchPass (const std::vector<ToneSwitch>& existing, BeatRange range,
                                          int slotAtStart, const std::vector<ToneSwitch>& performed);

/// Gives a whole stretch to one slot, or with silentSlot to none, leaving the guitar
/// silent there: whatever switched inside it is gone, and after range.end the song
/// carries on as it did before.
std::vector<ToneSwitch> giveStretchTo (const std::vector<ToneSwitch>& existing, BeatRange range, int slot);

// --- Rearranging slots -----------------------------------------------------------

/// Swaps two slots and everything that belongs to them: tone, fader, colour,
/// automation, and where the song switches to them. The song sounds as before;
/// its tones just sit in other slots. Swapping with an empty slot moves a tone.
void swapSlots (SongUserData& data, int a, int b);

/// Takes a slot's tone out of the song with everything that belongs to it: its fader,
/// colour and automation. Where the song switched to it the guitar is silent from now
/// on; the other tones keep their slots and their stretches.
void clearSlot (SongUserData& data, int slot);

/// Puts a copy of a slot in another, under a tone of its own (toneId): its
/// fader, colour and automation come along. Whatever the other slot had is
/// replaced; where the song switches stays as it was.
void copySlot (SongUserData& data, int from, int to, const std::string& toneId);

/// Draws the guitar's volume across a stretch as a straight line, from one pedal
/// position at range.start to another at range.end: a fade in from 0 to 1, a fade
/// out from 1 to 0, or full throughout from 1 to 1. Before and after the stretch
/// the volume does as it did. Points that change nothing are dropped, so a lane
/// left at full everywhere is empty.
std::vector<AutomationPoint> fadeStretch (const std::vector<AutomationPoint>& existing, BeatRange range, float from, float to);

/// Copies what the song does across a stretch onto another of the same length
/// that starts at beat `to`: which tone plays, every automation lane and the
/// guitar's volume. What the other stretch had is replaced; before and after it
/// the song does as it did. The two may overlap. baseOf gives a lane's value
/// where it has no points, which is its tone's own setting.
void copyStretch (SongUserData& data, BeatRange from, double to,
                  const std::function<float (const AutomationLane&)>& baseOf);

/// Whether the guitar's volume already goes in a straight line across a stretch,
/// from one position at its start to another at its end.
bool fadesAcross (const std::vector<AutomationPoint>& points, BeatRange range, float from, float to) noexcept;

/// Replaces the stretch of a lane inside range with performed points. After
/// range.end the lane returns to the value it had there before the pass.
std::vector<AutomationPoint> commitLanePass (const std::vector<AutomationPoint>& existing, BeatRange range,
                                             const std::vector<AutomationPoint>& performed, float base, bool isSwitch);

// --- Drawing automation ---------------------------------------------------------

/// The value a lane arrives at a beat with: where it jumps on the beat, the value
/// before the jump. base before the first point. A stepped lane holds each point's
/// value up to the next.
float valueArrivingAt (const std::vector<AutomationPoint>& points, double beat, float base, bool stepped) noexcept;

/// Puts a drawn line in place of a stretch of a lane: from range.start the lane
/// follows the drawn points (holding the first from the start of the stretch and
/// the last to its end), and at range.end it goes back to what it did there before.
/// What leads up to the stretch arrives as it did. Points that change nothing are
/// dropped, so a lane drawn back to the tone's own value everywhere is left empty.
std::vector<AutomationPoint> writeStretch (const std::vector<AutomationPoint>& existing, BeatRange range,
                                          std::vector<AutomationPoint> drawn, float base, bool stepped);

/// A stretch of a lane put back to what it arrived with: the value it had coming
/// into range.start is held across it, and after it the lane does as it did.
std::vector<AutomationPoint> resetStretch (const std::vector<AutomationPoint>& existing, BeatRange range,
                                          float base, bool stepped);

/// What a finger drew across a lane, as the stretch it covers and the points that
/// go there (see writeStretch).
struct DrawnStretch
{
    BeatRange stretch;
    std::vector<AutomationPoint> points;
};

/// Turns a stroke, the (beat, value) positions a finger went through in the order it
/// went, into points on a grid of cells starting at within.start: each cell the stroke
/// touched takes the last value it had there, cells it skipped over take a value on
/// the way between their neighbours, and the stretch runs from the first cell touched
/// to the end of the last. Cells glide from one to the next. With steps (2 for an
/// on/off switch, more for a control that is one of a few choices) each value is the
/// nearest choice and the lane steps from one to the next. With no grid the stroke is
/// followed closely, with as few points as keep within a hundredth of it.
DrawnStretch drawnStretch (const std::vector<AutomationPoint>& stroke, BeatRange within, double grid, int steps);

/// Adds a point on a lane where it already passes at a beat, so the lane sounds the
/// same, along with points at the edges of keep, so that moving the new point later
/// changes nothing outside keep. Returns the index of the point at the beat.
int addPoint (std::vector<AutomationPoint>& points, double beat, float base, bool stepped, BeatRange keep);

/// Moves a point to another beat and value, not past the points either side of it.
void movePoint (std::vector<AutomationPoint>& points, int index, double beat, float value);

/// Moves the two ends of the segment that starts at a point up or down together.
void shiftSegment (std::vector<AutomationPoint>& points, int index, float delta);

/// Whether a lane moves anywhere in a stretch, a jump at its start included.
bool movesWithin (const std::vector<AutomationPoint>& points, BeatRange range, float base, bool stepped) noexcept;

} // namespace guitarrero
