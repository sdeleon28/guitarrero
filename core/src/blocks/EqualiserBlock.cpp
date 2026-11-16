#include "Blocks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

#include "divague/Biquad.h"

namespace divague::blocks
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

const BlockType& graphicEqualiser()
{
    static const BlockType type = {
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
    return type;
}

const BlockType& equaliser()
{
    static const BlockType type = {
        "eq", "Old EQ", "EQ",
        { { "lowCut", "Low cut", 0.25f, [] (float v) { return hertz (lowCutHz (v)); } },
          { "mid", "Mid", 0.5f, [] (float v) { return readings::decibels (-12.0f + 24.0f * v); } },
          { "midFreq", "Mid at", 0.5f, [] (float v) { return hertz (midHz (v)); } },
          { "highCut", "High cut", 1.0f, [] (float v) { return hertz (highCutHz (v)); } } },
        nullptr, {},
        [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Eq>(); },
        false, true,
    };
    return type;
}

} // namespace divague::blocks
