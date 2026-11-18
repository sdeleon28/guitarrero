#include "Blocks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

#include "guitarrero/Biquad.h"

namespace guitarrero::blocks
{

namespace
{
    enum { lowCut = 0, mid, midFreq, highCut };

    float lowCutHz (float v)  { return 20.0f * std::pow (20.0f, v); }
    float midHz (float v)     { return 200.0f * std::pow (20.0f, v); }
    float highCutHz (float v) { return 2000.0f * std::pow (10.0f, v); }

    // --- the graphic EQ ---------------------------------------------------------------

    constexpr int numBands = 10;
    constexpr double bandHz[numBands] = { 31.25, 62.5, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0 };
    constexpr int outputLevel = numBands;       // the control after the bands
    constexpr double bandQ = 1.41;              // an octave wide, so neighbouring faders join up

    float faderDb (float v) { return -12.0f + 24.0f * v; }

    /// Ten faders an octave apart, each 12 dB up or down, and a level to make up for what they add or take.
    class GraphicEq final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            sr = sampleRate;
            last.fill (-1.0f);
            smooth.setTimeConstant (sampleRate, 0.02);
            reset();
            snap();
        }

        void reset() noexcept override
        {
            for (auto& band : bands)
                band.reset();
        }

        void snap() noexcept override { smooth.reset (dbToGain (faderDb (value (outputLevel)))); }

        void process (float* left, float*, int n, const ProcessContext&) noexcept override
        {
            for (int b = 0; b < numBands; ++b)
            {
                if (const float v = value (b); v != last[(size_t) b])
                {
                    bands[(size_t) b].setPeak (sr, std::min (0.45 * sr, bandHz[b]), bandQ, faderDb (v));
                    last[(size_t) b] = v;
                }
                bands[(size_t) b].processBlock (left, n);
            }

            const float target = dbToGain (faderDb (value (outputLevel)));
            for (int i = 0; i < n; ++i)
                left[i] *= smooth.process (target);
        }

    private:
        double sr = 48000.0;
        std::array<Biquad, (size_t) numBands> bands;
        std::array<float, (size_t) numBands> last {};
        OnePole smooth;
    };

    std::string faderText (float v) { return readings::decibels (faderDb (v)); }

    // --- the EQ before it ---------------------------------------------------------------

    /// Three moves that fit a guitar into a mix: trim the lows, trim the highs, push or pull the mids.
    class Eq final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            sr = sampleRate;
            lastLow = lastMid = lastFreq = lastHigh = -1.0f;
            reset();
        }

        void reset() noexcept override
        {
            for (auto* filter : { &low, &band, &high })
                filter->reset();
        }

        void process (float* left, float*, int n, const ProcessContext&) noexcept override
        {
            if (const float v = value (lowCut); v != lastLow)
            {
                low.setHighPass (sr, lowCutHz (v));
                lastLow = v;
            }
            if (const float g = value (mid), f = value (midFreq); g != lastMid || f != lastFreq)
            {
                band.setPeak (sr, midHz (f), 1.0, -12.0 + 24.0 * g);
                lastMid = g;
                lastFreq = f;
            }
            if (const float v = value (highCut); v != lastHigh)
            {
                high.setLowPass (sr, std::min (0.45 * sr, (double) highCutHz (v)));
                lastHigh = v;
            }

            low.processBlock (left, n);
            band.processBlock (left, n);
            high.processBlock (left, n);
        }

    private:
        double sr = 48000.0;
        Biquad low, band, high;
        float lastLow = -1.0f, lastMid = -1.0f, lastFreq = -1.0f, lastHigh = -1.0f;
    };

    std::string hertz (float hz)
    {
        char text[24];
        if (hz >= 1000.0f)
            std::snprintf (text, sizeof (text), "%.1f kHz", (double) hz / 1000.0);
        else
            std::snprintf (text, sizeof (text), "%d Hz", (int) std::lround (hz));
        return text;
    }
}

namespace
{
    const char* const faderIds[numBands] = { "hz31", "hz62", "hz125", "hz250", "hz500", "k1", "k2", "k4", "k8", "k16" };

    float oldSetting (const std::map<std::string, float>& params, const char* id, float fallback)
    {
        const auto found = params.find (id);
        return found != params.end() ? std::clamp (found->second, 0.0f, 1.0f) : fallback;
    }
}

