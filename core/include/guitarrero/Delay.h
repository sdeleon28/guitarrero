#pragma once

#include <vector>

#include "Biquad.h"

namespace guitarrero
{

/// Ping-pong delay: mono in, stereo wet out. Repeats are band limited in the
/// feedback loop so they sit behind the dry guitar.
class Delay
{
public:
    void prepare (double sampleRate);
    void reset() noexcept;

    /// timeSeconds 0.02..2.5, feedback 0..0.95. A change of time glides, as on a tape echo.
    void setParams (float timeSeconds, float feedback) noexcept;

    /// Takes the time up at once, without the glide, for a delay with nothing in it.
    void snapTime() noexcept { currentDelay = targetDelay; }

    /// Adds nothing to the dry path: writes only the wet signal.
    void process (const float* input, float* wetLeft, float* wetRight, int numSamples) noexcept;

private:
    float read (const std::vector<float>& line, double delaySamples) const noexcept;

    double sr = 48000.0;
    std::vector<float> lineL, lineR;
    int writePos = 0, mask = 0;
    double targetDelay = 0.0, currentDelay = 0.0, slewCoeff = 0.0; // double: float stalls short of the target
    float feedback = 0.3f;
    Biquad loopLp, loopHp;
};

} // namespace guitarrero
