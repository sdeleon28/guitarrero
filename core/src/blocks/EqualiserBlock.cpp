#include "Blocks.h"

#include <algorithm>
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

const BlockType& equaliser()
{
    static const BlockType type = {
        "eq", "EQ", "EQ",
        { { "lowCut", "Low cut", 0.25f, [] (float v) { return hertz (lowCutHz (v)); } },
          { "mid", "Mid", 0.5f, [] (float v) { return readings::decibels (-12.0f + 24.0f * v); } },
          { "midFreq", "Mid at", 0.5f, [] (float v) { return hertz (midHz (v)); } },
          { "highCut", "High cut", 1.0f, [] (float v) { return hertz (highCutHz (v)); } } },
        nullptr, {},
        [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Eq>(); },
    };
    return type;
}

} // namespace divague::blocks
