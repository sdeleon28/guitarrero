#include "guitarrero/LaunchFlash.h"

#include <algorithm>
#include <cmath>

namespace guitarrero
{

namespace
{
    // A counted beat lights up at once and dies down over the beat, like a cursor blinking;
    // between counted beats the name stays on, dimmer.
    constexpr float resting = 0.3f;

    float pulse (double phase)
    {
        const auto falling = (float) std::clamp (1.0 - phase, 0.0, 1.0);
        return resting + (1.0f - resting) * falling * falling;
    }
}

LaunchFlash launchFlashAt (double beat, double launchBeat, double beatsPerBar)
{
    constexpr double slack = 1.0e-6;
    if (beat < launchBeat - 0.05)
        return {};

    // No count-in to speak of: a beat's flash from the launch, fading as it goes.
    if (launchBeat > -1.0 + slack)
    {
        const double phase = beat - launchBeat;
        if (phase >= 1.0)
            return {};
        const auto fade = (float) (1.0 - phase);
        return { true, 0, fade, 0.0f, fade };
    }

    if (beat >= 0.0)
        return {};

    LaunchFlash flash;
    flash.showing = true;

    // Whole until the last beat, then fading out into the song.
    const auto fade = (float) std::clamp (-beat, 0.0, 1.0);
    flash.backdrop = fade;

    const double beatStart = std::floor (beat + slack);
    const double phase = beat - beatStart;
    const int barBeats = std::max (1, (int) std::lround (beatsPerBar));
    const int inBar = (int) (((long long) beatStart % barBeats + barBeats) % barBeats);
    const bool lastBar = beatStart >= -(double) barBeats - slack;
    const bool counted = beatStart >= launchBeat - 0.05 && (lastBar || inBar % 2 == 0);

    if (counted)
    {
        flash.count = inBar + 1;
        flash.title = pulse (phase) * fade;
        flash.countLevel = pulse (phase) * fade;
    }
    else
    {
        flash.title = resting * fade;
    }
    return flash;
}

} // namespace guitarrero
