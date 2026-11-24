#include "guitarrero/SongGrid.h"

#include <algorithm>
#include <cmath>

namespace guitarrero
{

std::vector<Pad> buildPads (const Song& song, double barsPerPad)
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
            double end = 0.0;
            if (barsPerPad < 1.0)
            {
                // Inside the bar: on the song's grid of pads that long.
                const double unit = barsPerPad * bar;
                end = (std::floor (beat / unit + epsilon) + 1.0) * unit;
            }
            else
            {
                const double barIndex = std::floor (beat / bar + epsilon);
                end = (barIndex + barsPerPad) * bar;
                if (beat > barIndex * bar + epsilon)
                    end = (barIndex + 1.0) * bar;
            }
            end = std::min (end, sectionEnd);
            pads.push_back ({ beat, end, s, colour });
            beat = end;
        }
    }
    return pads;
}

double fitBarsPerPad (const Song& song, int maxPads)
{
    for (double bars = 1.0; bars < maxBarsPerPad; bars *= 2.0)
        if ((int) buildPads (song, bars).size() <= maxPads)
            return bars;
    return maxBarsPerPad;
}

double coarserBarsPerPad (double barsPerPad) noexcept
{
    return std::clamp (barsPerPad * 2.0, minBarsPerPad, maxBarsPerPad);
}

double finerBarsPerPad (double barsPerPad) noexcept
{
    return std::clamp (barsPerPad / 2.0, minBarsPerPad, maxBarsPerPad);
}

int padAt (const std::vector<Pad>& pads, double beat) noexcept
{
    for (int i = 0; i < (int) pads.size(); ++i)
        if (beat >= pads[(size_t) i].startBeat && beat < pads[(size_t) i].endBeat)
            return i;
    return -1;
}

std::vector<PadPlace> placePads (const std::vector<Pad>& pads, double barsPerPad, double beatsPerBar,
                                 int columns, double minWidth)
{
    std::vector<PadPlace> places;
    places.reserve (pads.size());
    const double full = std::max (1.0e-9, std::clamp (barsPerPad, minBarsPerPad, maxBarsPerPad) * beatsPerBar);
    columns = std::max (1, columns);
    minWidth = std::clamp (minWidth, 0.0, 1.0);

    int row = 0;
    double x = 0.0;
    for (const auto& pad : pads)
    {
        const double width = std::clamp ((pad.endBeat - pad.startBeat) / full, minWidth, 1.0);
        if (x > 0.0 && x + width > columns + 1.0e-6)
        {
            ++row;
            x = 0.0;
        }
        places.push_back ({ row, x, width });
        x += width;
    }
    return places;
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

BeatRange rangeOfSection (const std::vector<Pad>& pads, int index) noexcept
{
    const int count = (int) pads.size();
    if (index < 0 || index >= count)
        return {};

    const int section = pads[(size_t) index].section;
    int first = index, last = index;
    while (first > 0 && pads[(size_t) first - 1].section == section)
        --first;
    while (last + 1 < count && pads[(size_t) last + 1].section == section)
        ++last;
    return rangeOfPads (pads, first, last);
}

} // namespace guitarrero
