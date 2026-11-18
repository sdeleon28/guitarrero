#include "Blocks.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "guitarrero/Biquad.h"
#include "guitarrero/PitchShifter.h"

namespace guitarrero::blocks
{

namespace
{
    constexpr double halfPi = 1.57079632679489661923;
    constexpr int shiftSteps = 2 * PitchShifter::maxSemitones + 1;     // -12..12

    int semitonesFor (float v) noexcept { return stepOf (v, shiftSteps) - PitchShifter::maxSemitones; }

    std::string semitoneText (float v)
    {
        const int n = semitonesFor (v);
        return (n > 0 ? "+" : "") + std::to_string (n) + " st";
    }

    /// The guitar moved by a number of semitones, up to an octave either way, chords and all:
    /// down for a baritone or a bass, or to play a song in a lower tuning; up for the high
    /// strings of a twelve-string. Fully up, Mix is the guitar moved; below that, the guitar
    /// comes back under it, as an octave or harmony pedal. At 0 the guitar goes through as it is.
    class Transpose final : public Block
    {
    public:
        /// A fixed shift is for the blocks this one replaced, whose only control is Mix.
        explicit Transpose (int fixedShift = 0) : fixed (fixedShift) {}

        void prepare (double sampleRate) override
        {
            shifter.prepare (sampleRate);
            wetSmooth.setTimeConstant (sampleRate, 0.02);
            idle = true;
            snap();
        }

        void reset() noexcept override
        {
            shifter.reset();
            wetSmooth.reset (0.0f);
            idle = true;
        }

        void snap() noexcept override { wetSmooth.reset (wetTarget()); }

        void process (float* left, float*, int n, const ProcessContext&) noexcept override
        {
            const float target = wetTarget();

            // At 0, and once the moved guitar has faded out, it costs nothing.
            if (target == 0.0f && wetSmooth.value() < 1.0e-4f)
            {
                if (! idle)
                {
                    shifter.reset();
                    wetSmooth.reset (0.0f);
                    idle = true;
                }
                return;
            }
            idle = false;

            std::copy (left, left + n, dry.begin());
            shifter.setSemitones (shift());
            shifter.process (left, n);

            // The two are different notes, so they add up in power: keep the sum as loud as either.
            for (int i = 0; i < n; ++i)
            {
                const double m = (double) wetSmooth.process (target) * halfPi;
                left[i] = (float) std::cos (m) * dry[(size_t) i] + (float) std::sin (m) * left[i];
            }
        }

    private:
        int shift() const noexcept { return fixed != 0 ? fixed : semitonesFor (value (0)); }
        float wetTarget() const noexcept { return shift() == 0 ? 0.0f : value (fixed != 0 ? 0 : 1); }

        const int fixed;
        PitchShifter shifter;
        OnePole wetSmooth;
        bool idle = true;
        std::array<float, (size_t) maxProcessSize> dry {};
    };

    /// The octave blocks this one replaced, still played in the tones that have them.
    BlockType octaveType (const char* id, const char* name, int semitones)
    {
        BlockType type {
            id, name, "Pitch",
            { { "mix", "Mix", 1.0f, readings::percent } },
            nullptr, {},
            semitones < 0
                ? [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Transpose> (-12); }
                : [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Transpose> (12); },
        };
        type.retired = true;
        return type;
    }
}

const BlockType& transpose()
{
    static const BlockType type = {
        "transpose", "Transpose", "Pitch",
        { { "shift", "Shift", stepValue (PitchShifter::maxSemitones, shiftSteps), semitoneText, shiftSteps },
          { "mix", "Mix", 1.0f, readings::percent } },
        nullptr, {},
        [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Transpose>(); },
    };
    return type;
}

const BlockType& downtuner()
{
    static const BlockType type = octaveType ("downtuner", "Downtuner", -12);
    return type;
}

const BlockType& uptuner()
{
    static const BlockType type = octaveType ("uptuner", "Uptuner", 12);
    return type;
}

} // namespace guitarrero::blocks
