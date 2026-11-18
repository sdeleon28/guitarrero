#include "Blocks.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "guitarrero/Biquad.h"

namespace guitarrero::blocks
{

namespace
{
    enum { rate = 0, depth, mix };

    constexpr double twoPi = 6.283185307179586;
    constexpr double centreSeconds = 0.008;     // how far behind the guitar its copy sits
    constexpr double swingSeconds = 0.0035;     // and how far it moves either way at full depth

    float rateHz (float v) { return 0.1f * std::pow (50.0f, v); }          // 0.1..5 Hz

    /// A stereo chorus: a copy of the guitar, a few milliseconds late and drifting in pitch,
    /// laid over it. Each side hears the copy at a different point of its drift, which is
    /// what spreads the sound.
    class Chorus final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            sr = sampleRate;
            size_t size = 1;
            while ((double) size < (centreSeconds + swingSeconds) * sampleRate + 4.0)
                size *= 2;
            line.assign (size, 0.0f);
            mask = size - 1;
            for (auto* s : { &depthSmooth, &mixSmooth })
                s->setTimeConstant (sampleRate, 0.05);
            reset();
            snap();
        }

        void reset() noexcept override
        {
            std::fill (line.begin(), line.end(), 0.0f);
            write = 0;
            phase = 0.0;
        }

        void snap() noexcept override
        {
            depthSmooth.reset (value (depth));
            mixSmooth.reset (value (mix));
        }

        bool isStereo() const noexcept override { return true; }

        void process (float* left, float* right, int n, const ProcessContext&) noexcept override
        {
            const double step = (double) rateHz (value (rate)) / sr;
            const float depthTarget = value (depth), mixTarget = value (mix);

            for (int i = 0; i < n; ++i)
            {
                line[write] = 0.5f * (left[i] + right[i]);

                const double swing = swingSeconds * (double) depthSmooth.process (depthTarget);
                const float wetLeft = tap ((centreSeconds + swing * std::sin (twoPi * phase)) * sr);
                const float wetRight = tap ((centreSeconds + swing * std::cos (twoPi * phase)) * sr);

                // Two sounds of equal level add up to about 3 dB more: keep the level where it was.
                const float m = mixSmooth.process (mixTarget);
                const float level = 1.0f / std::sqrt (1.0f + m * m);
                left[i] = level * (left[i] + m * wetLeft);
                right[i] = level * (right[i] + m * wetRight);

                write = (write + 1) & mask;
                phase += step;
                if (phase >= 1.0)
                    phase -= 1.0;
            }
        }

    private:
        /// The sound a number of samples ago, between two samples of the line where it falls there.
        float tap (double samplesAgo) const noexcept
        {
            const auto whole = (size_t) samplesAgo;
            const float part = (float) (samplesAgo - (double) whole);
            const float a = line[(write - whole) & mask], b = line[(write - whole - 1) & mask];
            return a + part * (b - a);
        }

        double sr = 48000.0, phase = 0.0;
        std::vector<float> line;
        size_t mask = 0, write = 0;
        OnePole depthSmooth, mixSmooth;
    };
}

const BlockType& chorus()
{
    static const BlockType type = {
        "chorus", "Chorus", "Modulation",
        { { "rate", "Rate", 0.45f, [] (float v)
            {
                char text[16];
                std::snprintf (text, sizeof (text), "%.1f Hz", (double) rateHz (v));
                return std::string (text);
            } },
          { "depth", "Depth", 0.5f, readings::percent },
          { "mix", "Mix", 0.5f, readings::percent } },
        nullptr, {},
        [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Chorus>(); },
    };
    return type;
}

} // namespace guitarrero::blocks
