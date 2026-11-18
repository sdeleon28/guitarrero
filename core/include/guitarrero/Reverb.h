#pragma once

#include <array>
#include <vector>

#include "Biquad.h"

namespace guitarrero
{

/// Stereo reverb: series all-pass diffusion into an eight line feedback delay
/// network with a Householder mixing matrix and frequency dependent decay.
class Reverb
{
public:
    void prepare (double sampleRate);
    void reset() noexcept;

    /// Decay time (RT60) in seconds.
    void setDecay (float seconds) noexcept;

    /// Mono in, wet-only stereo out.
    void process (const float* input, float* wetLeft, float* wetRight, int numSamples) noexcept;

private:
    static constexpr int numLines = 8;
    static constexpr int numDiffusers = 4;

    struct Line
    {
        std::vector<float> buffer;
        int length = 1, pos = 0;
        float gain = 0.0f, damp = 0.0f;
    };

    struct AllPass
    {
        std::vector<float> buffer;
        int pos = 0;
        float process (float x) noexcept
        {
            const float delayed = buffer[(size_t) pos];
            const float y = delayed - 0.6f * x;
            buffer[(size_t) pos] = x + 0.6f * y;
            if (++pos >= (int) buffer.size()) pos = 0;
            return y;
        }
    };

    double sr = 48000.0;
    float decaySeconds = 2.0f;
    std::array<Line, numLines> lines;
    std::array<AllPass, numDiffusers> diffusers;
    std::vector<float> preDelay;
    int preDelayPos = 0;
    float dampCoeff = 0.0f;
    Biquad inputHp, inputLp;
};

} // namespace guitarrero
