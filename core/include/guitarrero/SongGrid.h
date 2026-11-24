#pragma once

#include <cstdint>
#include <vector>

#include "Song.h"

namespace guitarrero
{

/// One pad of the song view: a run of bars inside a single section.
struct Pad
{
    double startBeat = 0.0, endBeat = 0.0;
    int section = 0;
    std::uint32_t colour = 0x808080;
};

/// A stretch of the song, used for the loop.
struct BeatRange
{
    double start = 0.0, end = 0.0;
    bool isEmpty() const noexcept { return end <= start; }
    bool contains (double beat) const noexcept { return beat >= start && beat < end; }
};

/// Pads go from a sixteenth of a bar to 32 bars, each step twice the last.
constexpr double minBarsPerPad = 1.0 / 16.0;
constexpr double maxBarsPerPad = 32.0;

/// Lays a song out as pads, the way GroupCtl's setlist explorer does on the
/// Launchpad: one pad per bar coloured by its section, with up to barsPerPad
/// bars of the same section merged into one pad. A pad never crosses a section
/// boundary, so tapping the first pad of a section always seeks to its start.
/// A section that starts inside a bar gets a pad from that point, so pads can
/// be shorter than a bar but never overlap. Pads shorter than a bar split each
/// bar evenly, on the song's grid of that length.
std::vector<Pad> buildPads (const Song& song, double barsPerPad);

/// The finest resolution of whole bars (1, 2, 4 ... 32 bars per pad) at which the song fits in maxPads.
double fitBarsPerPad (const Song& song, int maxPads);

/// One step coarser or finer, staying within minBarsPerPad..maxBarsPerPad.
double coarserBarsPerPad (double barsPerPad) noexcept;
double finerBarsPerPad (double barsPerPad) noexcept;

/// Index of the pad containing a beat, or -1 when it is outside the song.
int padAt (const std::vector<Pad>& pads, double beat) noexcept;

/// Where a pad sits on screen, measured in columns.
struct PadPlace
{
    int row = 0;
    double x = 0.0, width = 0.0;
};

/// Lays pads out left to right in rows of the given number of columns, each as
/// wide as it is long: a pad of barsPerPad bars takes one column and a shorter
/// one (the end of a section, or a section that starts inside a bar) takes less,
/// though never less than minWidth columns. A pad that does not fit at the end
/// of a row starts the next one.
std::vector<PadPlace> placePads (const std::vector<Pad>& pads, double barsPerPad, double beatsPerBar,
                                 int columns, double minWidth);

/// The stretch covered by two pads and everything between them, in either order.
BeatRange rangeOfPads (const std::vector<Pad>& pads, int first, int second) noexcept;

/// The stretch of the whole section a pad belongs to, from its first pad to its last.
BeatRange rangeOfSection (const std::vector<Pad>& pads, int index) noexcept;

} // namespace guitarrero
