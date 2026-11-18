#include "Blocks.h"

#include <cmath>

#include "guitarrero/Biquad.h"

namespace guitarrero::blocks
{

namespace
{
    enum { level = 0 };

    /// Silent at 0, unity at 0.5, +12 dB at 1.
    float gainFor (float v) noexcept { return 4.0f * v * v; }

    /// A level control, for balancing tones against each other and for swells.
    class Level final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            smooth.setTimeConstant (sampleRate, 0.005);     // quick enough for an LFO to chop it as a tremolo
            snap();
        }

        void snap() noexcept override { smooth.reset (gainFor (value (level))); }
        bool isStereo() const noexcept override { return true; }

        void process (float* left, float* right, int n, const ProcessContext&) noexcept override
        {
            const float target = gainFor (value (level));
            for (int i = 0; i < n; ++i)
            {
                const float g = smooth.process (target);
                left[i] *= g;
                right[i] *= g;
            }
        }

    private:
        OnePole smooth;
    };
}

const BlockType& volume()
{
    static const BlockType type = {
        "volume", "Volume", "Utility",
        { { "level", "Level", 0.5f, [] (float v)
            {
                return v <= 0.001f ? std::string ("Silent") : readings::decibels (20.0f * std::log10 (gainFor (v)));
            } } },
        nullptr, {},
        [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Level>(); },
    };
    return type;
}

} // namespace guitarrero::blocks
