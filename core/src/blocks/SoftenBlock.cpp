#include "Blocks.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "divague/Biquad.h"

namespace divague::blocks
{

namespace
{
    enum { amount = 0, time };

    float riseSeconds (float v) { return 0.002f * std::pow (20.0f, v); }      // 2..40 ms

    /// Takes the attack off each note: the pick's click and the jump in level behind it.
    ///
    /// A compressor cannot do this, since it turns the whole note down by what its attack
    /// asks for. Here two envelopes follow the guitar, one that jumps with every note and
    /// one that is only allowed to rise slowly, and the note is turned down by how far the
    /// slow one is behind. Once it has caught up, and all the way down the note's decay,
    /// the guitar passes untouched.
    class Softener final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            sr = sampleRate;
            fall = (float) std::exp (-1.0 / (0.12 * sampleRate));
            amountSmooth.setTimeConstant (sampleRate, 0.02);
            lastTime = -1.0f;
            reset();
            snap();
        }

        void reset() noexcept override { quick = slow = 0.0f; }
        void snap() noexcept override { amountSmooth.reset (value (amount)); }

        void process (float* left, float*, int n, const ProcessContext&) noexcept override
        {
            if (const float v = value (time); v != lastTime)
            {
                rise = (float) (1.0 - std::exp (-1.0 / ((double) riseSeconds (v) * sr)));
                lastTime = v;
            }

            const float target = value (amount);
            for (int i = 0; i < n; ++i)
            {
                // The level of the note right now: up at once, down slowly enough to ride over its cycles.
                quick = std::max (std::fabs (left[i]), quick * fall);
                // The level it is allowed to have reached: never ahead of the note, and a while behind a new one.
                slow = std::min (quick, slow + rise * (quick - slow));

                const float behind = (slow + silence) / (quick + silence);     // 1 when caught up, towards 0 at an attack
                left[i] *= std::pow (behind, amountSmooth.process (target));
            }
        }

    private:
        static constexpr float silence = 1.0e-5f;    // below this there is no note to soften

        double sr = 48000.0;
        float fall = 0.0f, rise = 1.0f;
        float quick = 0.0f, slow = 0.0f;
        float lastTime = -1.0f;
        OnePole amountSmooth;
    };
}

const BlockType& soften()
{
    static const BlockType type = {
        "soften", "Soften", "Dynamics",
        { { "amount", "Soften", 0.5f, readings::percent },
          { "time", "Time", 0.5f, [] (float v)
            {
                char text[16];
                std::snprintf (text, sizeof (text), "%.0f ms", (double) riseSeconds (v) * 1000.0);
                return std::string (text);
            } } },
        nullptr, {},
        [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Softener>(); },
    };
    return type;
}

} // namespace divague::blocks