std::map<std::string, float> graphicEqMatching (const std::map<std::string, float>& old)
{
    // The curve to follow, in dB over the range a guitar rig is heard in. What a cut removes
    // entirely is out of ten faders' reach, and chasing it would bend the part that is heard.
    constexpr double fs = 48000.0;
    constexpr int points = 72;
    constexpr double deepest = -18.0;

    Biquad low, band, high;
    low.setHighPass (fs, lowCutHz (oldSetting (old, "lowCut", 0.25f)));
    band.setPeak (fs, midHz (oldSetting (old, "midFreq", 0.5f)), 1.0, -12.0 + 24.0 * oldSetting (old, "mid", 0.5f));
    high.setLowPass (fs, std::min (0.45 * fs, (double) highCutHz (oldSetting (old, "highCut", 1.0f))));

    const auto decibels = [] (double magnitude) { return 20.0 * std::log10 (std::max (magnitude, 1.0e-6)); };
    double hz[points], target[points];
    for (int i = 0; i < points; ++i)
    {
        hz[i] = 25.0 * std::pow (16000.0 / 25.0, (double) i / (double) (points - 1));
        target[i] = std::max (deepest, decibels (low.magnitudeAt (fs, hz[i]) * band.magnitudeAt (fs, hz[i]) * high.magnitudeAt (fs, hz[i])));
    }

    // What each fader does, one at a time; faders in series add up in dB.
    double shape[numBands][points], part[numBands][points] = {};
    const auto curveOf = [&] (int b, double db, double* out)
    {
        Biquad peak;
        peak.setPeak (fs, bandHz[b], bandQ, db);
        for (int i = 0; i < points; ++i)
            out[i] = decibels (peak.magnitudeAt (fs, hz[i]));
    };
    for (int b = 0; b < numBands; ++b)
    {
        curveOf (b, 6.0, shape[b]);
        for (double& s : shape[b])
            s /= 6.0;
    }

    // Least squares, a fader at a time, each taking up what the others have left over.
    double db[numBands] = {};
    for (int sweep = 0; sweep < 24; ++sweep)
    {
        for (int b = 0; b < numBands; ++b)
        {
            double along = 0.0, size = 0.0;
            for (int i = 0; i < points; ++i)
            {
                double now = 0.0;
                for (int other = 0; other < numBands; ++other)
                    now += part[other][i];
                along += shape[b][i] * (target[i] - now);
                size += shape[b][i] * shape[b][i];
            }
            db[b] = std::clamp (db[b] + along / size, -12.0, 12.0);
            curveOf (b, db[b], part[b]);
        }
    }

    std::map<std::string, float> faders;
    for (int b = 0; b < numBands; ++b)
        faders[faderIds[b]] = (float) ((std::round (db[b] * 2.0) / 2.0 + 12.0) / 24.0);     // to the half dB
    return faders;
}

std::string graphicEqFaderNearMid (const std::map<std::string, float>& old)
{
    const double mid = midHz (oldSetting (old, "midFreq", 0.5f));
    int nearest = 0;
    for (int b = 1; b < numBands; ++b)
        if (std::fabs (std::log (bandHz[b] / mid)) < std::fabs (std::log (bandHz[nearest] / mid)))
            nearest = b;
    return faderIds[nearest];
}

const BlockType& graphicEqualiser()
{
    static const BlockType type = []
    {
        BlockType made = {
        "geq", "EQ", "EQ",
        { { "hz31", "31", 0.5f, faderText },
          { "hz62", "62", 0.5f, faderText },
          { "hz125", "125", 0.5f, faderText },
          { "hz250", "250", 0.5f, faderText },
          { "hz500", "500", 0.5f, faderText },
          { "k1", "1k", 0.5f, faderText },
          { "k2", "2k", 0.5f, faderText },
          { "k4", "4k", 0.5f, faderText },
          { "k8", "8k", 0.5f, faderText },
          { "k16", "16k", 0.5f, faderText },
          { "level", "Level", 0.5f, faderText } },
        nullptr, {},
        [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<GraphicEq>(); },
        true,
        };
        made.scope.spectrum = true;
        made.scope.response = [] (const float* params, const float*, double hz)
        {
            // The faders one after another, as the block runs them, and its level.
            constexpr double fs = 48000.0;
            double db = (double) faderDb (params[outputLevel]);
            for (int b = 0; b < numBands; ++b)
            {
                Biquad band;
                band.setPeak (fs, bandHz[b], bandQ, (double) faderDb (params[b]));
                db += 20.0 * std::log10 (std::max (band.magnitudeAt (fs, hz), 1.0e-6));
            }
            return (float) db;
        };
        return made;
    }();
    return type;
}

const BlockType& equaliser()
{
    static const BlockType type = []
    {
        BlockType made = {
        "eq", "Old EQ", "EQ",
        { { "lowCut", "Low cut", 0.25f, [] (float v) { return hertz (lowCutHz (v)); } },
          { "mid", "Mid", 0.5f, [] (float v) { return readings::decibels (-12.0f + 24.0f * v); } },
          { "midFreq", "Mid at", 0.5f, [] (float v) { return hertz (midHz (v)); } },
          { "highCut", "High cut", 1.0f, [] (float v) { return hertz (highCutHz (v)); } } },
        nullptr, {},
        [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Eq>(); },
        false, true,
        };
        made.scope.spectrum = true;
        made.scope.response = [] (const float* params, const float*, double hz)
        {
            constexpr double fs = 48000.0;
            Biquad low, band, high;
            low.setHighPass (fs, lowCutHz (params[lowCut]));
            band.setPeak (fs, midHz (params[midFreq]), 1.0, -12.0 + 24.0 * params[mid]);
            high.setLowPass (fs, std::min (0.45 * fs, (double) highCutHz (params[highCut])));
            return (float) (20.0 * std::log10 (std::max (low.magnitudeAt (fs, hz) * band.magnitudeAt (fs, hz) * high.magnitudeAt (fs, hz), 1.0e-6)));
        };
        return made;
    }();
    return type;
}

} // namespace guitarrero::blocks
