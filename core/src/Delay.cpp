#include "guitarrero/Delay.h"

#include <algorithm>
#include <cmath>

namespace guitarrero
{

void Delay::prepare (double sampleRate)
{
    sr = sampleRate;
    int size = 1;
    while (size < (int) (sr * 2.6) + 4)
        size <<= 1;
    lineL.assign ((size_t) size, 0.0f);
    lineR.assign ((size_t) size, 0.0f);
    mask = size - 1;
    loopLp.setLowPass (sr, 3800.0);
    loopHp.setHighPass (sr, 180.0);
    slewCoeff = 1.0 - std::exp (-1.0 / (0.15 * sr));
    setParams (0.35f, 0.3f);
    currentDelay = targetDelay;
    reset();
}

void Delay::reset() noexcept
{
    std::fill (lineL.begin(), lineL.end(), 0.0f);
    std::fill (lineR.begin(), lineR.end(), 0.0f);
    loopLp.reset();
    loopHp.reset();
    writePos = 0;
}

void Delay::setParams (float timeSeconds, float newFeedback) noexcept
{
    targetDelay = (double) std::clamp (timeSeconds, 0.02f, 2.5f) * sr;
    feedback = std::clamp (newFeedback, 0.0f, 0.95f);
}

float Delay::read (const std::vector<float>& line, double delaySamples) const noexcept
{
    const double pos = (double) writePos - delaySamples;
    const double floorPos = std::floor (pos);
    const float frac = (float) (pos - floorPos);
    const int i0 = (int) floorPos & mask;
    const int i1 = (i0 + 1) & mask;
    return line[(size_t) i0] + frac * (line[(size_t) i1] - line[(size_t) i0]);
}

void Delay::process (const float* input, float* wetLeft, float* wetRight, int numSamples) noexcept
{
    for (int i = 0; i < numSamples; ++i)
    {
        currentDelay += slewCoeff * (targetDelay - currentDelay);

        const float outL = read (lineL, currentDelay);
        const float outR = read (lineR, currentDelay);

        // Left line is fed by the input and the right line's output; the right
        // line is fed by the left line, which makes repeats alternate sides.
        const float fb = loopHp.process (loopLp.process (outR)) * feedback;
        lineL[(size_t) writePos] = input[i] + fb;
        lineR[(size_t) writePos] = outL;
        writePos = (writePos + 1) & mask;

        wetLeft[i] = outL;
        wetRight[i] = outR;
    }
}

} // namespace guitarrero
