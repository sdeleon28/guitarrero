#include "guitarrero/NoiseGate.h"

#include <algorithm>
#include <cmath>

namespace guitarrero
{

void NoiseGate::prepare (double sampleRate) noexcept
{
    sr = sampleRate;
    attackCoeff = (float) (1.0 - std::exp (-1.0 / (0.0008 * sr))); // 0.8 ms opening
    slotLength = std::max (1, (int) std::ceil (detectorWindow * sr / slots));
    updateTimes();
    reset();
}

void NoiseGate::reset() noexcept
{
    peaks.fill (0.0f);
    slotFill = slotIndex = 0;
    slotPeak = pastPeak = 0.0f;
    gain = enabled ? floorGain : 1.0f;
    open = ! enabled;
    holdCounter = 0;
}

void NoiseGate::setThresholdDb (float db) noexcept
{
    enabled = db > -90.0f;
    thresholdDb = db;
    openThreshold = dbToGain (db);
    closeThreshold = dbToGain (db - std::max (closeDb, 0.5f));
}

void NoiseGate::setCloseDb (float belowThreshold) noexcept
{
    closeDb = std::max (0.0f, belowThreshold);
    closeThreshold = dbToGain (thresholdDb - std::max (closeDb, 0.5f));
}

void NoiseGate::setHoldMs (float ms) noexcept
{
    holdMs = std::max (0.0f, ms);
    updateTimes();
}

void NoiseGate::setReleaseMs (float ms) noexcept
{
    releaseMs = std::max (0.1f, ms);
    updateTimes();
}

void NoiseGate::setDepthDb (float db) noexcept
{
    floorGain = db <= -90.0f ? 0.0f : dbToGain (std::min (0.0f, db));
}

void NoiseGate::updateTimes() noexcept
{
    holdSamples = (int) (holdMs * 0.001 * sr);
    const double timeConstant = releaseMs * 0.001 / (40.0 / (20.0 * std::log10 (std::exp (1.0))));
    releaseCoeff = (float) (1.0 - std::exp (-1.0 / (timeConstant * sr)));
}

void NoiseGate::process (float* data, int numSamples) noexcept
{
    if (! enabled)
    {
        open = true;
        for (int i = 0; i < numSamples; ++i)
        {
            gain += attackCoeff * (1.0f - gain);
            data[i] *= gain;
        }
        return;
    }

    for (int i = 0; i < numSamples; ++i)
    {
        const float x = data[i];

        // The loudest the guitar has been over the detector's window: it rises with the
        // pick at once and falls as soon as the last loud cycle has passed, without the
        // ripple of the waveform underneath.
        slotPeak = std::max (slotPeak, std::fabs (x));
        if (++slotFill >= slotLength)
        {
            peaks[(size_t) slotIndex] = slotPeak;
            slotIndex = (slotIndex + 1) % slots;
            slotPeak = 0.0f;
            slotFill = 0;
            pastPeak = *std::max_element (peaks.begin(), peaks.end());
        }
        const float envelope = std::max (pastPeak, slotPeak);

        if (envelope >= openThreshold)
        {
            open = true;
            holdCounter = holdSamples;
        }
        else if (open && envelope < closeThreshold)
        {
            if (holdCounter > 0)
                --holdCounter;
            else
                open = false;
        }

        if (open)
            gain += attackCoeff * (1.0f - gain);
        else if (gain - floorGain > 1.0e-6f)
            gain += releaseCoeff * (floorGain - gain);
        else
            gain = floorGain;     // 120 dB down: done, before the fade sinks into denormals
        data[i] = x * gain;
    }
}

} // namespace guitarrero
