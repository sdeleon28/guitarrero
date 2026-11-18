#pragma once

#include "Biquad.h"

namespace guitarrero
{

/// Downward gate with hysteresis and hold. The detector listens to the dry
/// guitar signal so that the gate tracks playing dynamics, not amp noise.
class NoiseGate
{
public:
    void prepare (double sampleRate) noexcept;
    void reset() noexcept;

    /// Threshold in dBFS. Anything at or below -90 disables the gate.
    void setThresholdDb (float db) noexcept;

    /// Processes in place and returns nothing; gain is applied to the same signal that is detected.
    void process (float* data, int numSamples) noexcept;

    bool isOpen() const noexcept { return open; }
    float currentGain() const noexcept { return gain; }

private:
    double sr = 48000.0;
    float openThreshold = 0.0f, closeThreshold = 0.0f;
    bool enabled = false, open = true;
    float envelope = 0.0f, gain = 1.0f;
    float envRelease = 0.0f, attackCoeff = 0.0f, releaseCoeff = 0.0f;
    int holdSamples = 0, holdCounter = 0;
};

} // namespace guitarrero
