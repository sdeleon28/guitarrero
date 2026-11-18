#include "guitarrero/ToneRack.h"

#include <algorithm>
#include <cmath>
#include <thread>

namespace guitarrero
{

namespace
{
    constexpr int chunkSize = maxProcessSize;
    constexpr double switchSeconds = 0.005;       // input crossfade between slots
    constexpr double changeSeconds = 0.003;       // dip around a change of chain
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

    struct SpinLock
    {
        explicit SpinLock (std::atomic_flag& flagToHold) noexcept : flag (flagToHold)
        {
            while (flag.test_and_set (std::memory_order_acquire))
                std::this_thread::yield();
        }
        ~SpinLock() noexcept { flag.clear (std::memory_order_release); }
        std::atomic_flag& flag;
    };
}

ToneRack::ToneRack()
{
    for (auto& slot : slots)
        slot = std::make_unique<Slot>();
}

ToneRack::~ToneRack() = default;

void ToneRack::prepare (double sampleRate, int /*maxBlockSize*/)
{
    prepared = false;

    inputGainStep = (float) (1.0 / (switchSeconds * sampleRate));
    changeFadeStep = (float) (1.0 / (changeSeconds * sampleRate));
    quietSamplesToSleep = (int) (quietSecondsToSleep * sampleRate);
    longestTailSamples = (int) (longestTailSeconds * sampleRate);
    trimSmooth.setTimeConstant (sampleRate, 0.02);
    trimSmooth.reset (dbToGain (-18.0f + 36.0f * inputTrim.load()));
    levelSmooth.setTimeConstant (sampleRate, 0.02);
    levelSmooth.reset (levelTarget.load() * volume);
    if (beatStep <= 0.0)
        beatStep = defaultTempo / (60.0 * sampleRate);

    const int live = requestedSlot.load();
    for (int i = 0; i < numSlots; ++i)
    {
        Slot& slot = *slots[(size_t) i];
        std::shared_ptr<Chain> replaced;
        {
            const SpinLock lock (slot.busy);
            if (slot.hasIncoming)
            {
                replaced = std::move (slot.current);
                slot.current = std::move (slot.incoming);
                slot.hasIncoming = false;
            }
        }
        const bool isLive = i == live && slot.current != nullptr;
        slot.inputGain = isLive ? 1.0f : 0.0f;
        slot.changeFade = 1.0f;
        slot.changing = false;
        slot.asleep = ! isLive;
        slot.quietSamples = slot.tailSamples = 0;
        slot.faderSmooth.setTimeConstant (sampleRate, 0.02);
        slot.faderSmooth.reset (slot.faderTarget.load());
    }

    for (auto* buffer : { &trimmed, &slotIn, &slotL, &slotR })
        buffer->assign ((size_t) chunkSize, 0.0f);
    prepared = true;
}

void ToneRack::setChain (int index, std::shared_ptr<Chain> chain)
{
    if (! validSlot (index))
        return;
    Slot& slot = *slots[(size_t) index];
    slot.used.store (chain != nullptr, std::memory_order_relaxed);

    std::shared_ptr<Chain> replacedIncoming, retired;
    {
        const SpinLock lock (slot.busy);
        slot.latest = chain;
        replacedIncoming = std::move (slot.incoming);
        slot.incoming = std::move (chain);
        slot.hasIncoming = true;
        retired = std::move (slot.retired);
    }
    // replacedIncoming and retired are released here, on the calling thread.
}

std::shared_ptr<Chain> ToneRack::chain (int index) const
{
    if (! validSlot (index))
        return nullptr;
    const Slot& slot = *slots[(size_t) index];
    const SpinLock lock (slot.busy);
    return slot.latest;
}

bool ToneRack::isSlotUsed (int slot) const noexcept
{
    return validSlot (slot) && slots[(size_t) slot]->used.load (std::memory_order_relaxed);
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

void ToneRack::selectSlot (int slot) noexcept
{
    requestedSlot.store (validSlot (slot) ? slot : noSlot, std::memory_order_relaxed);
}

void ToneRack::automate (int slot, int block, int param, float value) noexcept
{
    if (validSlot (slot))
        if (auto* chain = slots[(size_t) slot]->current.get())
            chain->automate (block, param, value);
}

void ToneRack::setBeat (double beat, double beatsPerSample) noexcept
{
    beatNow = beat;
    beatStep = beatsPerSample;
}

void ToneRack::setTempo (double beatsPerSample) noexcept
{
    beatStep = beatsPerSample;
}

void ToneRack::takeIncoming (Slot& slot) noexcept
{
    // The audio thread never waits: if the control side is in the middle of
    // setting a chain, the changeover happens a block later.
    if (slot.busy.test_and_set (std::memory_order_acquire))
        return;

    // The chain being replaced is handed back for the control side to release.
    // If the previous one has not been collected yet, wait for that first.
    if (slot.hasIncoming && slot.retired == nullptr)
    {
        slot.retired = std::move (slot.current);
        slot.current = std::move (slot.incoming);
        slot.hasIncoming = false;
        slot.changing = false;
    }
    slot.busy.clear (std::memory_order_release);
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
    // Input trim and metering, once for every slot.
    const float trimTarget = dbToGain (-18.0f + 36.0f * std::clamp (inputTrim.load (std::memory_order_relaxed), 0.0f, 1.0f));
    float peakIn = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        trimmed[(size_t) i] = input[i] * trimSmooth.process (trimTarget);
        peakIn = std::max (peakIn, std::fabs (trimmed[(size_t) i]));
    }
    if (peakIn > inputPeak.load (std::memory_order_relaxed))
        inputPeak.store (peakIn, std::memory_order_relaxed);

    std::fill (outLeft, outLeft + n, 0.0f);
    std::fill (outRight, outRight + n, 0.0f);

    const ProcessContext context { beatNow, beatStep };
    const int wanted = requestedSlot.load (std::memory_order_relaxed);
    int awake = 0;

    for (int index = 0; index < numSlots; ++index)
    {
        Slot& slot = *slots[(size_t) index];

        // Is a new chain waiting? A slot that is sounding dips to silence first
        // so the change does not click; a silent one changes at once.
        bool pending = false;
        if (! slot.busy.test_and_set (std::memory_order_acquire))
        {
            pending = slot.hasIncoming && slot.retired == nullptr;
            slot.busy.clear (std::memory_order_release);
        }
        if (pending)
        {
            if (slot.asleep || slot.current == nullptr || slot.changeFade <= 0.0f)
                takeIncoming (slot);
            else
                slot.changing = true;
        }

        Chain* chain = slot.current.get();
        const bool live = index == wanted && chain != nullptr;
        const float target = live ? 1.0f : 0.0f;

        if (chain == nullptr)
        {
            slot.asleep = true;
            slot.inputGain = 0.0f;
            slot.changeFade = 1.0f;
            slot.changing = false;
            continue;
        }

        if (live && slot.asleep)
        {
            // The chain is silent inside, so it can take up whatever was set
            // while it slept without any glide being heard.
            chain->snap();
            slot.faderSmooth.reset (slot.faderTarget.load (std::memory_order_relaxed));
            slot.asleep = false;
        }
        if (live)
            slot.quietSamples = slot.tailSamples = 0;
        if (slot.asleep)
            continue;

        ++awake;

        float gain = slot.inputGain;
        for (int i = 0; i < n; ++i)
        {
            if (gain < target)      gain = std::min (target, gain + inputGainStep);
            else if (gain > target) gain = std::max (target, gain - inputGainStep);
            slotIn[(size_t) i] = trimmed[(size_t) i] * gain;
        }
        const bool inputClosed = slot.inputGain <= 0.0f && gain <= 0.0f;
        slot.inputGain = gain;

        chain->process (slotIn.data(), slotL.data(), slotR.data(), n, context);

        const float faderTarget = slot.faderTarget.load (std::memory_order_relaxed);
        float peak = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            peak = std::max (peak, std::max (std::fabs (slotL[(size_t) i]), std::fabs (slotR[(size_t) i])));

            if (slot.changing)
                slot.changeFade = std::max (0.0f, slot.changeFade - changeFadeStep);
            else if (slot.changeFade < 1.0f)
                slot.changeFade = std::min (1.0f, slot.changeFade + changeFadeStep);

            const float f = slot.faderSmooth.process (faderTarget) * slot.changeFade;
            outLeft[i] += f * slotL[(size_t) i];
            outRight[i] += f * slotR[(size_t) i];
        }

        if (! live && inputClosed)
        {
            slot.tailSamples += n;
            slot.quietSamples = peak < quietPeak ? slot.quietSamples + n : 0;
            if (slot.quietSamples >= quietSamplesToSleep || slot.tailSamples >= longestTailSamples)
                slot.asleep = true;
        }
    }

    beatNow += (double) n * beatStep;

    // The volume pedal and the group fader go before the limiter, as each slot's fader does.
    const float level = levelTarget.load (std::memory_order_relaxed) * volume;
    float peak = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float g = levelSmooth.process (level);
        outLeft[i] *= g;
        outRight[i] *= g;
        outLeft[i] = softLimit (outLeft[i]);
        outRight[i] = softLimit (outRight[i]);
        peak = std::max (peak, std::max (std::fabs (outLeft[i]), std::fabs (outRight[i])));
    }
    if (peak > outputPeak.load (std::memory_order_relaxed))
        outputPeak.store (peak, std::memory_order_relaxed);

    awakeCount.store (awake, std::memory_order_relaxed);
}

} // namespace guitarrero
