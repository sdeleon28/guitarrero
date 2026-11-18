#pragma once

#include <array>

#include "Biquad.h"

namespace guitarrero
{

/// Downward gate with hysteresis, hold, release and depth. The detector listens
/// to the dry guitar signal so that the gate tracks playing dynamics, not amp noise.
///
/// It opens when the guitar rises to the threshold and shuts only once it has
/// fallen some way below it. A muted or stopped note drops through both at once
/// and is cut straight away; a chord left to ring fades slowly and keeps the gate
/// open down to the lower level.
class NoiseGate
{
public:
    void prepare (double sampleRate) noexcept;
    void reset() noexcept;

    /// The level that opens the gate, in dBFS. Anything at or below -90 disables the gate.
    void setThresholdDb (float db) noexcept;

    /// How far below the threshold the guitar has to fall before the gate shuts, in dB.
    void setCloseDb (float belowThreshold) noexcept;

    /// How long the gate stays open after the guitar has fallen below the closing level.
    void setHoldMs (float ms) noexcept;

    /// How long it takes, once it shuts, to fade the guitar 40 dB down. The fade is even in dB.
    void setReleaseMs (float ms) noexcept;

    /// How far down a shut gate turns the guitar, in dB. At or below -90 it is silenced.
    void setDepthDb (float db) noexcept;

    /// Processes in place; gain is applied to the same signal that is detected.
    void process (float* data, int numSamples) noexcept;

    bool isOpen() const noexcept { return open; }
    float currentGain() const noexcept { return gain; }

    /// How long the detector takes to notice that the guitar has stopped, in seconds:
    /// it looks at the loudest peak of this last stretch, long enough for a whole cycle
    /// of the lowest string of an extended range guitar.
    static constexpr double detectorWindow = 0.018;

private:
    void updateTimes() noexcept;

    static constexpr int slots = 6;

    double sr = 48000.0;
    float thresholdDb = -60.0f, closeDb = 6.0f, holdMs = 40.0f, releaseMs = 276.0f;
    float openThreshold = 0.0f, closeThreshold = 0.0f, floorGain = 0.0f;
    bool enabled = false, open = true;
    float gain = 1.0f, attackCoeff = 0.0f, releaseCoeff = 0.0f;
    int holdSamples = 0, holdCounter = 0;

    // The detector: the loudest peak of each of the last few short stretches.
    std::array<float, (size_t) slots> peaks {};
    int slotLength = 1, slotFill = 0, slotIndex = 0;
    float slotPeak = 0.0f, pastPeak = 0.0f;
};

} // namespace guitarrero
