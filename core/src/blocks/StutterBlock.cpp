#include "Blocks.h"

#include <algorithm>
#include <cmath>

#include "divague/Biquad.h"
#include "divague/Stutter.h"

namespace divague
{

double stutterStepBeats (float rate) noexcept
{
    static const double steps[] = { 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125 };
    const int index = std::clamp ((int) std::lround (std::clamp (rate, 0.0f, 1.0f) * 5.0f), 0, 5);
    return steps[index];
}

namespace blocks
{

namespace
{
    enum { rate = 0, depth };

    /// Chops the signal in time with the song.
    class Chopper final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            edge.setTimeConstant (sampleRate, 0.0015);   // rounds the edges of each chop so they do not click
            depthSmooth.setTimeConstant (sampleRate, 0.02);
            snap();
        }

        void reset() noexcept override { edge.reset (1.0f); }
        void snap() noexcept override
        {
            edge.reset (1.0f);
            depthSmooth.reset (value (depth));
        }

        void process (float* left, float* right, int n, const ProcessContext& context) noexcept override
        {
            const double stepBeats = stutterStepBeats (value (rate));
            const float cut = value (depth);
            for (int i = 0; i < n; ++i)
            {
                const double steps = (context.beat + (double) i * context.beatsPerSample) / stepBeats;
                const bool open = steps - std::floor (steps) < 0.5;
                const float chop = edge.process (open ? 1.0f : 0.0f);
                const float gain = 1.0f - depthSmooth.process (cut) * (1.0f - chop);
                left[i] *= gain;
                right[i] *= gain;
            }
        }

        bool isStereo() const noexcept override { return true; }

    private:
        OnePole edge, depthSmooth;
    };
}

const BlockType& stutter()
{
    static const BlockType type = {
        "stutter", "Stutter", "Modulation",
        { { "rate", "Rate", 0.6f, [] (float v) -> std::string
            {
                static const char* const names[] = { "1/4", "1/8", "1/8 triplet", "1/16", "1/16 triplet", "1/32" };
                return names[std::clamp ((int) std::lround (v * 5.0f), 0, 5)];
            } },
          { "depth", "Depth", 1.0f, readings::percent } },
        nullptr, {},
        [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Chopper>(); },
    };
    return type;
}

} // namespace blocks
} // namespace divague
