#include "guitarrero/LaunchFlash.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace guitarrero
{

namespace
{
    std::string folded (const std::string& text)
    {
        const auto first = text.find_first_not_of (" \t");
        const auto last = text.find_last_not_of (" \t");
        std::string out = first == std::string::npos ? std::string() : text.substr (first, last - first + 1);
        for (auto& c : out)
            c = (char) std::tolower ((unsigned char) c);
        return out;
    }

    // A count lights up at once and dies down until the next one, like a cursor blinking,
    // never quite out: the name stays on between counts.
    constexpr float resting = 0.25f;

    float pulse (double phase)
    {
        const auto falling = (float) std::clamp (1.0 - phase, 0.0, 1.0);
        return resting + (1.0f - resting) * falling * falling;
    }
}

double preambleEnd (const Song& song)
{
    if (song.sections.size() < 2 || song.sections.front().beat > 0.0
        || folded (song.sections.front().name) != folded (song.title) || folded (song.title).empty())
        return 0.0;
    const double end = song.sectionEnd (0);
    return end <= 4.0 * song.beatsPerBar() + 1.0e-6 ? end : 0.0;
}

LaunchFlash launchFlashAt (double beat, double launchBeat, double startBeat, double beatsPerBar)
{
    constexpr double slack = 1.0e-6;
    if (beat < launchBeat - 0.05)
        return {};

    // No count-in to speak of: a beat's flash from the launch, fading as it goes.
    const double span = startBeat - launchBeat;
    if (span < 1.0 - slack)
    {
        const double phase = beat - launchBeat;
        if (phase >= 1.0)
            return {};
        const auto fade = (float) (1.0 - phase);
        return { true, 0, fade, 0.0f, fade };
    }

    // Counted back from where the band starts: -1 is the last beat before it.
    const double ahead = beat - startBeat;
    if (ahead >= 0.0)
        return {};

    LaunchFlash flash;
    flash.showing = true;

    // Fading to black over the whole count-in, slowly at first; the screen behind shows
    // again only in the last moment, when there is next to nothing left to see.
    const double left = std::clamp (-ahead / span, 0.0, 1.0);
    const auto fade = (float) std::cbrt (left);
    flash.backdrop = (float) std::clamp (-ahead / 0.25, 0.0, 1.0);

    // The last count at or before this beat. A note that arrives late starts the song a
    // little way in: a count up to half a beat before the launch is still shown.
    constexpr double late = 0.5;
    const int barBeats = std::max (1, (int) std::lround (beatsPerBar));
    const double launchedAt = launchBeat - startBeat;
    const auto counted = [&] (double b)
    {
        const int inBar = (int) (((long long) b % barBeats + barBeats) % barBeats);
        return b >= launchedAt - late && (b >= -(double) barBeats - slack || inBar % 2 == 0);
    };
    const double beatStart = std::floor (ahead + slack);
    double countBeat = beatStart;
    while (countBeat >= launchedAt - late - 1.0 && ! counted (countBeat))
        countBeat -= 1.0;

    if (countBeat < launchedAt - late || ! counted (countBeat))
    {
        flash.title = resting * fade;
        return flash;
    }

    // Each count pulses until the next: a beat in the last bar, two in the bars before.
    double nextCount = countBeat + 1.0;
    while (nextCount < 0.0 && ! counted (nextCount))
        nextCount += 1.0;
    const double phase = (ahead - countBeat) / std::max (1.0, nextCount - countBeat);

    flash.count = (int) (((long long) countBeat % barBeats + barBeats) % barBeats) + 1;
    flash.title = pulse (phase) * fade;
    flash.countLevel = pulse (phase) * fade;
    return flash;
}

} // namespace guitarrero
