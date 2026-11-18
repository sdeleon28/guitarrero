#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <vector>

#include "Biquad.h"
#include "Chain.h"

namespace guitarrero
{

/// The tones of the current song, side by side, with one of them live.
///
/// Each slot holds a chain. Switching slots fades the guitar from one chain's
/// input to the other's over a few milliseconds, so the old tone's delay and
/// reverb ring out naturally under the new one. A slot that is not live keeps
/// running on silence until its tail has died away and then goes to sleep, so
/// in normal playing only one chain costs any processing.
///
/// Control methods may be called from any thread; process() is real-time safe.
class ToneRack
{
public:
    static constexpr int numSlots = 4;
    static constexpr int noSlot = -1;

    ToneRack();
    ~ToneRack();

    /// Not real-time safe. Must be called before process() and whenever the
    /// device changes. Chains are built for a sample rate, so after a change
    /// of rate the slots need new ones.
    void prepare (double sampleRate, int maxBlockSize);

    // --- control, any thread ---------------------------------------------

    /// Puts a chain in a slot; nullptr empties it. A slot that is sounding
    /// dips for a few milliseconds while the audio thread changes over.
    void setChain (int slot, std::shared_ptr<Chain> chain);

    /// The chain last put in a slot.
    std::shared_ptr<Chain> chain (int slot) const;
    bool isSlotUsed (int slot) const noexcept;

    /// Mix level of a slot as a linear gain. Glides to avoid zipper noise.
    void setFader (int slot, float gain) noexcept;
    float fader (int slot) const noexcept;

    /// Level of every slot together, on top of each one's fader: the guitars'
    /// group fader. Linear gain; glides to avoid zipper noise.
    void setLevel (float gain) noexcept { levelTarget.store (std::clamp (gain, 0.0f, 4.0f), std::memory_order_relaxed); }
    float getLevel() const noexcept { return levelTarget.load (std::memory_order_relaxed); }

    /// Input trim of the device, shared by every slot: 0..1 is -18..+18 dB.
    void setInputTrim (float value) noexcept { inputTrim.store (value, std::memory_order_relaxed); }
    float getInputTrim() const noexcept { return inputTrim.load (std::memory_order_relaxed); }

    /// Makes a slot live. noSlot silences the guitar, which is what the tuner uses.
    void selectSlot (int slot) noexcept;
    int liveSlot() const noexcept { return requestedSlot.load (std::memory_order_relaxed); }

    // --- audio thread ------------------------------------------------------

    /// The guitar's volume pedal, after every slot and before the group fader:
    /// a linear gain the song's automation sets, leaving the faders alone. Glides
    /// to avoid zipper noise.
    void setVolume (float gain) noexcept { volume = std::clamp (gain, 0.0f, 1.0f); }

    /// Sets a control of the chain a slot is playing, from automation.
    void automate (int slot, int block, int param, float value) noexcept;

    /// Where the song is at the start of the next process() call and how fast it
    /// moves, so tempo-matched blocks stay in time.
    void setBeat (double beat, double beatsPerSample) noexcept;

    /// Changes how fast the beat moves and lets it run on from where it is, for
    /// when there is a tempo but nothing is playing.
    void setTempo (double beatsPerSample) noexcept;

    /// Mono in, stereo out. Any block size is accepted.
    void process (const float* input, float* outLeft, float* outRight, int numSamples) noexcept;

    // --- metering, any thread --------------------------------------------

    /// Peak levels since the last call (linear). The input is measured after the trim.
    float readInputPeak() noexcept { return inputPeak.exchange (0.0f, std::memory_order_relaxed); }
    float readOutputPeak() noexcept { return outputPeak.exchange (0.0f, std::memory_order_relaxed); }

    /// How many slots were processed in the last block.
    int awakeSlots() const noexcept { return awakeCount.load (std::memory_order_relaxed); }

private:
    struct Slot
    {
        // Shared between threads, guarded by busy
        mutable std::atomic_flag busy = ATOMIC_FLAG_INIT;
        std::shared_ptr<Chain> latest;      // what the control side last set
        std::shared_ptr<Chain> incoming;    // waiting for the audio thread to take it up
        bool hasIncoming = false;
        std::shared_ptr<Chain> retired;     // replaced; released by the control side, never the audio thread

        std::atomic<bool> used { false };
        std::atomic<float> faderTarget { 1.0f };

        // Audio thread state
        std::shared_ptr<Chain> current;
        float inputGain = 0.0f;             // 1 while live, glides to 0 when not
        float changeFade = 1.0f;            // dips to 0 around a change of chain
        bool changing = false;
        bool asleep = true;
        int quietSamples = 0, tailSamples = 0;
        OnePole faderSmooth;
    };

    void processChunk (const float* input, float* outLeft, float* outRight, int numSamples) noexcept;
    void takeIncoming (Slot& slot) noexcept;
    static bool validSlot (int slot) noexcept { return slot >= 0 && slot < numSlots; }

    std::array<std::unique_ptr<Slot>, (size_t) numSlots> slots;
    std::atomic<int> requestedSlot { 0 };
    std::atomic<float> inputTrim { 0.5f };
    std::atomic<float> levelTarget { 1.0f };
    std::atomic<float> inputPeak { 0.0f }, outputPeak { 0.0f };
    std::atomic<int> awakeCount { 0 };

    bool prepared = false;
    double beatNow = 0.0, beatStep = 0.0;
    float volume = 1.0f;
    float inputGainStep = 0.0f, changeFadeStep = 0.0f;
    int quietSamplesToSleep = 0, longestTailSamples = 0;
    OnePole trimSmooth, levelSmooth;
    std::vector<float> trimmed, slotIn, slotL, slotR;
};

} // namespace guitarrero
