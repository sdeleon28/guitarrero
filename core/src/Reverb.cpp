#include "guitarrero/Reverb.h"

#include <algorithm>
#include <cmath>

namespace guitarrero
{

namespace
{
    // Mutually prime delay lengths in samples at 48 kHz (roughly 31 to 80 ms).
    constexpr int lineLengths48k[] = { 1499, 1693, 1949, 2203, 2539, 2903, 3331, 3833 };
    constexpr int diffuserLengths48k[] = { 229, 349, 557, 733 };
    constexpr float preDelaySeconds = 0.018f;
}

void Reverb::prepare (double sampleRate)
{
    sr = sampleRate;
    const double scale = sr / 48000.0;

    for (int i = 0; i < numLines; ++i)
    {
        lines[(size_t) i].length = std::max (8, (int) std::lround (lineLengths48k[i] * scale));
        lines[(size_t) i].buffer.assign ((size_t) lines[(size_t) i].length, 0.0f);
    }

    for (int i = 0; i < numDiffusers; ++i)
        diffusers[(size_t) i].buffer.assign ((size_t) std::max (4, (int) std::lround (diffuserLengths48k[i] * scale)), 0.0f);

    preDelay.assign ((size_t) std::max (1, (int) (preDelaySeconds * sr)), 0.0f);
    dampCoeff = (float) (1.0 - std::exp (-2.0 * 3.14159265358979323846 * 5200.0 / sr));
    inputHp.setHighPass (sr, 220.0);
    inputLp.setLowPass (sr, 7000.0);
    setDecay (decaySeconds);
    reset();
}

void Reverb::reset() noexcept
{
    for (auto& line : lines)
    {
        std::fill (line.buffer.begin(), line.buffer.end(), 0.0f);
        line.pos = 0;
        line.damp = 0.0f;
    }
    for (auto& d : diffusers)
    {
        std::fill (d.buffer.begin(), d.buffer.end(), 0.0f);
        d.pos = 0;
    }
    std::fill (preDelay.begin(), preDelay.end(), 0.0f);
    preDelayPos = 0;
    inputHp.reset();
    inputLp.reset();
}

void Reverb::setDecay (float seconds) noexcept
{
    decaySeconds = std::clamp (seconds, 0.1f, 20.0f);
    for (auto& line : lines)
        line.gain = (float) std::pow (10.0, -3.0 * (double) line.length / ((double) decaySeconds * sr));
}

void Reverb::process (const float* input, float* wetLeft, float* wetRight, int numSamples) noexcept
{
    for (int n = 0; n < numSamples; ++n)
    {
        float x = inputLp.process (inputHp.process (input[n]));

        const float delayed = preDelay[(size_t) preDelayPos];
        preDelay[(size_t) preDelayPos] = x;
        if (++preDelayPos >= (int) preDelay.size()) preDelayPos = 0;
        x = delayed;

        for (auto& d : diffusers)
            x = d.process (x);

        float outs[numLines];
        float sum = 0.0f;
        for (int i = 0; i < numLines; ++i)
        {
            auto& line = lines[(size_t) i];
            line.damp += dampCoeff * (line.buffer[(size_t) line.pos] - line.damp);
            outs[i] = line.damp * line.gain;
            sum += outs[i];
        }

        // Householder reflection: energy preserving, every line feeds every other line.
        const float mix = sum * (2.0f / (float) numLines);
        for (int i = 0; i < numLines; ++i)
        {
            auto& line = lines[(size_t) i];
            line.buffer[(size_t) line.pos] = x + outs[i] - mix;
            if (++line.pos >= line.length) line.pos = 0;
        }

        wetLeft[n] = 0.5f * (outs[0] - outs[2] + outs[4] - outs[6]);
        wetRight[n] = 0.5f * (outs[1] - outs[3] + outs[5] - outs[7]);
    }
}

} // namespace guitarrero
