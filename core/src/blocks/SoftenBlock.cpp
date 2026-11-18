#include "Blocks.h"

#include <algorithm>
#include <cmath>

#include "guitarrero/Biquad.h"

namespace guitarrero::blocks
{

namespace
{
    enum { amount = 0, time };

    /// The note lengths the swell into a note can take: from a few milliseconds, which
    /// only rounds the pick off, to an eighth, which is a bowed note.
    struct Note { const char* name; double beats; };
    constexpr Note notes[] = { { "1/512", 1.0 / 128.0 }, { "1/256", 1.0 / 64.0 }, { "1/128", 1.0 / 32.0 }, { "1/64", 1.0 / 16.0 },
                               { "1/32", 0.125 }, { "1/16", 0.25 }, { "1/8", 0.5 } };
    constexpr int numNotes = (int) (sizeof (notes) / sizeof (notes[0]));

    /// Takes the attack off each note: the pick's click and the jump in level behind it.
    ///
    /// A compressor cannot do this, since it turns the whole note down by what its attack
    /// asks for. Here two envelopes follow the guitar, one that jumps with every note and
    /// one that is only allowed to rise slowly, and the note is turned down by how far the
    /// slow one is behind. Once it has caught up, and all the way down the note's decay,
    /// the guitar passes untouched. How slowly is a note length at the song's tempo.
    class Softener final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            sr = sampleRate;
            fall = (float) std::exp (-1.0 / (0.12 * sampleRate));
            amountSmooth.setTimeConstant (sampleRate, 0.02);
            lastSeconds = -1.0;
            reset();
            snap();
        }

        void reset() noexcept override { quick = slow = 0.0f; }
        void snap() noexcept override { amountSmooth.reset (value (amount)); }

        void process (float* left, float*, int n, const ProcessContext& context) noexcept override
        {
            if (const double seconds = notes[stepOf (value (time), numNotes)].beats * context.secondsPerBeat (sr); seconds != lastSeconds)
            {
                rise = (float) (1.0 - std::exp (-1.0 / (seconds * sr)));
                lastSeconds = seconds;
            }

            const float target = value (amount);
            for (int i = 0; i < n; ++i)
            {
                // The level of the note right now: up at once, down slowly enough to ride over its cycles.
                quick = std::max (std::fabs (left[i]), quick * fall);
                // The level it is allowed to have reached: never ahead of the note, and a while behind a new one.
                slow = std::min (quick, slow + rise * (quick - slow));

                const float behind = (slow + silence) / (quick + silence);     // 1 when caught up, towards 0 at an attack
                left[i] *= std::pow (behind, amountSmooth.process (target));
            }
        }

    private:
        static constexpr float silence = 1.0e-5f;    // below this there is no note to soften

        double sr = 48000.0;
        float fall = 0.0f, rise = 1.0f;
        float quick = 0.0f, slow = 0.0f;
        double lastSeconds = -1.0;
        OnePole amountSmooth;
    };
}

const BlockType& soften()
{
    static const BlockType type = {
        "soften", "Soften", "Dynamics",
        { { "amount", "Soften", 0.5f, readings::percent },
          { "time", "Time", 1.0f / 6.0f, [] (float v) { return std::string (notes[stepOf (v, numNotes)].name); }, numNotes } },
        nullptr, {},
        [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Softener>(); },
    };
    return type;
}

} // namespace guitarrero::blocks
