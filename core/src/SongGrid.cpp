#include "guitarrero/SongGrid.h"

#include <algorithm>
#include <cmath>

namespace guitarrero
{

std::vector<Pad> buildPads (const Song& song, int barsPerPad)
{
    std::vector<Pad> pads;
    const double bar = song.beatsPerBar();
    if (bar <= 0.0 || song.lengthBeats <= 0.0 || song.sections.empty())
        return pads;

    barsPerPad = std::clamp (barsPerPad, minBarsPerPad, maxBarsPerPad);
    constexpr double epsilon = 1.0e-6;

    for (int s = 0; s < (int) song.sections.size(); ++s)
    {
        const double sectionStart = std::min (song.sections[(size_t) s].beat, song.lengthBeats);
        const double sectionEnd = std::min (song.sectionEnd (s), song.lengthBeats);
        const std::uint32_t colour = song.sections[(size_t) s].colour;

        double beat = sectionStart;
        while (beat < sectionEnd - epsilon)
        {
            // Pads end on bar lines of the song, so a section that starts
            // mid-bar opens with a short pad and the rest stay aligned.
            const double barIndex = std::floor (beat / bar + epsilon);
            double end = (barIndex + barsPerPad) * bar;
            if (beat > barIndex * bar + epsilon)
                end = (barIndex + 1.0) * bar;
            end = std::min (end, sectionEnd);
            pads.push_back ({ beat, end, s, colour });
            beat = end;
        }
    }
    return pads;
}

int fitBarsPerPad (const Song& song, int maxPads)
{
    for (int bars = minBarsPerPad; bars < maxBarsPerPad; bars *= 2)
        if ((int) buildPads (song, bars).size() <= maxPads)
            return bars;
    return maxBarsPerPad;
}

int coarserBarsPerPad (int barsPerPad) noexcept
{
    return std::clamp (barsPerPad * 2, minBarsPerPad, maxBarsPerPad);
}

int finerBarsPerPad (int barsPerPad) noexcept
{
    return std::clamp (barsPerPad / 2, minBarsPerPad, maxBarsPerPad);
}

int padAt (const std::vector<Pad>& pads, double beat) noexcept
{
    for (int i = 0; i < (int) pads.size(); ++i)
        if (beat >= pads[(size_t) i].startBeat && beat < pads[(size_t) i].endBeat)
            return i;
    return -1;
}

BeatRange rangeOfPads (const std::vector<Pad>& pads, int first, int second) noexcept
{
    const int count = (int) pads.size();
    if (first < 0 || second < 0 || first >= count || second >= count)
        return {};

    const Pad& a = pads[(size_t) std::min (first, second)];
    const Pad& b = pads[(size_t) std::max (first, second)];
    return { a.startBeat, b.endBeat };
}

} // namespace guitarrero
