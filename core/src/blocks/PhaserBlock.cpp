#include "Blocks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>

#include "guitarrero/Biquad.h"

namespace guitarrero::blocks
{

namespace
{
    enum { position = 0, feedback, stages, mix };

    constexpr double pi = 3.14159265358979323846;
    constexpr int stageCounts[] = { 4, 6, 8, 12 };
    constexpr int numStageCounts = (int) (sizeof (stageCounts) / sizeof (stageCounts[0]));
    constexpr int mostStages = 12;

    float notchHz (float v) { return 120.0f * std::pow (40.0f, v); }      // 120 Hz .. 4.8 kHz
    float feedbackOf (float v) { return 0.85f * v; }

    /// Mixing the guitar with a copy that is turned by a ring of all-pass stages cuts notches
    /// where the two cancel, and loses about 3 dB on average at an even mix: made up here.
    float makeUp (float m) { return 1.0f + 0.414f * 4.0f * m * (1.0f - m); }

    /// A phaser without a sweep of its own: Position sets where its first notch sits, and an LFO
    /// moving it makes it sweep, at whatever speed and in whatever shape the LFO has.
    class Phaser final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            sr = sampleRate;
            positionSmooth.setTimeConstant (sampleRate, 0.002);
            for (auto* s : { &feedbackSmooth, &mixSmooth })
                s->setTimeConstant (sampleRate, 0.02);
            for (int count = 1; count <= mostStages; ++count)
                spread[(size_t) count] = std::tan (pi / (2.0 * count));
            reset();
            snap();
        }

        void reset() noexcept override
        {
            state.fill (0.0f);
            last = 0.0f;
        }

        void snap() noexcept override
        {
            positionSmooth.reset (value (position));
            publish (0, value (position));
            feedbackSmooth.reset (value (feedback));
            mixSmooth.reset (value (mix));
        }

        void process (float* left, float*, int n, const ProcessContext&) noexcept override
        {
            const int count = stageCounts[stepOf (value (stages), numStageCounts)];
            const float positionTarget = value (position), feedbackTarget = value (feedback), mixTarget = value (mix);
            float where = positionTarget;

            for (int i = 0; i < n; ++i)
            {
                const float x = left[i];
                where = positionSmooth.process (positionTarget);
                // Each stage tuned to turn the copy by half a turn shared between them at Position,
                // so that the first notch falls there.
                const auto t = (float) (std::tan (pi * std::min ((double) notchHz (where), 0.45 * sr) / sr) / spread[(size_t) count]);
                const float a = (t - 1.0f) / (t + 1.0f);

                float y = x + feedbackOf (feedbackSmooth.process (feedbackTarget)) * last;
                for (int s = 0; s < count; ++s)
                {
                    const float out = a * y + state[(size_t) s];
                    state[(size_t) s] = y - a * out;
                    y = out;
                }
                last = std::clamp (y, -4.0f, 4.0f);

                const float m = mixSmooth.process (mixTarget);
                left[i] = makeUp (m) * (x + m * (y - x));
            }

            if (n > 0)
                publish (0, where);
        }

    private:
        double sr = 48000.0;
        std::array<float, (size_t) mostStages> state {};
        std::array<double, (size_t) mostStages + 1> spread {};
        float last = 0.0f;
        OnePole positionSmooth, feedbackSmooth, mixSmooth;
    };
}

const BlockType& phaser()
{
    static const BlockType type = []
    {
        BlockType made = {
            "phaser", "Phaser", "Modulation",
            { { "position", "Position", 0.3f, [] (float v) { return std::to_string ((int) std::lround (notchHz (v))) + " Hz"; } },
              { "feedback", "Feedback", 0.4f, readings::percent },
              { "stages", "Stages", stepValue (0, numStageCounts), [] (float v) { return std::to_string (stageCounts[stepOf (v, numStageCounts)]); },
                numStageCounts },
              { "mix", "Mix", 0.5f, readings::percent } },
            nullptr, {},
            [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Phaser>(); },
        };
        made.scope.spectrum = true;
        made.scope.response = [] (const float* params, const float* readouts, double hz)
        {
            const int count = stageCounts[stepOf (params[stages], numStageCounts)];
            const double r = hz / (double) notchHz (std::clamp (readouts[0], 0.0f, 1.0f)) * std::tan (pi / (2.0 * count));
            const std::complex<double> s (0.0, r), stage = (1.0 - s) / (1.0 + s);
            const std::complex<double> ring = std::pow (stage, count);
            const std::complex<double> turned = ring / (1.0 - (double) feedbackOf (params[feedback]) * ring);
            const double m = (double) params[mix];
            const double level = (double) makeUp ((float) m) * std::abs ((1.0 - m) + m * turned);
            return (float) (20.0 * std::log10 (std::max (level, 1.0e-6)));
        };
        return made;
    }();
    return type;
}

} // namespace guitarrero::blocks
