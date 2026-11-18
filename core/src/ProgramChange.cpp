#include "guitarrero/ProgramChange.h"

#include <algorithm>
#include <cmath>

namespace guitarrero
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

bool ClickLatencyMeter::fitGrid (const std::int64_t* times, int count, int start, double roughBeat, Grid& grid) noexcept
{
    // Walk the clicks from one to the next that falls a whole number of beats on. A click that
    // does not is left out, and so is no obstacle: a stray noise, or a beat this grid is too coarse for.
    double sumK = 0.0, sumT = 0.0, sumKK = 0.0, sumKT = 0.0;
    double ks[historySize], ts[historySize];
    ks[0] = ts[0] = 0.0;
    double k = 0.0;
    int last = start, used = 1;
    for (int i = start + 1; i < count && used < historySize; ++i)
    {
        const double beats = (double) (times[i] - times[last]) / roughBeat;
        const double whole = std::round (beats);
        if (whole < 1.0 || std::fabs (beats - whole) > 0.15)
            continue;

        k += whole;
        const double t = (double) (times[i] - times[start]);
        sumK += k;
        sumT += t;
        sumKK += k * k;
        sumKT += k * t;
        ks[used] = k;
        ts[used] = t;
        last = i;
        ++used;
    }

    // Click number against time, by least squares.
    const double spread = (double) used * sumKK - sumK * sumK;
    if (used < 2 || spread <= 0.0)
        return false;
    const double beat = ((double) used * sumKT - sumK * sumT) / spread;
    if (beat <= 0.0)
        return false;

    // A click keeps time: noises that only roughly fall into step are not a grid.
    const double offset = (sumT - beat * sumK) / (double) used;
    for (int i = 0; i < used; ++i)
        if (std::fabs (ts[i] - (offset + beat * ks[i])) > 0.04 * beat)
            return false;

    grid.beat = beat;
    grid.origin = (double) times[start] + offset;
    grid.clicks = used;
    return true;
}

bool ClickLatencyMeter::finish() noexcept
{
    // The clicks around the program change: from a little before it, since it tends to arrive late.
    const std::int64_t earliest = armedAt - (std::int64_t) sampleRate;
    int first = 0;
    while (first < numOnsets && onsets[first] < earliest)
        ++first;
    const std::int64_t* times = onsets + first;
    const int num = numOnsets - first;
    if (num < clicksNeeded)
        return false;

    // Which grid do they sit on? Every gap between two clicks is tried as the beat, and the grid
    // is counted from each of the first few clicks in case the very first is a stray. Of the grids
    // that most of the clicks sit on, the coarsest is the one: a finer one that happens to fit, say
    // one made by a stray noise, would be good for less lateness, while a coarser one is as good for
    // the answer as the true beat.
    const int enough = std::max (clicksNeeded, (3 * num + 3) / 4);
    Grid best;
    for (int gap = 1; gap < num; ++gap)
    {
        const double roughBeat = (double) (times[gap] - times[gap - 1]);
        for (int start = 0; start < 3 && start + enough <= num; ++start)
        {
            Grid grid;
            if (! fitGrid (times, num, start, roughBeat, grid) || grid.clicks < enough)
                continue;
            const bool coarser = grid.beat > 1.02 * best.beat;
            const bool same = ! coarser && grid.beat > 0.98 * best.beat;
            if (coarser || (same && grid.clicks > best.clicks))
                best = grid;
        }
    }
    if (best.clicks == 0)
        return false;

    // How far past a line of the grid the program change fell. Just before a line counts as early.
    double late = std::fmod ((double) armedAt - best.origin, best.beat);
    if (late < 0.0)
        late += best.beat;
    if (late >= 0.75 * best.beat)
        late -= best.beat;

    resultLateMs.store (1000.0 * late / sampleRate, std::memory_order_relaxed);
    resultBpm.store (60.0 * sampleRate / best.beat, std::memory_order_relaxed);
    resultClicks.store (best.clicks, std::memory_order_relaxed);
    count.fetch_add (1, std::memory_order_relaxed);
    return true;
}

} // namespace guitarrero
