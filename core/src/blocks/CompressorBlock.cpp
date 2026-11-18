#include "Blocks.h"

#include "guitarrero/Compressor.h"

namespace guitarrero::blocks
{

namespace
{
    enum { amount = 0, level };

    class Comp final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            compressor.prepare (sampleRate);
            levelSmooth.setTimeConstant (sampleRate, 0.02);
            last = -1.0f;
            snap();
        }

        void reset() noexcept override { compressor.reset(); }
        void snap() noexcept override { levelSmooth.reset (target()); }

        void process (float* left, float*, int n, const ProcessContext&) noexcept override
        {
            const float setting = value (amount);
            if (setting != last)
            {
                compressor.setAmount (setting);
                last = setting;
            }
            compressor.process (left, n);
            const float gain = target();
            for (int i = 0; i < n; ++i)
                left[i] *= levelSmooth.process (gain);
        }

    private:
        float target() const noexcept { return dbToGain (-12.0f + 24.0f * value (level)); }

        Compressor compressor;
        OnePole levelSmooth;
        float last = -1.0f;
    };
}

const BlockType& compressor()
{
    static const BlockType type = []
    {
        BlockType made = {
            "comp", "Comp", "Dynamics",
            { { "amount", "Squeeze", 0.5f, readings::percent },
              { "level", "Level", 0.5f, [] (float v) { return readings::decibels (-12.0f + 24.0f * v); } } },
            nullptr, {},
            [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Comp>(); },
        };
        made.scope.threshold = [] (const float* params) { return Compressor::thresholdFor (params[amount]); };
        return made;
    }();
    return type;
}

} // namespace guitarrero::blocks
