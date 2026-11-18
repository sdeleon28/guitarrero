#include "Blocks.h"

#include <array>
#include <cmath>

#include "guitarrero/NoiseGate.h"

namespace guitarrero::blocks
{

namespace
{
    enum { threshold = 0, close, hold, release, depth, count };

    // Where each control's travel puts the gate.
    float thresholdDb (float v) noexcept { return -80.0f + 50.0f * v; }
    float closeDb (float v) noexcept { return 30.0f * v; }                       // below the threshold
    float holdMs (float v) noexcept { return 100.0f * v; }
    float releaseMs (float v) noexcept { return 5.0f * std::pow (100.0f, v); }   // to fade 40 dB: 5 ms to half a second
    float depthDb (float v) noexcept { return -10.0f - 80.0f * v; }              // all the way: silence

    float releaseValue (float ms) noexcept { return std::log (ms / 5.0f) / std::log (100.0f); }

    std::string wholeDb (float db) { return std::to_string ((int) std::lround (db)) + " dB"; }

    class Gate final : public Block
    {
    public:
        void prepare (double sampleRate) override
        {
            gate.prepare (sampleRate);
            last.fill (-1.0f);
            update();
            gate.reset();
        }

        void reset() noexcept override { gate.reset(); }

        void process (float* left, float*, int n, const ProcessContext&) noexcept override
        {
            update();
            gate.process (left, n);
        }

    private:
        void update() noexcept
        {
            for (int i = 0; i < count; ++i)
            {
                const float setting = value (i);
                if (setting == last[(size_t) i])
                    continue;
                last[(size_t) i] = setting;
                switch (i)
                {
                    case threshold: gate.setThresholdDb (thresholdDb (setting)); break;
                    case close:     gate.setCloseDb (closeDb (setting)); break;
                    case hold:      gate.setHoldMs (holdMs (setting)); break;
                    case release:   gate.setReleaseMs (releaseMs (setting)); break;
                    case depth:     gate.setDepthDb (depthDb (setting)); break;
                    default: break;
                }
            }
        }

        NoiseGate gate;
        std::array<float, (size_t) count> last {};
    };
}

std::map<std::string, float> gateTimingsOfOld()
{
    // It shut 6 dB below the threshold, held for 40 ms and faded with a 60 ms time constant,
    // which takes 276 ms to go 40 dB down, all the way to silence.
    return { { "close", 0.2f }, { "hold", 0.4f }, { "release", releaseValue (276.0f) }, { "depth", 1.0f } };
}

const BlockType& gate()
{
    // Out of the box it opens at -49 dBFS and shuts 15 dB lower, at about where the gate
    // used to shut: a chord rings on well below the level a pick has to reach, while a
    // mute is cut within some 30 ms and is 40 dB down 30 ms later.
    static const BlockType type = []
    {
        BlockType made = {
            "gate", "Gate", "Dynamics",
            { { "threshold", "Threshold", 0.62f, [] (float v) { return wholeDb (thresholdDb (v)); } },
              { "close", "Close", 0.5f, [] (float v) { return wholeDb (-closeDb (v)); } },
              { "hold", "Hold", 0.1f, [] (float v) { return std::to_string ((int) std::lround (holdMs (v))) + " ms"; } },
              { "release", "Release", releaseValue (30.0f), [] (float v) { return std::to_string ((int) std::lround (releaseMs (v))) + " ms"; } },
              { "depth", "Depth", 1.0f, [] (float v) { return v >= 1.0f ? std::string ("Full") : wholeDb (depthDb (v)); } } },
            nullptr, {},
            [] (const Resources&, const std::string&) -> std::unique_ptr<Block> { return std::make_unique<Gate>(); },
        };
        made.scope.threshold = [] (const float* params) { return thresholdDb (params[threshold]); };
        made.scope.letsGo = [] (const float* params) { return thresholdDb (params[threshold]) - closeDb (params[close]); };
        return made;
    }();
    return type;
}

} // namespace guitarrero::blocks
