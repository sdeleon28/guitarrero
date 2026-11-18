#pragma once

#include <functional>
#include <map>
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

/// Whether the guitar's volume already goes in a straight line across a stretch,
/// from one position at its start to another at its end.
bool fadesAcross (const std::vector<AutomationPoint>& points, BeatRange range, float from, float to) noexcept;

/// Replaces the stretch of a lane inside range with performed points. After
/// range.end the lane returns to the value it had there before the pass.
std::vector<AutomationPoint> commitLanePass (const std::vector<AutomationPoint>& existing, BeatRange range,
                                             const std::vector<AutomationPoint>& performed, float base, bool isSwitch);

// --- Recording --------------------------------------------------------------------

/// Captures tone switches and control moves while a song plays and merges them
/// into the song when the pass ends. Used from the interface thread only.
///
/// A pass ends when playback stops or jumps (a seek or a loop coming round), so
/// a pass always covers one continuous stretch of the song. Tone switches are
/// written over the whole stretch; a control is only written from the moment
/// it is first touched, so controls left alone keep their automation.
class AutomationRecorder
{
public:
    /// Grid that recorded tone switches snap to, in beats. 0 records them where they fall.
    void setGrid (double beats) noexcept { grid = beats; }
    double getGrid() const noexcept { return grid; }

    /// Begins a pass at a beat, with the given slot live.
    void start (double beat, int liveSlot);
    bool isRecording() const noexcept { return recording; }

    /// Feed with the playhead regularly. Returns false once the pass has ended
    /// (playback stopped or jumped); call finish() then.
    bool tick (double beat, bool playing) noexcept;

    /// The player switched tone.
    void switchedTo (int slot, double beat);

    /// The player moved a control of a slot, named by its key.
    void paramMoved (int slot, const std::string& key, float value, double beat);

    /// Whether a control has been touched in this pass (the engine then follows
    /// the player's hand rather than the lane).
    bool isTouched (int slot, const std::string& key) const noexcept;

    /// Ends the pass and merges it into the song. baseValue gives a tone's own
    /// value for a control. Returns true when the song changed.
    bool finish (SongUserData& data, const std::function<float (int slot, const std::string& key)>& baseValue);

    /// Ends the pass and throws it away.
    void cancel() noexcept;

private:
    struct Touched
    {
        int slot = 0;
        std::string key;
        double firstBeat = 0.0;
        std::vector<AutomationPoint> points;
    };

    double grid = 1.0;
    bool recording = false;
    double startBeat = 0.0, lastBeat = 0.0;
    int slotAtStart = 0;
    std::vector<ToneSwitch> performedSwitches;
    std::vector<Touched> touched;
};

} // namespace guitarrero
