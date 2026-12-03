#include "TestFramework.h"

#include "guitarrero/LaunchFlash.h"

using namespace guitarrero;

TEST_CASE ("LaunchFlash: two bars of 4/4 count 1, 3, then 1 2 3 4")
{
    const auto countAt = [] (double beat) { return launchFlashAt (beat, -8.0, 4.0).count; };
    CHECK (countAt (-8.0) == 1);
    CHECK (countAt (-7.5) == 1);
    CHECK (countAt (-7.0) == 0);
    CHECK (countAt (-6.0) == 3);
    CHECK (countAt (-5.0) == 0);
    CHECK (countAt (-4.0) == 1);
    CHECK (countAt (-3.0) == 2);
    CHECK (countAt (-2.0) == 3);
    CHECK (countAt (-1.0) == 4);
    CHECK (countAt (-0.5) == 4);

    // The name shows the whole count-in, also between counted beats, and is gone with the song.
    CHECK (launchFlashAt (-7.0, -8.0, 4.0).showing);
    CHECK (launchFlashAt (-7.0, -8.0, 4.0).title > 0.0f);
    CHECK (! launchFlashAt (0.0, -8.0, 4.0).showing);
    CHECK (! launchFlashAt (3.0, -8.0, 4.0).showing);
}

TEST_CASE ("LaunchFlash: each counted beat pulses, bright on the beat and dying down over it")
{
    const auto onBeat = launchFlashAt (-6.0, -8.0, 4.0);
    const auto later = launchFlashAt (-4.6, -8.0, 4.0);     // into the uncounted beat after it
    const auto lateInBeat = launchFlashAt (-5.05, -8.0, 4.0);
    CHECK (onBeat.title == 1.0f);
    CHECK (onBeat.countLevel == 1.0f);
    CHECK (lateInBeat.title < onBeat.title);
    CHECK (later.countLevel == 0.0f);
    CHECK (later.title > 0.0f);
    CHECK (later.title < onBeat.title);
}

TEST_CASE ("LaunchFlash: it fades out over the count-in's last beat")
{
    CHECK (launchFlashAt (-1.5, -8.0, 4.0).backdrop == 1.0f);
    CHECK_NEAR (launchFlashAt (-0.5, -8.0, 4.0).backdrop, 0.5, 1e-6);
    CHECK (launchFlashAt (-0.01, -8.0, 4.0).title < 0.05f);
}

TEST_CASE ("LaunchFlash: a shorter count-in counts only the beats it has; 3/4 counts 1, 3, then 1 2 3")
{
    CHECK (launchFlashAt (-3.0, -3.0, 4.0).count == 2);
    CHECK (launchFlashAt (-1.0, -3.0, 4.0).count == 4);
    CHECK (launchFlashAt (-4.0, -3.0, 4.0).count == 0);        // before the launch: nothing
    CHECK (! launchFlashAt (-4.0, -3.0, 4.0).showing);

    // A launch a little late on its first beat still counts it.
    CHECK (launchFlashAt (-7.98, -7.98, 4.0).count == 1);

    CHECK (launchFlashAt (-6.0, -6.0, 3.0).count == 1);
    CHECK (launchFlashAt (-5.0, -6.0, 3.0).count == 0);
    CHECK (launchFlashAt (-4.0, -6.0, 3.0).count == 3);
    CHECK (launchFlashAt (-3.0, -6.0, 3.0).count == 1);
    CHECK (launchFlashAt (-2.0, -6.0, 3.0).count == 2);
    CHECK (launchFlashAt (-1.0, -6.0, 3.0).count == 3);
}

TEST_CASE ("LaunchFlash: a song launched without a count-in flashes its name for a beat")
{
    CHECK (launchFlashAt (4.0, 4.0, 4.0).showing);
    CHECK (launchFlashAt (4.0, 4.0, 4.0).count == 0);
    CHECK (launchFlashAt (4.5, 4.0, 4.0).title < launchFlashAt (4.0, 4.0, 4.0).title);
    CHECK (! launchFlashAt (5.0, 4.0, 4.0).showing);
    CHECK (launchFlashAt (-0.5, -0.5, 4.0).showing);
}
