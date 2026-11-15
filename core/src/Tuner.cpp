#include "divague/Tuner.h"

#include <algorithm>
#include <cmath>

namespace divague
{

namespace
{
    constexpr double lowestHz = 55.0;       // below a five-string bass's low B is of no use to a guitar
    constexpr double highestHz = 1200.0;
    constexpr double quietestRms = 0.0015;  // about -56 dBFS: below this there is no note to speak of
    constexpr float clearEnough = 0.15f;    // how periodic the signal must be to count as a note
}

void Tuner::prepare (double sampleRate)
{
    analysisRate = (sampleRate > 0.0 ? sampleRate : 48000.0) / decimation;
    ring.assign ((size_t) ringSize, 0.0f);
    window.assign ((size_t) windowSize, 0.0f);
    difference.assign ((size_t) windowSize / 2, 0.0f);
    writeIndex.store (0);
    decimateSum = 0.0f;
    decimateCount = 0;
}

void Tuner::push (const float* input, int numSamples) noexcept
{
    if (ring.empty())
        return;

    int index = writeIndex.load (std::memory_order_relaxed);
    for (int i = 0; i < numSamples; ++i)
    {
        // Averaging neighbouring samples is a crude low-pass, which is all the
        // halved rate needs: a guitar's fundamentals are far below it.
        decimateSum += input[i];
        if (++decimateCount == decimation)
        {
            ring[(size_t) index] = decimateSum / (float) decimation;
            index = (index + 1) % ringSize;
            decimateSum = 0.0f;
            decimateCount = 0;
        }
    }
    writeIndex.store (index, std::memory_order_release);
}

Tuner::Reading Tuner::describe (double frequency, double a4Hz) noexcept
{
    static const char* const names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    Reading reading;
    if (! (frequency > 0.0) || ! (a4Hz > 0.0))
        return reading;

    const double exact = 69.0 + 12.0 * std::log2 (frequency / a4Hz);
    const int nearest = (int) std::lround (exact);
    reading.valid = true;
    reading.frequency = frequency;
    reading.midiNote = nearest;
    reading.cents = 100.0 * (exact - (double) nearest);
    reading.name = names[((nearest % 12) + 12) % 12];
    reading.octave = (int) std::floor ((double) nearest / 12.0) - 1;
    return reading;
}

Tuner::Reading Tuner::read()
{
    if (ring.empty())
        return {};

    // The newest window. The ring is several windows long, so the audio thread
    // cannot come round and overwrite it while it is being copied.
    const int end = writeIndex.load (std::memory_order_acquire);
    double sumSquares = 0.0, mean = 0.0;
    for (int i = 0; i < windowSize; ++i)
    {
        const float sample = ring[(size_t) ((end - windowSize + i + ringSize) % ringSize)];
        window[(size_t) i] = sample;
        mean += sample;
    }
    mean /= windowSize;
    for (auto& sample : window)
    {
        sample -= (float) mean;
        sumSquares += (double) sample * sample;
    }
    if (std::sqrt (sumSquares / windowSize) < quietestRms)
        return {};

    // YIN: for each lag, how different the signal is from itself that much later,
    // normalised by the running mean so that the first deep dip marks the period.
    const int longestLag = std::min ((int) difference.size() - 1, (int) (analysisRate / lowestHz));
    const int shortestLag = std::max (2, (int) (analysisRate / highestHz));
    const int compared = windowSize - longestLag;

    double runningSum = 0.0;
    difference[0] = 1.0f;
    for (int lag = 1; lag <= longestLag; ++lag)
    {
        double sum = 0.0;
        for (int i = 0; i < compared; ++i)
        {
            const double delta = (double) window[(size_t) i] - (double) window[(size_t) (i + lag)];
            sum += delta * delta;
        }
        runningSum += sum;
        difference[(size_t) lag] = runningSum > 0.0 ? (float) (sum * lag / runningSum) : 1.0f;
    }

    int period = -1;
    for (int lag = shortestLag; lag < longestLag; ++lag)
    {
        if (difference[(size_t) lag] < clearEnough)
        {
            // Walk down to the bottom of this dip.
            while (lag + 1 < longestLag && difference[(size_t) lag + 1] < difference[(size_t) lag])
                ++lag;
            period = lag;
            break;
        }
    }
    if (period < 0)
        return {};

    // Refine between samples with a parabola through the dip and its neighbours.
    double exactPeriod = period;
    if (period > 1 && period + 1 < longestLag)
    {
        const double before = difference[(size_t) period - 1], at = difference[(size_t) period], after = difference[(size_t) period + 1];
        const double curve = before - 2.0 * at + after;
        if (std::fabs (curve) > 1.0e-12)
            exactPeriod += 0.5 * (before - after) / curve;
    }

    return describe (analysisRate / exactPeriod, reference.load (std::memory_order_relaxed));
}

} // namespace divague
