#include "TestFramework.h"

#include "guitarrero/SongGrid.h"

using namespace guitarrero;

namespace
{
    /// A 4/4 song whose sections start at the given bars.
    Song makeSong (std::initializer_list<int> sectionStartBars, int totalBars, int numerator = 4, int denominator = 4)
    {
        Song song;
        song.id = "test";
        song.numerator = numerator;
        song.denominator = denominator;
        const double bar = song.beatsPerBar();
        std::uint32_t colour = 0x100000;
        for (int startBar : sectionStartBars)
        {
            song.sections.push_back ({ "S" + std::to_string (song.sections.size()), startBar * bar, colour });
            colour += 0x100000;
        }
        song.lengthBeats = totalBars * bar;
        return song;
    }

    /// Pads must tile the song exactly: no gaps, no overlaps, nothing empty.
    void checkTiles (const std::vector<Pad>& pads, const Song& song)
    {
        REQUIRE (! pads.empty());
        CHECK_NEAR (pads.front().startBeat, 0.0, 1e-9);
        CHECK_NEAR (pads.back().endBeat, song.lengthBeats, 1e-9);
        for (size_t i = 0; i < pads.size(); ++i)
        {
            CHECK (pads[i].endBeat > pads[i].startBeat);
            if (i > 0)
                CHECK_NEAR (pads[i].startBeat, pads[i - 1].endBeat, 1e-9);
        }
    }
}

TEST_CASE ("SongGrid: one pad per bar, coloured by section")
{
    const Song song = makeSong ({ 0, 4 }, 6);
    const auto pads = buildPads (song, 1);

    REQUIRE (pads.size() == 6);
    checkTiles (pads, song);
    for (int i = 0; i < 6; ++i)
    {
        CHECK_NEAR (pads[(size_t) i].startBeat, i * 4.0, 1e-9);
        CHECK_NEAR (pads[(size_t) i].endBeat, (i + 1) * 4.0, 1e-9);
        CHECK (pads[(size_t) i].section == (i < 4 ? 0 : 1));
        CHECK (pads[(size_t) i].colour == (i < 4 ? 0x100000u : 0x200000u));
    }
}

TEST_CASE ("SongGrid: coarser resolutions merge bars but never across sections")
{
    const Song song = makeSong ({ 0, 6, 8 }, 16);
    const auto pads = buildPads (song, 4);

    // Section 0 (6 bars): 4 + 2. Section 1 (2 bars): 2. Section 2 (8 bars): 4 + 4.
    REQUIRE (pads.size() == 5);
    checkTiles (pads, song);
    CHECK_NEAR (pads[0].endBeat, 16.0, 1e-9);
    CHECK_NEAR (pads[1].endBeat, 24.0, 1e-9);
    CHECK (pads[1].section == 0);
    CHECK_NEAR (pads[2].startBeat, 24.0, 1e-9);
    CHECK_NEAR (pads[2].endBeat, 32.0, 1e-9);
    CHECK (pads[2].section == 1);
    CHECK (pads[3].section == 2);
    CHECK_NEAR (pads[4].endBeat, 64.0, 1e-9);
}

TEST_CASE ("SongGrid: the first pad of every section starts exactly at the section")
{
    const Song song = makeSong ({ 0, 3, 7, 12 }, 20);
    for (int bars : { 1, 2, 4, 8, 16, 32 })
    {
        const auto pads = buildPads (song, bars);
        checkTiles (pads, song);
        for (int s = 0; s < (int) song.sections.size(); ++s)
        {
            bool found = false;
            for (const auto& pad : pads)
                if (pad.section == s && std::fabs (pad.startBeat - song.sections[(size_t) s].beat) < 1e-9)
                    found = true;
            CHECK (found);
        }
    }
}

TEST_CASE ("SongGrid: a trailing partial bar gets a short pad")
{
    Song song = makeSong ({ 0 }, 4);
    song.lengthBeats = 14.0; // three and a half bars
    const auto pads = buildPads (song, 1);
    REQUIRE (pads.size() == 4);
    checkTiles (pads, song);
    CHECK_NEAR (pads[3].startBeat, 12.0, 1e-9);
    CHECK_NEAR (pads[3].endBeat, 14.0, 1e-9);
}

