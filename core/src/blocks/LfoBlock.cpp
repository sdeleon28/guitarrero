#include "Blocks.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "guitarrero/Lfo.h"

namespace guitarrero
{

namespace lfo
{
    namespace
    {
        constexpr double pi = 3.14159265358979323846;

        struct Length { const char* name; double beats; };
        constexpr Length lengths[numLengths] = { { "Free", 0.0 }, { "2 bars", 8.0 }, { "1 bar", 4.0 }, { "1/2", 2.0 }, { "1/4", 1.0 },
                                                 { "1/4T", 2.0 / 3.0 }, { "1/8", 0.5 }, { "1/8T", 1.0 / 3.0 }, { "1/16", 0.25 }, { "1/32", 0.125 } };
        constexpr const char* shapes[numShapes] = { "Sine", "Triangle", "Square", "Ramp up", "Ramp down", "Random", "Drift" };

        /// A place 0..1 for a cycle, the same every time for the same cycle, so that a random
        /// LFO tied to the song moves the same way each time the song comes round.
        float placeFor (std::int64_t cycle) noexcept
        {
            auto x = (std::uint32_t) ((std::uint64_t) cycle * 0x9E3779B97F4A7C15ull >> 32);
            x ^= x >> 16;
            x *= 0x7feb352du;
            x ^= x >> 15;
            x *= 0x846ca68bu;
            x ^= x >> 16;
            return (float) ((double) x / 4294967295.0);
        }
    }

    float drawnWave (const float* points, double cycles) noexcept
    {
        const double place = (cycles - std::floor (cycles)) * numPoints;
        const int at = std::clamp ((int) place, 0, numPoints - 1);
        const auto t = (float) (place - at);
        const float a = std::clamp (points[at], 0.0f, 1.0f), b = std::clamp (points[(at + 1) % numPoints], 0.0f, 1.0f);
        return a + (b - a) * t;
    }

    float defaultPoint (int point) noexcept { return 0.5f - 0.5f * (float) std::cos (2.0 * pi * point / numPoints); }

    const char* shapeName (int shape) noexcept { return shapes[std::clamp (shape, 0, numShapes - 1)]; }
    const char* lengthName (int length) noexcept { return lengths[std::clamp (length, 0, numLengths - 1)].name; }
    double lengthBeats (int length) noexcept { return lengths[std::clamp (length, 0, numLengths - 1)].beats; }
    float rateHz (float value) noexcept { return 0.05f * std::pow (400.0f, std::clamp (value, 0.0f, 1.0f)); }

    float wave (int shape, double cycles) noexcept
    {
        const double whole = std::floor (cycles);
        const auto p = (float) (cycles - whole);
        switch (shape)
        {
            case sine:      return 0.5f - 0.5f * (float) std::cos (2.0 * pi * p);
            case triangle:  return p < 0.5f ? 2.0f * p : 2.0f - 2.0f * p;
            case square:    return p < 0.5f ? 0.0f : 1.0f;
            case rampUp:    return p;
            case rampDown:  return 1.0f - p;
            case random:    return placeFor ((std::int64_t) whole);
            case drift:
            {
                const float from = placeFor ((std::int64_t) whole - 1), to = placeFor ((std::int64_t) whole);
                return from + (to - from) * (0.5f - 0.5f * (float) std::cos (pi * p));
            }
            default:        return 0.0f;
        }
    }
}

namespace blocks
{

namespace
{
    enum { shape = 0, length, rate, depth, phase, size, slide, amount1, start1 = amount1 + maxRoutes, drawn = start1 + maxRoutes, point1 };

    /// An LFO: leaves the sound alone and moves other controls of the tone back and forth,
    /// each over a range of its own around where it is set, from its route's start to its
    /// end (amount). The wave goes from the start of every range to its end; Size stretches
    /// or squeezes how far along the ranges it goes and Offset slides it along them, for all
    /// of them at once. Depth then says how much of it all is heard, none leaving every
    /// control where it is set.
    ///
    /// Tied to a note length, its cycles are counted from the start of the song, so that it
    /// moves the same way at the same bar every time; free, it runs at a rate of its own.
    class Lfo final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            sr = sampleRate;
            reset();
        }

        void reset() noexcept override { ownCycles = 0.0; }

        void process (float*, float*, int, const ProcessContext&) noexcept override {}

