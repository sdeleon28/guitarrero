#include "Blocks.h"

#include "guitarrero/Boost.h"

namespace guitarrero::blocks
{

namespace
{
    enum { drive = 0, tone, level };

    class BoostPedal final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            pedal.prepare (sampleRate);
            lastDrive = lastTone = lastLevel = -1.0f;
        }

        void reset() noexcept override { pedal.reset(); }

        void process (float* left, float*, int n, const ProcessContext&) noexcept override
        {
            const float d = value (drive), t = value (tone), l = value (level);
            if (d != lastDrive || t != lastTone || l != lastLevel)
            {
                pedal.setParams (d, t, l);
                lastDrive = d;
                lastTone = t;
                lastLevel = l;
            }
            pedal.process (left, n);
        }

    private:
        Boost pedal;
        float lastDrive = -1.0f, lastTone = -1.0f, lastLevel = -1.0f;
    };
}

const BlockType& boost()
{
    static const BlockType type = {
        "boost", "Boost", "Drive",
        { { "drive", "Drive", 0.1f, readings::zeroToTen },
          { "tone", "Tone", 0.55f, readings::zeroToTen },
          { "level", "Level", 0.5f, readings::zeroToTen } },
        nullptr, {},
        [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<BoostPedal>(); },
    };
    return type;
}

} // namespace guitarrero::blocks
