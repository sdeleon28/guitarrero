#include "Blocks.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "guitarrero/Biquad.h"
#include "guitarrero/OctaveShifter.h"

namespace guitarrero::blocks
{

namespace
{
    enum { mix = 0 };

    constexpr double halfPi = 1.57079632679489661923;

    /// The guitar an octave down or up, chords and all: a downtuner turns a guitar into a
    /// baritone or a bass, an uptuner into the high strings of a twelve-string. Fully up, Mix
    /// is the guitar moved; below that, the guitar comes back under it, as an octave pedal.
    class Octave final : public Block
    {
    public:
        explicit Octave (OctaveShifter::Direction d) : direction (d) {}

        void prepare (double sampleRate) override
        {
            shifter.prepare (sampleRate, direction);
            mixSmooth.setTimeConstant (sampleRate, 0.02);
            snap();
        }

        void reset() noexcept override { shifter.reset(); }
        void snap() noexcept override { mixSmooth.reset (value (mix)); }

        void process (float* left, float*, int n, const ProcessContext&) noexcept override
        {
            std::copy (left, left + n, dry.begin());
            shifter.process (left, n);

            // The two are different notes, so they add up in power: keep the sum as loud as either.
            const float target = value (mix);
            for (int i = 0; i < n; ++i)
            {
                const double m = (double) mixSmooth.process (target) * halfPi;
                left[i] = (float) std::cos (m) * dry[(size_t) i] + (float) std::sin (m) * left[i];
            }
        }

    private:
        const OctaveShifter::Direction direction;
        OctaveShifter shifter;
        OnePole mixSmooth;
        std::array<float, (size_t) maxProcessSize> dry {};
    };

    BlockType octaveType (const char* id, const char* name, OctaveShifter::Direction direction)
    {
        return {
            id, name, "Pitch",
            { { "mix", "Mix", 1.0f, readings::percent } },
            nullptr, {},
            direction == OctaveShifter::Direction::down
                ? [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Octave> (OctaveShifter::Direction::down); }
                : [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Octave> (OctaveShifter::Direction::up); },
        };
    }
}

const BlockType& downtuner()
{
    static const BlockType type = octaveType ("downtuner", "Downtuner", OctaveShifter::Direction::down);
    return type;
}

const BlockType& uptuner()
{
    static const BlockType type = octaveType ("uptuner", "Uptuner", OctaveShifter::Direction::up);
    return type;
}

} // namespace guitarrero::blocks