        void modulate (int n, const ProcessContext& context) noexcept override
        {
            const double beats = lfo::lengthBeats (stepOf (value (length), lfo::numLengths));
            double cycles = 0.0;
            if (beats > 0.0 && context.beatsPerSample > 0.0)
            {
                cycles = context.beat / beats;
            }
            else
            {
                cycles = ownCycles;
                const double perSecond = beats > 0.0 ? 1.0 / (beats * context.secondsPerBeat (sr)) : (double) lfo::rateHz (value (rate));
                ownCycles += (double) n * perSecond / sr;
                if (ownCycles > 1.0e6)
                    ownCycles -= 1.0e6;
            }
            cycles += (double) value (phase);

            const int s = stepOf (value (shape), lfo::numShapes);
            float out = 0.0f;
            if (value (drawn) > 0.5f)
            {
                float points[lfo::numPoints];
                for (int i = 0; i < lfo::numPoints; ++i)
                    points[i] = value (point1 + i);
                out = lfo::drawnWave (points, cycles);
            }
            else
            {
                out = lfo::wave (s, cycles);
            }
            along = 2.0f * value (slide) - 1.0f + 2.0f * value (size) * out;
            depthNow = value (depth);

            publish (0, (float) std::fmod (cycles, 4096.0));
            publish (1, out);
        }

        float push (int route) const noexcept override
        {
            if (route < 0 || route >= maxRoutes)
                return 0.0f;
            const float from = 2.0f * value (start1 + route) - 1.0f, to = 2.0f * value (amount1 + route) - 1.0f;
            return depthNow * (from + (to - from) * along);
        }

    private:
        double sr = 48000.0, ownCycles = 0.0;
        float along = 0.0f, depthNow = 0.0f;     // how far along every range, 0 its start and 1 its end
    };

    std::string amountText (float v)
    {
        const int percent = (int) std::lround ((2.0f * v - 1.0f) * 100.0f);
        return (percent > 0 ? "+" : "") + std::to_string (percent) + "%";
    }
}

const BlockType& lfo()
{
    static const BlockType type = []
    {
        BlockType made = {
            "lfo", "LFO", "Modulation",
            { { "shape", "Shape", 0.0f, [] (float v) { return std::string (lfo::shapeName (stepOf (v, lfo::numShapes))); }, lfo::numShapes },
              { "length", "Cycle", stepValue (2, lfo::numLengths), [] (float v) { return std::string (lfo::lengthName (stepOf (v, lfo::numLengths))); }, lfo::numLengths },
              { "rate", "Free rate", 0.45f, [] (float v)
                {
                    char text[16];
                    const float hz = lfo::rateHz (v);
                    std::snprintf (text, sizeof (text), hz < 1.0f ? "%.2f Hz" : "%.1f Hz", (double) hz);
                    return std::string (text);
                } },
              { "depth", "Depth", 1.0f, readings::percent },
              { "phase", "Phase", 0.0f, [] (float v) { return std::to_string ((int) std::lround (v * 360.0f)) + "°"; } },
              { "size", "Size", 0.5f, [] (float v) { return std::to_string ((int) std::lround (v * 200.0f)) + "%"; } },
              { "offset", "Offset", 0.5f, amountText },
              { "amount1", "To 1", 0.5f, amountText },
              { "amount2", "To 2", 0.5f, amountText },
              { "amount3", "To 3", 0.5f, amountText },
              { "amount4", "To 4", 0.5f, amountText },
              { "start1", "From 1", 0.5f, amountText },
              { "start2", "From 2", 0.5f, amountText },
              { "start3", "From 3", 0.5f, amountText },
              { "start4", "From 4", 0.5f, amountText },
              { "drawn", "Drawn", 0.0f, [] (float v) { return std::string (v > 0.5f ? "Drawn" : "Shape"); }, 2 } },
            nullptr, {},
            [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Lfo>(); },
        };
        made.routes = maxRoutes;
        // The points of a drawn wave, set by drawing on the LFO's picture, not by bars.
        static const char* const ids[lfo::numPoints] = { "point1", "point2", "point3", "point4", "point5", "point6", "point7", "point8",
                                                          "point9", "point10", "point11", "point12", "point13", "point14", "point15", "point16" };
        for (int i = 0; i < lfo::numPoints; ++i)
            made.params.push_back ({ ids[i], ids[i], lfo::defaultPoint (i), readings::percent });
        return made;
    }();
    return type;
}

} // namespace blocks

} // namespace guitarrero
