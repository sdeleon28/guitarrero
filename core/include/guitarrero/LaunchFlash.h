#pragma once

namespace guitarrero
{

/// What the screen shows while a song a note launched counts in: the song's name over
/// everything, pulsing on the beats the band counts, with the count itself.
///
/// The band counts the last bar before the song on every beat and the bars before it on
/// every other beat (1, 3, 1 2 3 4 with two bars of 4/4). The flash lasts the count-in and
/// fades out on its last beat; a song launched with no count-in to speak of flashes for a
/// beat and fades.
struct LaunchFlash
{
    bool showing = false;
    int count = 0;              // the beat being counted, 1 for the bar's first; 0 for none
    float title = 0.0f;         // how strongly the name shows, 0..1
    float countLevel = 0.0f;    // how strongly the count shows, 0..1
    float backdrop = 0.0f;      // how much of the screen behind is covered, 0..1
};

/// The flash at a beat of the song, for a song launched at launchBeat (negative while
/// counting in to beat 0).
LaunchFlash launchFlashAt (double beat, double launchBeat, double beatsPerBar);

} // namespace guitarrero
