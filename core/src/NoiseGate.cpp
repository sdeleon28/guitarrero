#include "guitarrero/NoiseGate.h"

#include <cmath>

namespace guitarrero
{

void NoiseGate::prepare (double sampleRate) noexcept
{
    sr = sampleRate;
    envRelease = (float) std::exp (-1.0 / (0.010 * sr));         // 10 ms detector decay
    attackCoeff = (float) (1.0 - std::exp (-1.0 / (0.0008 * sr))); // 0.8 ms opening
    releaseCoeff = (float) (1.0 - std::exp (-1.0 / (0.060 * sr))); // 60 ms closing
    holdSamples = (int) (0.040 * sr);
    reset();
}

void NoiseGate::reset() noexcept
{
    envelope = 0.0f;
    gain = enabled ? 0.0f : 1.0f;
    open = ! enabled;
    holdCounter = 0;
}

void NoiseGate::setThresholdDb (float db) noexcept
{
    enabled = db > -90.0f;
    openThreshold = dbToGain (db);
    closeThreshold = dbToGain (db - 6.0f);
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
        const float level = std::fabs (x);
        envelope = level > envelope ? level : envelope * envRelease;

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

        const float target = open ? 1.0f : 0.0f;
        gain += (open ? attackCoeff : releaseCoeff) * (target - gain);
        data[i] = x * gain;
    }
}

} // namespace guitarrero
