#pragma once

#include "Biquad.h"

namespace divague
{

/// A simple pedal-style compressor: one control for how hard it squeezes, with
/// make-up gain so that squeezing harder does not make the guitar quieter.
class Compressor
{
public:
    void prepare (double sampleRate) noexcept;
    void reset() noexcept { envelopeDb = -120.0f; lastReductionDb = 0.0f; }

    /// amount 0..1 runs from barely touching the peaks to a firm squeeze.
    void setAmount (float amount) noexcept;

    void process (float* data, int numSamples) noexcept;

    /// Gain reduction applied to the last sample, in dB (0 or negative), for metering.
    float reductionDb() const noexcept { return lastReductionDb; }

private:
    float thresholdDb = -20.0f, ratio = 3.0f, makeupDb = 0.0f;
    float attack = 0.0f, release = 0.0f;
    float envelopeDb = -120.0f, lastReductionDb = 0.0f;
};

} // namespace divague