TEST_CASE ("SongGrid: a section starting inside a bar counts its pads from its own start")
{
    Song song = makeSong ({ 0 }, 8);
    song.sections.push_back ({ "Late", 10.0, 0x00ff00 }); // half way through bar 3

    const auto fine = buildPads (song, 1);
    checkTiles (fine, song);
    REQUIRE (fine.size() == 9);
    CHECK_NEAR (fine[2].startBeat, 8.0, 1e-9);  // the section before ends on a short pad
    CHECK_NEAR (fine[2].endBeat, 10.0, 1e-9);
    CHECK_NEAR (fine[3].startBeat, 10.0, 1e-9); // and this one opens with a whole bar
    CHECK_NEAR (fine[3].endBeat, 14.0, 1e-9);
    CHECK (fine[3].section == 1);
    CHECK_NEAR (fine[7].endBeat, 30.0, 1e-9);
    CHECK_NEAR (fine[8].endBeat, 32.0, 1e-9);   // what is left over is at the section's end

    const auto coarse = buildPads (song, 2);
    checkTiles (coarse, song);
    REQUIRE (coarse.size() == 5);
    CHECK_NEAR (coarse[1].endBeat, 10.0, 1e-9);
    CHECK_NEAR (coarse[2].startBeat, 10.0, 1e-9);
    CHECK_NEAR (coarse[2].endBeat, 18.0, 1e-9);
    CHECK_NEAR (coarse[3].endBeat, 26.0, 1e-9);

    const auto halves = buildPads (song, 0.5);
    checkTiles (halves, song);
    CHECK_NEAR (halves[5].startBeat, 10.0, 1e-9);
    CHECK_NEAR (halves[5].endBeat, 12.0, 1e-9);
}

TEST_CASE ("SongGrid: a beat too many in one section leaves the sections after it in whole pads")
{
    // A verse of 8 bars and a beat, then sections of 4 bars each: the shape of a song
    // with a bar of 5/4 at the end of its verse.
    Song song;
    song.id = "test";
    song.sections = { { "Verse", 0.0, 0x100000 }, { "Pre", 33.0, 0x200000 }, { "Chorus", 49.0, 0x300000 } };
    song.lengthBeats = 65.0;

    const auto pads = buildPads (song, 1);
    checkTiles (pads, song);
    REQUIRE (pads.size() == 17);
    CHECK_NEAR (pads[8].startBeat, 32.0, 1e-9); // the one beat over, on a pad of its own
    CHECK_NEAR (pads[8].endBeat, 33.0, 1e-9);
    for (size_t i = 9; i < pads.size(); ++i)
        CHECK_NEAR (pads[i].endBeat - pads[i].startBeat, 4.0, 1e-9);

    const auto fours = buildPads (song, 4);
    REQUIRE (fours.size() == 5);
    CHECK_NEAR (fours[1].endBeat - fours[1].startBeat, 16.0, 1e-9);
    CHECK_NEAR (fours[2].endBeat - fours[2].startBeat, 1.0, 1e-9);
    CHECK_NEAR (fours[3].endBeat - fours[3].startBeat, 16.0, 1e-9);
    CHECK_NEAR (fours[4].endBeat - fours[4].startBeat, 16.0, 1e-9);
}

TEST_CASE ("SongGrid: other time signatures use their own bar length")
{
    const Song song = makeSong ({ 0, 2 }, 4, 6, 8);
    const auto pads = buildPads (song, 1);
    REQUIRE (pads.size() == 4);
    checkTiles (pads, song);
    CHECK_NEAR (pads[0].endBeat, 3.0, 1e-9);
    CHECK (pads[2].section == 1);
}

TEST_CASE ("SongGrid: an empty or broken song has no pads")
{
    Song song;
    CHECK (buildPads (song, 1).empty());
    song = makeSong ({ 0 }, 0);
    CHECK (buildPads (song, 1).empty());
}

