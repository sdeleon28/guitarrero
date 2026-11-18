#pragma once

#include "Biquad.h"

namespace guitarrero
{

/// Overdrive pedal in the classic "screamer" topology, used as a tight boost
/// in front of a high gain amp: the clean signal passes at unity while a
/// high-passed copy is amplified and soft clipped, producing the mid hump that
/// tightens the low end. Clipping uses first order antiderivative
/// anti-aliasing so no oversampling is required.
class Boost
{
public:
    void prepare (double sampleRate) noexcept;
    void reset() noexcept;

    /// All controls are normalised 0..1.
    void setParams (float drive, float tone, float level) noexcept;

    void process (float* data, int numSamples) noexcept;

private:
    static float clipAntiderivative (float x) noexcept;

    double sr = 48000.0;
    float hpState = 0.0f, hpCoeff = 0.0f;
    float lpState = 0.0f, lpCoeff = 0.0f;
    float prevU = 0.0f, prevF = 0.0f;
    float driveGain = 11.0f, levelGain = 1.0f;
    Biquad toneShelf, inputHp;
};

} // namespace guitarrero
