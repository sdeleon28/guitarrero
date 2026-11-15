#include "divague/ToneRack.h"

#include <algorithm>
#include <cmath>

namespace divague
{

namespace
{
    constexpr int chunkSize = AmpEngine::internalBlockSize;
    constexpr double switchSeconds = 0.005;       // input crossfade between slots
    constexpr double quietSecondsToSleep = 0.3;   // longer than any capture's memory
    constexpr double longestTailSeconds = 15.0;   // a tail that never dies is cut off here
    constexpr float quietPeak = 1.0e-4f;          // -80 dBFS

    /// Transparent below the knee, then eases into a hard ceiling just under full scale.
    inline float softLimit (float x) noexcept
    {
        constexpr float knee = 0.7f, range = 0.29f;
        const float a = std::fabs (x);
        if (a <= knee)
            return x;
        const float y = knee + range * std::tanh ((a - knee) / range);
        return x < 0.0f ? -y : y;
    }
}

ToneRack::ToneRack()
{
    for (auto& slot : slots)
        slot = std::make_unique<Slot>();
}

ToneRack::~ToneRack() = default;

int ToneRack::addModel (const char* namData, std::size_t size, std::string* errorMessage)
{
    int index = -1;
    for (auto& slot : slots)
    {
        index = slot->engine.addModel (namData, size, errorMessage);
        if (index < 0)
            return -1;
    }
    return index;
}

int ToneRack::addCab (const float* ir, int numSamples, double irSampleRate)
{
    int index = -1;
    for (auto& slot : slots)
        index = slot->engine.addCab (ir, numSamples, irSampleRate);
    return index;
}

void ToneRack::prepare (double sampleRate, int maxBlockSize)
{
    prepared = false;

    // Measuring a capture's loudness is the slow part of preparing an engine.
    // Every slot holds the same captures, so it is done once and shared.
    slots[0]->engine.prepare (sampleRate, maxBlockSize);
    for (size_t i = 1; i < slots.size(); ++i)
    {
        slots[i]->engine.adoptCalibration (slots[0]->engine);
        slots[i]->engine.prepare (sampleRate, maxBlockSize);
    }

    inputGainStep = (float) (1.0 / (switchSeconds * sampleRate));
    quietSamplesToSleep = (int) (quietSecondsToSleep * sampleRate);
    longestTailSamples = (int) (longestTailSeconds * sampleRate);

    const int live = requestedSlot.load();
    for (int i = 0; i < numSlots; ++i)
    {
        Slot& slot = *slots[(size_t) i];
        const bool isLive = i == live && slot.used.load();
        slot.inputGain = isLive ? 1.0f : 0.0f;
        slot.asleep = ! isLive;
        slot.settling = false;
        slot.quietSamples = slot.tailSamples = 0;
        slot.faderSmooth.setTimeConstant (sampleRate, 0.02);
        slot.faderSmooth.reset (slot.faderTarget.load());
    }

    slotIn.assign ((size_t) chunkSize, 0.0f);
    slotL.assign ((size_t) chunkSize, 0.0f);
    slotR.assign ((size_t) chunkSize, 0.0f);

    // A capture idles at a small offset that the filters after it need a
    // moment to absorb. Run every chain on silence now so that the first note
    // does not start with that settling.
    for (auto& slot : slots)
    {
        slot->settleRequested.store (false);
        for (int done = 0; done < quietSamplesToSleep; done += chunkSize)
            slot->engine.process (slotIn.data(), slotL.data(), slotR.data(), chunkSize);
        slot->engine.readInputPeak();
        slot->engine.readOutputPeak();
    }
    prepared = true;
}

void ToneRack::setTone (int slot, const ResolvedTone& tone) noexcept
{
    if (! validSlot (slot))
        return;
    applyTone (slots[(size_t) slot]->engine, tone);
    slots[(size_t) slot]->used.store (true, std::memory_order_relaxed);
    slots[(size_t) slot]->settleRequested.store (true, std::memory_order_relaxed);
}

void ToneRack::clearSlot (int slot) noexcept
{
    if (validSlot (slot))
        slots[(size_t) slot]->used.store (false, std::memory_order_relaxed);
}

bool ToneRack::isSlotUsed (int slot) const noexcept
{
    return validSlot (slot) && slots[(size_t) slot]->used.load (std::memory_order_relaxed);
}

void ToneRack::setParam (int slot, Param p, float value) noexcept
{
    if (validSlot (slot) && (int) p >= 0 && (int) p < numParams)
        slots[(size_t) slot]->engine.setParam (p, value);
}

float ToneRack::getParam (int slot, Param p) const noexcept
{
    if (validSlot (slot) && (int) p >= 0 && (int) p < numParams)
        return slots[(size_t) slot]->engine.getParam (p);
    return 0.0f;
}

void ToneRack::setFader (int slot, float gain) noexcept
{
    if (validSlot (slot))
        slots[(size_t) slot]->faderTarget.store (std::clamp (gain, 0.0f, 4.0f), std::memory_order_relaxed);
}

float ToneRack::fader (int slot) const noexcept
{
    return validSlot (slot) ? slots[(size_t) slot]->faderTarget.load (std::memory_order_relaxed) : 0.0f;
}

void ToneRack::setInputTrim (float value) noexcept
{
    for (auto& slot : slots)
        slot->engine.setParam (Param::inputTrim, value);
}

void ToneRack::selectSlot (int slot) noexcept
{
    requestedSlot.store (validSlot (slot) ? slot : noSlot, std::memory_order_relaxed);
}

void ToneRack::setBeat (double beat, double beatsPerSample) noexcept
{
    for (auto& slot : slots)
        slot->engine.setBeat (beat, beatsPerSample);
}

void ToneRack::process (const float* input, float* outLeft, float* outRight, int numSamples) noexcept
{
    if (! prepared)
    {
        std::fill (outLeft, outLeft + numSamples, 0.0f);
        std::fill (outRight, outRight + numSamples, 0.0f);
        return;
    }

    for (int pos = 0; pos < numSamples; pos += chunkSize)
        processChunk (input + pos, outLeft + pos, outRight + pos, std::min (chunkSize, numSamples - pos));
}

void ToneRack::processChunk (const float* input, float* outLeft, float* outRight, int n) noexcept
{
    std::fill (outLeft, outLeft + n, 0.0f);
    std::fill (outRight, outRight + n, 0.0f);

    const int wanted = requestedSlot.load (std::memory_order_relaxed);
    int awake = 0;
    bool liveFound = false;

    for (int index = 0; index < numSlots; ++index)
    {
        Slot& slot = *slots[(size_t) index];
        const bool live = index == wanted && slot.used.load (std::memory_order_relaxed);
        const float target = live ? 1.0f : 0.0f;

        if (live && slot.asleep)
        {
            // The chain is silent inside, so it can take up whatever was set
            // while it slept without any glide being heard.
            slot.engine.snapToTargets();
            slot.engine.readInputPeak();
            slot.faderSmooth.reset (slot.faderTarget.load (std::memory_order_relaxed));
            slot.asleep = false;
        }
        if (slot.settleRequested.exchange (false, std::memory_order_relaxed) && ! live)
        {
            // A tone was loaded into a slot that is not playing: run it on
            // silence until it has settled. A slot still ringing out simply
            // glides to the new tone as it would when live.
            if (slot.asleep)
            {
                slot.engine.snapToTargets();
                slot.asleep = false;
                slot.settling = true;
            }
            slot.quietSamples = slot.tailSamples = 0;
        }
        if (live)
        {
            slot.quietSamples = slot.tailSamples = 0;
            slot.settling = false;
        }
        if (slot.asleep)
            continue;

        ++awake;

        float gain = slot.inputGain;
        for (int i = 0; i < n; ++i)
        {
            if (gain < target)      gain = std::min (target, gain + inputGainStep);
            else if (gain > target) gain = std::max (target, gain - inputGainStep);
            slotIn[(size_t) i] = input[i] * gain;
        }
        const bool inputClosed = slot.inputGain <= 0.0f && gain <= 0.0f;
        slot.inputGain = gain;

        slot.engine.process (slotIn.data(), slotL.data(), slotR.data(), n);

        const float faderTarget = slot.faderTarget.load (std::memory_order_relaxed);
        float peak = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            peak = std::max (peak, std::max (std::fabs (slotL[(size_t) i]), std::fabs (slotR[(size_t) i])));
            const float f = slot.settling ? 0.0f : slot.faderSmooth.process (faderTarget);
            outLeft[i] += f * slotL[(size_t) i];
            outRight[i] += f * slotR[(size_t) i];
        }

        if (live)
        {
            liveFound = true;
            gateOpen.store (slot.engine.isGateOpen(), std::memory_order_relaxed);
            const float in = slot.engine.readInputPeak();
            if (in > inputPeak.load (std::memory_order_relaxed))
                inputPeak.store (in, std::memory_order_relaxed);
        }
        else if (inputClosed)
        {
            slot.tailSamples += n;
            slot.quietSamples = peak < quietPeak ? slot.quietSamples + n : 0;
            if (slot.quietSamples >= quietSamplesToSleep || slot.tailSamples >= longestTailSamples)
            {
                slot.asleep = true;
                slot.settling = false;
            }
        }
    }

    if (! liveFound)
    {
        // Nothing is live (tuner, or an empty slot): still meter the raw input.
        float in = 0.0f;
        for (int i = 0; i < n; ++i)
            in = std::max (in, std::fabs (input[i]));
        if (in > inputPeak.load (std::memory_order_relaxed))
            inputPeak.store (in, std::memory_order_relaxed);
        gateOpen.store (false, std::memory_order_relaxed);
    }

    float peak = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        outLeft[i] = softLimit (outLeft[i]);
        outRight[i] = softLimit (outRight[i]);
        peak = std::max (peak, std::max (std::fabs (outLeft[i]), std::fabs (outRight[i])));
    }
    if (peak > outputPeak.load (std::memory_order_relaxed))
        outputPeak.store (peak, std::memory_order_relaxed);

    awakeCount.store (awake, std::memory_order_relaxed);
}

} // namespace divague
