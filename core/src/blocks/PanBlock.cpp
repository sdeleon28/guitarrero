#include "Blocks.h"

#include <cmath>

#include "guitarrero/Biquad.h"

namespace guitarrero::blocks
{

namespace
{
    enum { position = 0 };

    constexpr float halfPi = 1.5707963267948966f;

    /// Places the guitar between the two sides, as loud wherever it is put. Moved by an LFO,
    /// it carries the guitar from side to side.
    class Pan final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            smooth.setTimeConstant (sampleRate, 0.005);
            snap();
        }

        void snap() noexcept override { smooth.reset (value (position)); }
        bool isStereo() const noexcept override { return true; }

        void process (float* left, float* right, int n, const ProcessContext&) noexcept override
        {
            const float target = value (position);
            for (int i = 0; i < n; ++i)
            {
                // Equal power, and unity in the middle.
                const float angle = smooth.process (target) * halfPi;
                left[i] *= std::sqrt (2.0f) * std::cos (angle);
                right[i] *= std::sqrt (2.0f) * std::sin (angle);
            }
        }

    private:
        OnePole smooth;
    };
}

const BlockType& pan()
{
    static const BlockType type = {
        "pan", "Pan", "Utility",
        { { "position", "Position", 0.5f, [] (float v)
            {
                const int side = (int) std::lround ((v - 0.5f) * 200.0f);
                return side == 0 ? std::string ("Centre") : (side < 0 ? "L " : "R ") + std::to_string (std::abs (side));
            } } },
        nullptr, {},
        [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Pan>(); },
    };
    return type;
}

} // namespace guitarrero::blocks