TEST_CASE ("SongGrid: out of range resolutions are clamped")
{
    const Song song = makeSong ({ 0 }, 64);
    CHECK (buildPads (song, 0).size() == 64 * 16);
    CHECK (buildPads (song, -5).size() == 64 * 16);
    CHECK (buildPads (song, 1000).size() == 2);
}

TEST_CASE ("SongGrid: the fitted resolution is the finest that fits")
{
    CHECK (fitBarsPerPad (makeSong ({ 0 }, 48), 64) == 1);
    CHECK (fitBarsPerPad (makeSong ({ 0 }, 64), 64) == 1);
    CHECK (fitBarsPerPad (makeSong ({ 0 }, 65), 64) == 2);
    CHECK (fitBarsPerPad (makeSong ({ 0 }, 128), 64) == 2);
    CHECK (fitBarsPerPad (makeSong ({ 0 }, 200), 64) == 4);
    CHECK (fitBarsPerPad (makeSong ({ 0 }, 100000), 64) == 32);

    // Section boundaries cost pads, so the fit counts real pads rather than bars.
    const Song choppy = makeSong ({ 0, 3, 6, 9, 12, 15, 18, 21 }, 24);
    CHECK (fitBarsPerPad (choppy, 24) == 1);
    CHECK ((int) buildPads (choppy, fitBarsPerPad (choppy, 12)).size() <= 12);
    CHECK (fitBarsPerPad (choppy, 12) == 4);
}

TEST_CASE ("SongGrid: zooming steps through powers of two and stops at the ends")
{
    CHECK (coarserBarsPerPad (1) == 2);
    CHECK (coarserBarsPerPad (16) == 32);
    CHECK (coarserBarsPerPad (32) == 32);
    CHECK (finerBarsPerPad (32) == 16);
    CHECK (finerBarsPerPad (2) == 1);
    CHECK (finerBarsPerPad (1) == 0.5);
    CHECK (finerBarsPerPad (0.125) == 0.0625);
    CHECK (finerBarsPerPad (minBarsPerPad) == minBarsPerPad);
    CHECK (coarserBarsPerPad (0.5) == 1);
}

TEST_CASE ("SongGrid: zoomed inside the bars, each bar is split evenly")
{
    // 4/4, a section starting on the third beat of bar 2.
    Song song = makeSong ({ 0 }, 4);
    song.sections.push_back ({ "late", 6.0, 0x00ff00 });

    const auto halves = buildPads (song, 0.5);
    REQUIRE (halves.size() == 8);
    CHECK (halves[0].startBeat == 0.0);
    CHECK (halves[0].endBeat == 2.0);
    CHECK (halves[3].startBeat == 6.0);        // the section's first pad
    CHECK (halves[3].section == 1);

    const auto beats = buildPads (song, 0.25);
    CHECK (beats.size() == 16);
    CHECK (beats[5].startBeat == 5.0);
    CHECK (beats[5].endBeat == 6.0);

    const auto sixteenths = buildPads (song, minBarsPerPad);
    CHECK (sixteenths.size() == 64);
    CHECK (sixteenths[1].startBeat == 0.25);
    CHECK (padAt (sixteenths, 6.3) == 25);

    // Each takes a whole column, as wide as it is long at its zoom.
    const auto places = placePads (beats, 0.25, 4.0, 16, 0.1);
    CHECK (places[0].width == 1.0);
    CHECK (places[15].row == 0);
}

TEST_CASE ("SongGrid: finding the pad under a beat")
{
    const Song song = makeSong ({ 0, 4 }, 8);
    const auto pads = buildPads (song, 2);
    REQUIRE (pads.size() == 4);
    CHECK (padAt (pads, 0.0) == 0);
    CHECK (padAt (pads, 7.99) == 0);
    CHECK (padAt (pads, 8.0) == 1);
    CHECK (padAt (pads, 31.99) == 3);
    CHECK (padAt (pads, 32.0) == -1);
    CHECK (padAt (pads, -0.01) == -1);
    CHECK (padAt ({}, 0.0) == -1);
}

