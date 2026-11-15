#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "AmpEngine.h"
#include "Tone.h"

namespace divague
{

/// The tones of the current song, side by side, with one of them live.
///
/// Each slot is a complete signal chain. Switching slots fades the guitar from
/// one chain's input to the other's over a few milliseconds, so the old tone's
/// delay and reverb ring out naturally under the new one. A slot that is not
/// live keeps running on silence until its tail has died away and then goes to
/// sleep, so in normal playing only one amp costs any processing.
///
/// Control methods may be called from any thread; process() is real-time safe.
class ToneRack
{
public:
    static constexpr int numSlots = 4;
    static constexpr int noSlot = -1;

    ToneRack();
    ~ToneRack();

    /// Adds a capture or cabinet to every slot and returns its index, or -1 on
    /// failure. Call before prepare(), in catalogue order.
    int addModel (const char* namData, std::size_t size, std::string* errorMessage = nullptr);
    int addCab (const float* ir, int numSamples, double irSampleRate);

    /// Not real-time safe. Must be called before process() and whenever the device changes.
    void prepare (double sampleRate, int maxBlockSize);

    // --- control, any thread ---------------------------------------------

    /// Loads a tone into a slot and marks the slot as in use. A slot that is
    /// not live then runs on silence for a moment so that the new capture has
    /// settled before the slot is switched to.
    void setTone (int slot, const ResolvedTone& tone) noexcept;

    /// Empties a slot. An empty slot is silent and cannot be live.
    void clearSlot (int slot) noexcept;
    bool isSlotUsed (int slot) const noexcept;

    void setParam (int slot, Param p, float value) noexcept;
    float getParam (int slot, Param p) const noexcept;

    /// Mix level of a slot as a linear gain. Glides to avoid zipper noise.
    void setFader (int slot, float gain) noexcept;
    float fader (int slot) const noexcept;

    /// Input trim of the device, shared by every slot.
    void setInputTrim (float value) noexcept;

    /// Makes a slot live. noSlot silences the guitar, which is what the tuner uses.
    void selectSlot (int slot) noexcept;
    int liveSlot() const noexcept { return requestedSlot.load (std::memory_order_relaxed); }

    // --- audio thread ------------------------------------------------------

    /// Where the song is at the start of the next process() call and how fast it
    /// moves, so tempo-matched effects stay in time. Audio thread only.
    void setBeat (double beat, double beatsPerSample) noexcept;

    /// Mono in, stereo out. Any block size is accepted.
    void process (const float* input, float* outLeft, float* outRight, int numSamples) noexcept;

    // --- metering, any thread --------------------------------------------

    /// Peak levels since the last call (linear).
    float readInputPeak() noexcept { return inputPeak.exchange (0.0f, std::memory_order_relaxed); }
    float readOutputPeak() noexcept { return outputPeak.exchange (0.0f, std::memory_order_relaxed); }
    bool isGateOpen() const noexcept { return gateOpen.load (std::memory_order_relaxed); }

    /// How many slots were processed in the last block.
    int awakeSlots() const noexcept { return awakeCount.load (std::memory_order_relaxed); }

private:
    struct Slot
    {
        AmpEngine engine;
        std::atomic<bool> used { false };
        std::atomic<float> faderTarget { 1.0f };
        std::atomic<bool> settleRequested { false };   // a tone was loaded: run on silence until settled

        // Audio thread state
        float inputGain = 0.0f;       // 1 while live, glides to 0 when not
        bool asleep = true;
        bool settling = false;        // running on silence after a tone was loaded; not sent to the output
        int quietSamples = 0;         // how long the output has been silent since the input closed
        int tailSamples = 0;          // how long the slot has run since the input closed
        OnePole faderSmooth;
    };

    void processChunk (const float* input, float* outLeft, float* outRight, int numSamples) noexcept;
    static bool validSlot (int slot) noexcept { return slot >= 0 && slot < numSlots; }

    std::array<std::unique_ptr<Slot>, (size_t) numSlots> slots;
    std::atomic<int> requestedSlot { 0 };
    std::atomic<float> inputPeak { 0.0f }, outputPeak { 0.0f };
    std::atomic<bool> gateOpen { true };
    std::atomic<int> awakeCount { 0 };

    bool prepared = false;
    float inputGainStep = 0.0f;
    int quietSamplesToSleep = 0, longestTailSamples = 0;
    std::vector<float> slotIn, slotL, slotR;
};

} // namespace divague
