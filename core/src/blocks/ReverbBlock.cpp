#include "Blocks.h"

#include <cmath>
#include <cstdio>

#include "guitarrero/Biquad.h"
#include "guitarrero/Reverb.h"

namespace guitarrero::blocks
{

namespace
{
    enum { decay = 0, mix };

    float decaySeconds (float v) { return 0.4f * std::pow (20.0f, v); }

    /// A stereo reverb. The tail is added to whatever comes in.
    class Room final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            reverb.prepare (sampleRate);
            mixSmooth.setTimeConstant (sampleRate, 0.02);
            lastDecay = -1.0f;
            snap();
        }

        void reset() noexcept override { reverb.reset(); }
        void snap() noexcept override { mixSmooth.reset (1.2f * value (mix)); }
        bool isStereo() const noexcept override { return true; }

        void process (float* left, float* right, int n, const ProcessContext&) noexcept override
        {
            if (const float v = value (decay); v != lastDecay)
            {
                reverb.setDecay (decaySeconds (v));
                lastDecay = v;
            }

            for (int i = 0; i < n; ++i)
                send[(size_t) i] = 0.5f * (left[i] + right[i]);
            reverb.process (send.data(), wetLeft.data(), wetRight.data(), n);

            const float target = 1.2f * value (mix);
            for (int i = 0; i < n; ++i)
            {
                const float g = mixSmooth.process (target);
                left[i] += g * wetLeft[(size_t) i];
                right[i] += g * wetRight[(size_t) i];
            }
        }

    private:
        Reverb reverb;
        OnePole mixSmooth;
        float lastDecay = -1.0f;
        std::array<float, (size_t) maxProcessSize> send {}, wetLeft {}, wetRight {};
    };
}

const BlockType& reverb()
{
    static const BlockType type = []
    {
        BlockType made = {
            "reverb", "Reverb", "Reverb",
            { { "decay", "Decay", 0.35f, [] (float v)
                {
                    char text[16];
                    std::snprintf (text, sizeof (text), "%.1f s", (double) decaySeconds (v));
                    return std::string (text);
                } },
              { "mix", "Mix", 0.25f, readings::percent } },
            nullptr, {},
            [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Room>(); },
        };
        made.scope.rings = true;
        return made;
    }();
    return type;
}

} // namespace guitarrero::blocks
