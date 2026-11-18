#include "Blocks.h"

#include "guitarrero/NoiseGate.h"

namespace guitarrero::blocks
{

namespace
{
    enum { threshold = 0 };

    class Gate final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            gate.prepare (sampleRate);
            last = -1.0f;
        }

        void reset() noexcept override { gate.reset(); }

        void process (float* left, float*, int n, const ProcessContext&) noexcept override
        {
            const float setting = value (threshold);
            if (setting != last)
            {
                gate.setThresholdDb (-80.0f + 50.0f * setting);
                last = setting;
            }
            gate.process (left, n);
        }

    private:
        NoiseGate gate;
        float last = -1.0f;
    };
}

const BlockType& gate()
{
    static const BlockType type = []
    {
        BlockType made = {
            "gate", "Gate", "Dynamics",
            { { "threshold", "Threshold", 0.45f, [] (float v) { return std::to_string ((int) (-80.0f + 50.0f * v)) + " dB"; } } },
            nullptr, {},
            [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Gate>(); },
        };
        made.scope.threshold = [] (const float* params) { return -80.0f + 50.0f * params[threshold]; };
        return made;
    }();
    return type;
}

} // namespace guitarrero::blocks
