#include "Blocks.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>

#include "guitarrero/Biquad.h"

namespace guitarrero::blocks
{

namespace
{
    enum { mode = 0, cutoff, resonance, mix };
    enum { lowPass = 0, bandPass, highPass, numModes };

    constexpr double pi = 3.14159265358979323846;
    constexpr const char* modeNames[numModes] = { "Low pass", "Band pass", "High pass" };

    float cutoffHz (float v) { return 40.0f * std::pow (400.0f, v); }      // 40 Hz .. 16 kHz
    float filterQ (float v)  { return 0.5f * std::pow (30.0f, v); }        // 0.5 .. 15

    /// What the filter passes is turned down as the resonance rises, so that its peak does
    /// not jump out far above the rest.
    float makeUp (float q) { return 1.0f / std::sqrt (std::max (1.0f, q)); }

    /// A resonant filter of the kind a synthesiser has: low pass, band pass or high pass at a
    /// cutoff that can be swept as fast as an LFO likes without zipping or blowing up.
    class Filter final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            sr = sampleRate;
            cutoffSmooth.setTimeConstant (sampleRate, 0.002);
            for (auto* s : { &resonanceSmooth, &mixSmooth })
                s->setTimeConstant (sampleRate, 0.02);
            reset();
            snap();
        }

        void reset() noexcept override { s1 = s2 = 0.0f; }

        void snap() noexcept override
        {
            cutoffSmooth.reset (value (cutoff));
            publish (0, value (cutoff));
            resonanceSmooth.reset (value (resonance));
            mixSmooth.reset (value (mix));
        }

        void process (float* left, float*, int n, const ProcessContext&) noexcept override
        {
            const int m = stepOf (value (mode), numModes);
            const float cutoffTarget = value (cutoff), resonanceTarget = value (resonance), mixTarget = value (mix);
            const double highest = 0.45 * sr;
            float where = cutoffTarget;

            for (int i = 0; i < n; ++i)
            {
                const float x = left[i];
                where = cutoffSmooth.process (cutoffTarget);
                const float q = filterQ (resonanceSmooth.process (resonanceTarget));

                // A state variable filter in the form that stays stable however fast it is moved.
                const float g = (float) std::tan (pi * std::min ((double) cutoffHz (where), highest) / sr);
                const float k = 1.0f / q;
                const float high = (x - (k + g) * s1 - s2) / (1.0f + k * g + g * g);
                const float band = g * high + s1;
                s1 = g * high + band;
                const float low = g * band + s2;
                s2 = g * band + low;

                const float wet = m == lowPass ? low * makeUp (q) : m == highPass ? high * makeUp (q) : band * k;
                const float mixNow = mixSmooth.process (mixTarget);
                left[i] = x + mixNow * (wet - x);
            }

            // Where the cutoff is now, the LFO's push and all, for the interface to draw.
            if (n > 0)
                publish (0, where);
        }

    private:
        double sr = 48000.0;
        float s1 = 0.0f, s2 = 0.0f;
        OnePole cutoffSmooth, resonanceSmooth, mixSmooth;
    };
}

const BlockType& filter()
{
    static const BlockType type = []
    {
        BlockType made = {
            "filter", "Filter", "Filter",
            { { "mode", "Type", 0.0f, [] (float v) { return std::string (modeNames[stepOf (v, numModes)]); }, numModes },
              { "cutoff", "Cutoff", 0.5f, [] (float v)
                {
                    const float hz = cutoffHz (v);
                    if (hz < 1000.0f)
                        return std::to_string ((int) std::lround (hz)) + " Hz";
                    char text[16];
                    std::snprintf (text, sizeof (text), "%.1f kHz", (double) hz / 1000.0);
                    return std::string (text);
                } },
              { "resonance", "Resonance", 0.3f, readings::zeroToTen },
              { "mix", "Mix", 1.0f, readings::percent } },
            nullptr, {},
            [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Filter>(); },
        };
        made.scope.spectrum = true;
        made.scope.response = [] (const float* params, const float* readouts, double hz)
        {
            // The analogue filter the block is modelled on, at where the cutoff stands, mixed as the block mixes it.
            const int m = stepOf (params[mode], numModes);
            const double r = hz / (double) cutoffHz (std::clamp (readouts[0], 0.0f, 1.0f));
            const double q = (double) filterQ (params[resonance]), wetMix = (double) params[mix];
            const std::complex<double> s (0.0, r), den = 1.0 + s / q + s * s;
            const std::complex<double> wet = m == lowPass ? (double) makeUp ((float) q) / den
                                           : m == highPass ? (double) makeUp ((float) q) * s * s / den
                                                           : (s / q) / den;
            const double level = std::abs ((1.0 - wetMix) + wetMix * wet);
            return (float) (20.0 * std::log10 (std::max (level, 1.0e-6)));
        };
        return made;
    }();
    return type;
}

} // namespace guitarrero::blocks