TEST_CASE ("SongGrid: two pads make a loop range in either order")
{
    const Song song = makeSong ({ 0, 4 }, 8);
    const auto pads = buildPads (song, 1);

    const auto forward = rangeOfPads (pads, 2, 5);
    CHECK_NEAR (forward.start, 8.0, 1e-9);
    CHECK_NEAR (forward.end, 24.0, 1e-9);

    const auto backward = rangeOfPads (pads, 5, 2);
    CHECK_NEAR (backward.start, 8.0, 1e-9);
    CHECK_NEAR (backward.end, 24.0, 1e-9);

    const auto single = rangeOfPads (pads, 3, 3);
    CHECK_NEAR (single.start, 12.0, 1e-9);
    CHECK_NEAR (single.end, 16.0, 1e-9);
    CHECK (single.contains (12.0));
    CHECK (! single.contains (16.0));

    CHECK (rangeOfPads (pads, -1, 2).isEmpty());
    CHECK (rangeOfPads (pads, 0, 99).isEmpty());
}

TEST_CASE ("SongGrid: a pad picks the whole of its section")
{
    const Song song = makeSong ({ 0, 4, 6 }, 8);
    const auto pads = buildPads (song, 1);

    const auto first = rangeOfSection (pads, 2);
    CHECK_NEAR (first.start, 0.0, 1e-9);
    CHECK_NEAR (first.end, 16.0, 1e-9);

    const auto middle = rangeOfSection (pads, 4);
    CHECK_NEAR (middle.start, 16.0, 1e-9);
    CHECK_NEAR (middle.end, 24.0, 1e-9);

    const auto last = rangeOfSection (pads, 7);
    CHECK_NEAR (last.start, 24.0, 1e-9);
    CHECK_NEAR (last.end, 32.0, 1e-9);

    CHECK (rangeOfSection (pads, -1).isEmpty());
    CHECK (rangeOfSection (pads, 99).isEmpty());
}

TEST_CASE ("SongGrid: pads are as wide as they are long, and wrap into rows")
{
    // Sections at bars 0, 6 and 8 at four bars a pad: 4, 2, 2, 4 and 4 bars.
    const Song song = makeSong ({ 0, 6, 8 }, 16);
    const auto pads = buildPads (song, 4);
    REQUIRE (pads.size() == 5);

    const auto places = placePads (pads, 4, song.beatsPerBar(), 2, 0.1);
    REQUIRE (places.size() == 5);
    const double expected[][3] = { { 0, 0.0, 1.0 }, { 0, 1.0, 0.5 }, { 0, 1.5, 0.5 }, { 1, 0.0, 1.0 }, { 1, 1.0, 1.0 } };
    for (size_t i = 0; i < places.size(); ++i)
    {
        CHECK (places[i].row == (int) expected[i][0]);
        CHECK_NEAR (places[i].x, expected[i][1], 1e-9);
        CHECK_NEAR (places[i].width, expected[i][2], 1e-9);
    }

    // A pad that would run past the end of a row starts the next one.
    const auto narrow = placePads (pads, 4, song.beatsPerBar(), 1, 0.1);
    CHECK (narrow[1].row == 1);
    CHECK (narrow[2].row == 1);
    CHECK_NEAR (narrow[2].x, 0.5, 1e-9);
    CHECK (narrow[3].row == 2);
}

TEST_CASE ("SongGrid: a very short pad keeps a width that can be tapped")
{
    // One bar of intro, then a long section, at 32 bars a pad.
    const Song song = makeSong ({ 0, 1 }, 65);
    const auto pads = buildPads (song, 32);
    const auto places = placePads (pads, 32, song.beatsPerBar(), 16, 0.25);
    REQUIRE (places.size() == 3);
    CHECK_NEAR (places[0].width, 0.25, 1e-9);
    CHECK_NEAR (places[1].x, 0.25, 1e-9);
    CHECK_NEAR (places[1].width, 1.0, 1e-9);
    CHECK_NEAR (places[2].width, 1.0, 1e-9);
}
