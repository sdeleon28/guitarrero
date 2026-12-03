#include "TestFramework.h"

#include "guitarrero/LaunchFlash.h"

using namespace guitarrero;

namespace
{
    // Launched at beat 0 of a song whose band starts at beat 8, after two bars of preamble.
    LaunchFlash inPreamble (double beat) { return launchFlashAt (beat, 0.0, 8.0, 4.0); }

    Song songOpeningWith (const std::string& title, const std::string& firstSection, double secondAt)
    {
        Song song;
        song.title = title;
        song.lengthBeats = 200.0;
        song.sections = { { firstSection, 0.0, 0xd89c0e }, { "intro", secondAt, 0x44c8fe } };
        return song;
    }
}

TEST_CASE ("LaunchFlash: a song's preamble is its opening section named after it, up to four bars")
{
    CHECK (preambleEnd (songOpeningWith ("01-TA-INCENDIAO", "01-TA-INCENDIAO", 8.0)) == 8.0);
    CHECK (preambleEnd (songOpeningWith ("Flissa", " flissa ", 8.0)) == 8.0);
    CHECK (preambleEnd (songOpeningWith ("Flissa", "intro", 8.0)) == 0.0);
    CHECK (preambleEnd (songOpeningWith ("Flissa", "Flissa", 20.0)) == 0.0);    // five bars: the song itself

    auto alone = songOpeningWith ("Flissa", "Flissa", 8.0);
    alone.sections.pop_back();
    CHECK (preambleEnd (alone) == 0.0);
}

TEST_CASE ("LaunchFlash: two bars of 4/4 count 1, 3, then 1 2 3 4, each count shown until the next")
{
    CHECK (inPreamble (0.0).count == 1);
    CHECK (inPreamble (1.5).count == 1);
    CHECK (inPreamble (2.0).count == 3);
    CHECK (inPreamble (3.9).count == 3);
    CHECK (inPreamble (4.0).count == 1);
    CHECK (inPreamble (5.0).count == 2);
    CHECK (inPreamble (6.0).count == 3);
    CHECK (inPreamble (7.0).count == 4);
    CHECK (inPreamble (7.5).count == 4);

    // Gone as the band starts.
    CHECK (inPreamble (7.9).showing);
    CHECK (! inPreamble (8.0).showing);
    CHECK (! inPreamble (12.0).showing);

    // The same before beat 0, for a launch that counts in ahead of the song.
    CHECK (launchFlashAt (-8.0, -8.0, 0.0, 4.0).count == 1);
    CHECK (launchFlashAt (-6.0, -8.0, 0.0, 4.0).count == 3);
    CHECK (launchFlashAt (-1.0, -8.0, 0.0, 4.0).count == 4);
    CHECK (! launchFlashAt (0.0, -8.0, 0.0, 4.0).showing);
}

TEST_CASE ("LaunchFlash: each count pulses, bright as it comes and dying down until the next")
{
    CHECK (inPreamble (0.0).title == 1.0f);
    CHECK (inPreamble (0.0).countLevel == 1.0f);

    // The half-note counts die down over two beats, without a jump on the beat between.
    CHECK (inPreamble (0.9).title > inPreamble (1.1).title);
    CHECK (std::abs (inPreamble (0.999).title - inPreamble (1.001).title) < 0.01f);
    CHECK (inPreamble (1.9).title < inPreamble (2.0).title);

    // Each new count lights up again, the quarter notes dying down within their beat.
    CHECK (inPreamble (4.9).title < inPreamble (5.0).title);
    CHECK (inPreamble (5.0).title > inPreamble (5.5).title);
    CHECK (inPreamble (5.99).title < 0.5f * inPreamble (5.0).title);
}

TEST_CASE ("LaunchFlash: the name and count fade to black over the whole count-in, the screen behind covered until the band starts")
{
    // Each count is a little dimmer than the one before.
    float last = 2.0f;
    for (double count : { 0.0, 2.0, 4.0, 5.0, 6.0, 7.0 })
    {
        CHECK (inPreamble (count).title < last);
        last = inPreamble (count).title;
    }
    CHECK (last > 0.4f);                                    // the 4 still shows well
    CHECK (inPreamble (7.97).title < 0.1f);

    for (double beat : { 0.0, 3.0, 6.5, 7.7 })
        CHECK (inPreamble (beat).backdrop == 1.0f);
    CHECK (inPreamble (7.9).backdrop < 1.0f);
}

TEST_CASE ("LaunchFlash: a launch into the count-in counts only the beats left")
{
    // Launched late, on the second bar.
    CHECK (launchFlashAt (4.0, 4.0, 8.0, 4.0).count == 1);
    CHECK (launchFlashAt (7.0, 4.0, 8.0, 4.0).count == 4);
    CHECK (! launchFlashAt (3.0, 4.0, 8.0, 4.0).showing);

    // A note that arrived late started the song a little way in: its first count still shows.
    CHECK (launchFlashAt (0.3, 0.3, 8.0, 4.0).count == 1);

    // Launched between counts: the name, dim, until the next count.
    const auto between = launchFlashAt (1.0, 1.0, 8.0, 4.0);
    CHECK (between.showing);
    CHECK (between.count == 0);
    CHECK (launchFlashAt (2.0, 1.0, 8.0, 4.0).count == 3);
}

TEST_CASE ("LaunchFlash: 3/4 counts 1, 3, then 1 2 3")
{
    CHECK (launchFlashAt (0.0, 0.0, 6.0, 3.0).count == 1);
    CHECK (launchFlashAt (1.0, 0.0, 6.0, 3.0).count == 1);
    CHECK (launchFlashAt (2.0, 0.0, 6.0, 3.0).count == 3);
    CHECK (launchFlashAt (3.0, 0.0, 6.0, 3.0).count == 1);
    CHECK (launchFlashAt (4.0, 0.0, 6.0, 3.0).count == 2);
    CHECK (launchFlashAt (5.0, 0.0, 6.0, 3.0).count == 3);
}

TEST_CASE ("LaunchFlash: a song launched without a count-in flashes its name for a beat")
{
    CHECK (launchFlashAt (4.0, 4.0, 0.0, 4.0).showing);
    CHECK (launchFlashAt (4.0, 4.0, 0.0, 4.0).count == 0);
    CHECK (launchFlashAt (4.5, 4.0, 0.0, 4.0).title < launchFlashAt (4.0, 4.0, 0.0, 4.0).title);
    CHECK (! launchFlashAt (5.0, 4.0, 0.0, 4.0).showing);
    CHECK (launchFlashAt (0.2, 0.2, 0.0, 4.0).showing);
}
