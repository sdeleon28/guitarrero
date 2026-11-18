#include "Blocks.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "guitarrero/Biquad.h"

namespace guitarrero::blocks
{

namespace
{
    enum { position = 0, peak, autoAmount, mix };

    constexpr double pi = 3.14159265358979323846;
    constexpr float heelHz = 350.0f, toeHz = 2200.0f;       // where the peak sits with the pedal back and forward

    float peakHz (float v) { return heelHz * std::pow (toeHz / heelHz, v); }
    float peakQ (float v)  { return 1.5f * std::pow (8.0f, v); }           // 1.5..12

    /// A wah: one resonant peak that moves up and down the middle of the guitar.
    ///
    /// The position can be parked, moved from the mod strip or a pedal like any control, or
    /// left to the playing: with Auto up, each note opens the peak by how hard it was played
    /// and lets it fall back as the note dies, which is what an envelope filter does.
    class Wah final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            sr = sampleRate;
            // Fast enough to follow a foot, slow enough not to zip.
            positionSmooth.setTimeConstant (sampleRate, 0.01);
            for (auto* s : { &peakSmooth, &autoSmooth, &mixSmooth })
                s->setTimeConstant (sampleRate, 0.02);
            attack = (float) (1.0 - std::exp (-1.0 / (0.008 * sampleRate)));
            release = (float) (1.0 - std::exp (-1.0 / (0.18 * sampleRate)));
            reset();
            snap();
        }

        void reset() noexcept override { s1 = s2 = 0.0f; envelope = 0.0f; }

        void snap() noexcept override
        {
            positionSmooth.reset (value (position));
            publish (0, value (position));
            peakSmooth.reset (value (peak));
            autoSmooth.reset (value (autoAmount));
            mixSmooth.reset (value (mix));
        }

        void process (float* left, float*, int n, const ProcessContext&) noexcept override
        {
            const float positionTarget = value (position), peakTarget = value (peak);
            const float autoTarget = value (autoAmount), mixTarget = value (mix);
            float where = 0.0f;

            for (int i = 0; i < n; ++i)
            {
                const float x = left[i];

                // How hard the guitar is being played, from 0 for a whisper (-46 dBFS) to 1 for a full strum (-6).
                const float level = std::fabs (x);
                envelope += (level > envelope ? attack : release) * (level - envelope);
                const float played = std::clamp ((gainToDb (envelope) + 46.0f) / 40.0f, 0.0f, 1.0f);

                where = std::min (1.0f, positionSmooth.process (positionTarget) + autoSmooth.process (autoTarget) * played);
                const float q = peakQ (peakSmooth.process (peakTarget));

                // A state variable filter that stays stable however fast its frequency is moved.
                const float g = (float) std::tan (pi * (double) peakHz (where) / sr);
                const float damping = 1.0f / q;
                const float high = (x - (damping + g) * s1 - s2) / (1.0f + damping * g + g * g);
                const float band = g * high + s1;
                s1 = g * high + band;
                const float low = g * band + s2;
                s2 = g * band + low;

                // The band alone, at the level a sharper peak needs to stay as loud as a broad one.
                const float wet = band * damping * std::sqrt (q);
                const float m = mixSmooth.process (mixTarget);
                left[i] = x + m * (wet - x);
            }

            // Where the peak is now, pedal and playing together, for the interface to draw.
            if (n > 0)
                publish (0, where);
        }

    private:
        double sr = 48000.0;
        float s1 = 0.0f, s2 = 0.0f, envelope = 0.0f;
        float attack = 1.0f, release = 1.0f;
        OnePole positionSmooth, peakSmooth, autoSmooth, mixSmooth;
    };
}

const BlockType& wah()
{
    static const BlockType type = []
    {
        BlockType made = {
        "wah", "Wah", "Filter",
        { { "position", "Position", 0.4f, [] (float v) { return std::to_string ((int) std::lround (peakHz (v))) + " Hz"; } },
          { "peak", "Peak", 0.55f, readings::zeroToTen },
          { "auto", "Auto", 0.0f, readings::percent },
          { "mix", "Mix", 1.0f, readings::percent } },
        nullptr, {},
        [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Wah>(); },
        };
        made.scope.spectrum = true;
        made.scope.response = [] (const float* params, const float* readouts, double hz)
        {
            // The band of the filter at where the peak stands, mixed with the guitar as the block mixes it.
            const double r = hz / (double) peakHz (std::clamp (readouts[0], 0.0f, 1.0f)), q = (double) peakQ (params[peak]), m = (double) params[mix];
            const double realDen = 1.0 - r * r, imagDen = r / q, den = realDen * realDen + imagDen * imagDen;
            const double wet = std::sqrt (q) / q;
            const double real = (1.0 - m) + m * wet * (r * imagDen) / den, imag = m * wet * (r * realDen) / den;
            return (float) (10.0 * std::log10 (std::max (real * real + imag * imag, 1.0e-12)));
        };
        return made;
    }();
    return type;
}

} // namespace guitarrero::blocks
