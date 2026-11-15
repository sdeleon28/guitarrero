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
    now = 0;
    numOnsets = 0;
    quietUntil = 0;
    collecting = false;
    armRequested.store (false);
    waiting.store (false);
    heard.store (0);
    count.store (0);
    attempts.store (0);
    resultValid.store (false);
}

ClickLatencyMeter::Measurement ClickLatencyMeter::last() const noexcept
{
    Measurement m;
    m.valid = resultValid.load (std::memory_order_relaxed);
    m.lateMs = resultLateMs.load (std::memory_order_relaxed);
    m.bpm = resultBpm.load (std::memory_order_relaxed);
    m.clicks = resultClicks.load (std::memory_order_relaxed);
    m.fromStart = resultFromStart.load (std::memory_order_relaxed);
    return m;
}

void ClickLatencyMeter::noteOnset (std::int64_t sample) noexcept
{
    if (numOnsets == historySize)
    {
        std::copy (onsets + 1, onsets + historySize, onsets);
        --numOnsets;
    }
    onsets[numOnsets++] = sample;
}

void ClickLatencyMeter::process (const float* clickInput, int numSamples) noexcept
{
    if (armRequested.exchange (false, std::memory_order_relaxed))
    {
        collecting = true;
        armedAt = now;
        heard.store (0, std::memory_order_relaxed);
        waiting.store (true, std::memory_order_relaxed);
    }

    const float minimum = threshold.load (std::memory_order_relaxed);
    const auto refractory = (std::int64_t) (0.08 * sampleRate);

    for (int i = 0; i < numSamples; ++i)
    {
        const float level = std::fabs (clickInput[i]);
        const std::int64_t sample = now + i;

        // A click has to stand well clear of whatever hum the input carries.
        if (sample >= quietUntil && level >= std::max (minimum, 5.0f * floorLevel))
        {
            noteOnset (sample);
            quietUntil = sample + refractory;
            if (collecting)
                heard.fetch_add (1, std::memory_order_relaxed);
        }
        floorLevel += floorCoeff * (level - floorLevel);
    }
    now += numSamples;

    if (! collecting)
        return;

    // Enough clicks, or the click has stopped, or nothing came at all.
    const int clicks = heard.load (std::memory_order_relaxed);
    const std::int64_t lastOnset = numOnsets > 0 ? onsets[numOnsets - 1] : armedAt;
    const bool enough = clicks >= clicksWanted;
    const bool stopped = clicks >= clicksNeeded && now - std::max (lastOnset, armedAt) > (std::int64_t) (2.5 * sampleRate);
    const bool timedOut = (double) (now - armedAt) > timeoutSeconds.load (std::memory_order_relaxed) * sampleRate;

    if (enough || stopped || timedOut)
    {
        resultValid.store (finish(), std::memory_order_relaxed);
        attempts.fetch_add (1, std::memory_order_relaxed);
        collecting = false;
        waiting.store (false, std::memory_order_relaxed);
    }
}

bool ClickLatencyMeter::finish() noexcept
{
    // The clicks around the program change: from a little before it, in case it arrived late.
    const std::int64_t earliest = armedAt - (std::int64_t) sampleRate;
    int first = 0;
    while (first < numOnsets && onsets[first] < earliest)
        ++first;
    if (numOnsets - first < clicksNeeded)
        return false;

    // A first idea of the beat: the middle one of the gaps between clicks, which a missed click does not upset.
    double gaps[historySize];
    int numGaps = 0;
    for (int i = first + 1; i < numOnsets; ++i)
        gaps[numGaps++] = (double) (onsets[i] - onsets[i - 1]);
    std::sort (gaps, gaps + numGaps);
    const double roughBeat = gaps[numGaps / 2];
    if (roughBeat <= 0.0)
        return false;
    const double pause = 1.6 * roughBeat;       // a gap longer than this is the click having stopped

    // Was the click going when the program change arrived?
    int before = -1;
    for (int i = 0; i < numOnsets && onsets[i] <= armedAt; ++i)
        before = i;
    const bool wasRunning = before >= 0 && (double) (armedAt - onsets[before]) <= pause;

    int from = before + 1;      // it was not: the run begins with the first click after the program change
    bool fromStart = true;
    if (wasRunning)
    {
        // It was: walk back to the click the run began with, if that is recent enough to tell.
        from = before;
        while (from > first && (double) (onsets[from] - onsets[from - 1]) <= pause)
            --from;
        const double silenceBefore = from > 0 ? (double) (onsets[from] - onsets[from - 1])
                                   : numOnsets < historySize ? (double) onsets[0]
                                   : 0.0;
        fromStart = silenceBefore > pause;
        if (! fromStart)
            from = first;
    }

    const int n = std::min (numOnsets - from, 16);
    if (n < clicksNeeded)
        return false;

    // Fit a grid to the run: click number against time, by least squares.
    double sumK = 0.0, sumT = 0.0, sumKK = 0.0, sumKT = 0.0;
    const double origin = (double) onsets[from];
    for (int i = 0; i < n; ++i)
    {
        const double t = (double) onsets[from + i] - origin;
        const double k = std::round (t / roughBeat);
        sumK += k;
        sumT += t;
        sumKK += k * k;
        sumKT += k * t;
    }
    const double spread = (double) n * sumKK - sumK * sumK;
    if (spread <= 0.0)
        return false;
    const double beat = ((double) n * sumKT - sumK * sumT) / spread;
    if (beat <= 0.0)
        return false;
    const double gridStart = origin + (sumT - beat * sumK) / (double) n;

    double late = (double) armedAt - gridStart;
    if (! fromStart)
    {
        // The click had been going for a while: all that can be said is how far past a click the program change fell.
        late = std::fmod (late, beat);
        if (late < 0.0)
            late += beat;
    }

    resultLateMs.store (1000.0 * late / sampleRate, std::memory_order_relaxed);
    resultBpm.store (60.0 * sampleRate / beat, std::memory_order_relaxed);
    resultClicks.store (n, std::memory_order_relaxed);
    resultFromStart.store (fromStart, std::memory_order_relaxed);
    count.fetch_add (1, std::memory_order_relaxed);
    return true;
}

} // namespace divague
