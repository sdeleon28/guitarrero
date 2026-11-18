#include "guitarrero/Compressor.h"

#include <algorithm>
#include <cmath>

namespace guitarrero
{

void Compressor::prepare (double sampleRate) noexcept
{
    attack = (float) (1.0 - std::exp (-1.0 / (0.004 * sampleRate)));
    release = (float) (1.0 - std::exp (-1.0 / (0.12 * sampleRate)));
    envelopeDb = -120.0f;
    lastReductionDb = 0.0f;
}

void Compressor::setAmount (float amount) noexcept
{
    amount = std::clamp (amount, 0.0f, 1.0f);
    thresholdDb = thresholdFor (amount);
    ratio = 2.0f + 6.0f * amount;
    // Make up about half of what a signal at -6 dBFS loses, which keeps the
    // perceived level steady across the control's travel.
    makeupDb = 0.5f * (-6.0f - thresholdDb) * (1.0f - 1.0f / ratio);
}

void Compressor::process (float* data, int numSamples) noexcept
{
    constexpr float kneeDb = 6.0f;
    const float slope = 1.0f - 1.0f / ratio;

    for (int i = 0; i < numSamples; ++i)
    {
        const float levelDb = gainToDb (std::fabs (data[i]));
        envelopeDb += (levelDb > envelopeDb ? attack : release) * (levelDb - envelopeDb);

        // Soft knee: ease into compression over a few dB around the threshold.
        const float over = envelopeDb - thresholdDb;
        float reduction = 0.0f;
        if (over >= kneeDb * 0.5f)
            reduction = slope * over;
        else if (over > -kneeDb * 0.5f)
            reduction = slope * (over + kneeDb * 0.5f) * (over + kneeDb * 0.5f) / (2.0f * kneeDb);

        lastReductionDb = -reduction;
        data[i] *= dbToGain (makeupDb - reduction);
    }
}

} // namespace guitarrero
