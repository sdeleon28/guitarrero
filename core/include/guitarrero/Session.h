#pragma once

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "AudioClip.h"
#include "RtShared.h"
#include "Song.h"
#include "SongData.h"
#include "StemPlayer.h"
#include "ToneRack.h"
#include "Transport.h"

namespace guitarrero
{

/// A song's automation with every key already looked up in the song's chains, for the audio thread.
struct CompiledAutomation
{
    struct Lane
    {
        int slot = 0;
        int block = 0, param = 0;           // within the slot's chain; param is Chain::switchIndex for an on/off lane
        bool isSwitch = false;
        float base = 0.0f;                  // the tone's own value, used before the lane's first point
        std::vector<AutomationPoint> points;
    };

    std::vector<ToneSwitch> switches;
    std::vector<Lane> lanes;
    std::vector<AutomationPoint> volume;    // the guitar's volume pedal, positions 0..1
};

/// A song with everything built, so that launching it needs no file access or
/// lookups and can be done straight from a MIDI callback.
struct PreparedSong
{
    std::string id;
    double bpm = 120.0, beatsPerBar = 4.0, lengthBeats = 0.0;
    std::array<std::shared_ptr<Chain>, (size_t) ToneRack::numSlots> chains;     // null for an empty slot
    std::array<float, (size_t) ToneRack::numSlots> faders {};
    std::shared_ptr<const CompiledAutomation> automation;

    /// The slot that should be live when the song is loaded.
    int openingSlot() const noexcept;
};

/// Looks a tone up by id in the library; returns nullptr when it is not there.
using ToneLookup = std::function<const Tone* (const std::string& id)>;

/// Supplies the chain for a tone in a slot. The app keeps chains between songs
/// so that a tone used by several songs is only built once.
using ChainSource = std::function<std::shared_ptr<Chain> (const Tone& tone, int slot)>;

/// A chain source that builds a new chain every time.
ChainSource freshChains (const Resources& resources, double sampleRate);

/// Resolves a song against the tone library. A slot whose tone is missing is left empty.
std::shared_ptr<const PreparedSong> prepareSong (const Song& song, const SongUserData& data,
                                                 const ToneLookup& findTone, const ChainSource& chainFor);

/// The whole audio side of the app: the guitar through the song's tones,
/// following the song's automation and its guitar volume, over its backing
/// stems. The guitar volume is only followed while the song plays; stopped,
/// the guitar is at full volume.
///
/// Control methods may be called from any thread; process() is real-time safe.
class Session
{
public:
    enum class GuitarSource : int { live = 0, take };

    ToneRack& rack() noexcept { return toneRack; }
    Transport& transport() noexcept { return playhead; }
    StemPlayer& stems() noexcept { return backing; }

    /// Not real-time safe. Must be called before process() and whenever the device changes.
    void prepare (double sampleRate, int maxBlockSize);

    // --- songs, any thread -------------------------------------------------

    /// Makes a song current: its timing, tones, faders and automation. Playback
    /// stops at the start of the song with its opening tone live. The backing
    /// stems and the guitar take of the previous song are dropped.
    void loadSong (std::shared_ptr<const PreparedSong> song);

    /// Takes up an edited version of the current song without touching
    /// playback: slots whose chain changed get the new one, and the new
    /// automation is followed.
    void replaceSong (std::shared_ptr<const PreparedSong> song);

    /// The song that was loaded last.
    std::shared_ptr<const PreparedSong> song() const noexcept { return sharedSong.get(); }

    // --- performing, any thread ------------------------------------------

    /// Makes a tone live by hand. It stays until the song's next recorded switch.
    void selectSlot (int slot) noexcept { toneRack.selectSlot (slot); }

    /// Whether recorded tone switches are followed. Off while a pass is being
    /// recorded, when the player's own switching is what counts.
    void setSwitchPlayback (bool shouldFollow) noexcept { followSwitches.store (shouldFollow, std::memory_order_relaxed); }

    /// Lets automation move every control again after a recording pass held some.
    void releaseAllControls();

    // --- the kill switch, any thread -----------------------------------------

    /// Silences the tones, whatever is feeding them, within a few milliseconds.
    /// The backing plays on: it cannot feed back or bring in noise.
    void setGuitarMuted (bool shouldMute) noexcept { guitarMuted.store (shouldMute, std::memory_order_relaxed); }
    bool isGuitarMuted() const noexcept { return guitarMuted.load (std::memory_order_relaxed); }

    // --- guitar source and reference take, any thread ----------------------

    /// What feeds the tones: the interface input, or the recorded take.
    void setGuitarSource (GuitarSource source) noexcept { guitarSource.store ((int) source, std::memory_order_relaxed); }
    GuitarSource getGuitarSource() const noexcept { return (GuitarSource) guitarSource.load (std::memory_order_relaxed); }

    /// The current song's reference take: the dry guitar, mono, float, with
    /// frame 0 on beat 0. Null for none. To record, give a clip at the device's
    /// sample rate long enough for the song and switch recording on.
    void setTake (std::shared_ptr<AudioClip> take) noexcept { sharedTake.set (std::move (take)); }
    std::shared_ptr<AudioClip> take() const noexcept { return sharedTake.get(); }

    /// While on and the song is playing, the interface input is written into
    /// the take at the playhead, replacing what was there.
    void setTakeRecording (bool shouldRecord) noexcept { recordingTake.store (shouldRecord, std::memory_order_relaxed); }
    bool isTakeRecording() const noexcept { return recordingTake.load (std::memory_order_relaxed); }

    /// True once anything has been written to the take since this was last asked.
    bool takeWasWritten() noexcept { return takeWritten.exchange (false, std::memory_order_relaxed); }

    /// How late the guitar arrives relative to the backing it was played to
    /// (output plus input latency), so the take can be written that much earlier.
    void setRecordLatencySamples (int samples) noexcept { recordLatency.store (samples < 0 ? 0 : samples, std::memory_order_relaxed); }

    // --- audio thread ------------------------------------------------------

    /// Mono in, stereo out. The outputs may be the same memory as the input.
    void process (const float* input, float* outLeft, float* outRight, int numSamples) noexcept;

    /// Peak output level since the last call (linear).
    float readOutputPeak() noexcept { return outputPeak.exchange (0.0f, std::memory_order_relaxed); }

private:
    void processSpan (const Transport::Span& span, const CompiledAutomation* automation, AudioClip* take,
                      const float* input, float* outLeft, float* outRight) noexcept;

    ToneRack toneRack;
    Transport playhead;
    StemPlayer backing;

    RtShared<const PreparedSong> sharedSong;
    RtShared<const CompiledAutomation> sharedAutomation;
    RtShared<AudioClip> sharedTake;

    std::atomic<bool> followSwitches { true }, recordingTake { false }, takeWritten { false }, guitarMuted { false };
    std::atomic<int> guitarSource { 0 }, recordLatency { 0 };
    std::atomic<float> outputPeak { 0.0f };

    // Audio thread state
    double sampleRate = 48000.0;
    int automatedSlot = -2;             // the slot automation last selected; -2 forces the next one through
    bool wasPlaying = false;
    double idleBeat = 0.0;              // keeps tempo-matched blocks running at the song's tempo while stopped
    std::int64_t takeCursor = 0;        // song position in device samples, counted while playback is continuous
    int takeFadeIn = 0;
    float guitarGain = 0.0f, guitarGainStep = 0.002f;   // the kill switch closing and opening without a click
    std::vector<float> guitar;
};

} // namespace guitarrero
