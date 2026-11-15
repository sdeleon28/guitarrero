#include "Blocks.h"

#include "divague/Biquad.h"
#include "divague/Delay.h"

namespace divague::blocks
{

namespace
{
    enum { time = 0, feedback, mix };

    /// A stereo delay. The repeats are added to whatever comes in.
    class Echo final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            delay.prepare (sampleRate);
            mixSmooth.setTimeConstant (sampleRate, 0.02);
            lastTime = lastFeedback = -1.0f;
            snap();
        }

        void reset() noexcept override { delay.reset(); }
        void snap() noexcept override { mixSmooth.reset (0.8f * value (mix)); }
        bool isStereo() const noexcept override { return true; }

        void process (float* left, float* right, int n, const ProcessContext&) noexcept override
        {
            const float t = value (time), f = value (feedback);
            if (t != lastTime || f != lastFeedback)
            {
                delay.setParams (0.04f + 0.96f * t, 0.85f * f);
                lastTime = t;
                lastFeedback = f;
            }

            for (int i = 0; i < n; ++i)
                send[(size_t) i] = 0.5f * (left[i] + right[i]);
            delay.process (send.data(), wetLeft.data(), wetRight.data(), n);

            const float target = 0.8f * value (mix);
            for (int i = 0; i < n; ++i)
            {
                const float g = mixSmooth.process (target);
                left[i] += g * wetLeft[(size_t) i];
                right[i] += g * wetRight[(size_t) i];
            }
        }

    private:
        Delay delay;
        OnePole mixSmooth;
        float lastTime = -1.0f, lastFeedback = -1.0f;
        std::array<float, (size_t) maxProcessSize> send {}, wetLeft {}, wetRight {};
    };
}

const BlockType& delay()
{
    static const BlockType type = {
        "delay", "Delay", "Delay",
        { { "time", "Time", 0.35f, [] (float v) { return std::to_string ((int) (40.0f + 960.0f * v + 0.5f)) + " ms"; } },
          { "feedback", "Repeats", 0.3f, readings::percent },
          { "mix", "Mix", 0.25f, readings::percent } },
        nullptr, {},
        [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Echo>(); },
    };
    return type;
}

} // namespace divague::blocks
