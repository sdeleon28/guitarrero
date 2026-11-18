#include "Blocks.h"

#include "guitarrero/Biquad.h"
#include "guitarrero/Delay.h"

namespace guitarrero::blocks
{

namespace
{
    enum { time = 0, feedback, mix };

    /// The note lengths the repeats can be set to.
    struct Note { const char* name; double beats; };
    constexpr Note notes[] = { { "1/32", 0.125 }, { "1/16", 0.25 }, { "1/8T", 1.0 / 3.0 }, { "1/8", 0.5 }, { "1/4T", 2.0 / 3.0 },
                               { "1/8.", 0.75 }, { "1/4", 1.0 }, { "1/4.", 1.5 }, { "1/2", 2.0 } };
    constexpr int numNotes = (int) (sizeof (notes) / sizeof (notes[0]));

    /// A stereo delay whose repeats come a note length apart at the song's tempo. They
    /// are added to whatever comes in.
    class Echo final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            sr = sampleRate;
            delay.prepare (sampleRate);
            mixSmooth.setTimeConstant (sampleRate, 0.02);
            lastSeconds = lastFeedback = -1.0f;
            snap();
        }

        void reset() noexcept override { delay.reset(); }

        void snap() noexcept override
        {
            mixSmooth.reset (0.8f * value (mix));
            settled = false;
        }

        bool isStereo() const noexcept override { return true; }

        void process (float* left, float* right, int n, const ProcessContext& context) noexcept override
        {
            const auto seconds = (float) (notes[stepOf (value (time), numNotes)].beats * context.secondsPerBeat (sr));
            const float f = value (feedback);
            if (seconds != lastSeconds || f != lastFeedback)
            {
                delay.setParams (seconds, 0.85f * f);
                lastSeconds = seconds;
                lastFeedback = f;
            }
            if (! settled)
            {
                // Nothing is ringing yet, so the time is taken up at once instead of gliding there.
                delay.snapTime();
                settled = true;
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
        double sr = 48000.0;
        float lastSeconds = -1.0f, lastFeedback = -1.0f;
        bool settled = false;
        std::array<float, (size_t) maxProcessSize> send {}, wetLeft {}, wetRight {};
    };
}

const BlockType& delay()
{
    static const BlockType type = []
    {
        BlockType made = {
            "delay", "Delay", "Delay",
            { { "time", "Time", 0.625f, [] (float v) { return std::string (notes[stepOf (v, numNotes)].name); }, numNotes },
              { "feedback", "Repeats", 0.3f, readings::percent },
              { "mix", "Mix", 0.25f, readings::percent } },
            nullptr, {},
            [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Echo>(); },
        };
        made.scope.rings = true;
        return made;
    }();
    return type;
}

} // namespace guitarrero::blocks
