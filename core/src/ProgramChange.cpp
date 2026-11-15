#include "divague/ProgramChange.h"

#include <algorithm>
#include <cmath>

namespace divague
{

int songForProgram (const std::vector<int>& explicitPrograms, int program) noexcept
{
    if (program < 1 || program > 127)
        return -1;

    for (int i = 0; i < (int) explicitPrograms.size(); ++i)
        if (explicitPrograms[(size_t) i] == program)
            return i;

    const int byPosition = program - 1;
    if (byPosition < (int) explicitPrograms.size() && explicitPrograms[(size_t) byPosition] == 0)
        return byPosition;

    return -1;
}

bool listensToChannel (std::uint32_t channelMask, int channel) noexcept
{
    if (channel < 1 || channel > 16)
        return false;
    const std::uint32_t usable = channelMask & 0xffffu;
    return usable == 0 || (usable & (1u << (channel - 1))) != 0;
}

void ClickLatencyMeter::prepare (double newSampleRate) noexcept
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
    floorCoeff = (float) (1.0 - std::exp (-1.0 / (0.5 * sampleRate)));
    floorLevel = 0.0f;
    counting = false;
    elapsed = 0;
    armRequested.store (false);
    waiting.store (false);
    count.store (0);
    lastMs.store (-1.0);
}

void ClickLatencyMeter::process (const float* clickInput, int numSamples) noexcept
{
    if (armRequested.exchange (false, std::memory_order_relaxed))
    {
        counting = true;
        elapsed = 0;
        waiting.store (true, std::memory_order_relaxed);
    }

    const float minimum = threshold.load (std::memory_order_relaxed);

    for (int i = 0; i < numSamples; ++i)
    {
        const float level = std::fabs (clickInput[i]);

        // A click has to stand well clear of whatever hum the input carries.
        if (counting && level >= std::max (minimum, 5.0f * floorLevel))
        {
            lastMs.store (1000.0 * (double) (elapsed + i) / sampleRate, std::memory_order_relaxed);
            count.fetch_add (1, std::memory_order_relaxed);
            counting = false;
            waiting.store (false, std::memory_order_relaxed);
        }

        floorLevel += floorCoeff * (level - floorLevel);
    }

    if (counting)
    {
        elapsed += numSamples;
        if ((double) elapsed > timeoutSeconds.load (std::memory_order_relaxed) * sampleRate)
        {
            counting = false;
            waiting.store (false, std::memory_order_relaxed);
        }
    }
}

} // namespace divague
