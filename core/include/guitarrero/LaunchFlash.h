#pragma once

#include "Song.h"

namespace guitarrero
{

/// What the screen shows while a song a note launched counts in: the song's name over
/// everything, pulsing on the beats the band counts, with the count itself.
///
/// The count-in runs from where the song was launched to where the band starts playing:
/// the end of the song's preamble, or beat 0 for a song without one. The band counts its
/// last bar on every beat and the bars before it every other beat (1, 3, 1 2 3 4 with two
/// bars of 4/4), each count pulsing until the next. The screen behind stays covered, and
/// the name and count fade to black over the whole count-in, gone as the band starts. A
/// song launched with no count-in to speak of flashes for a beat and fades.
struct LaunchFlash
{
    bool showing = false;
    int count = 0;              // the beat last counted, 1 for the bar's first; 0 for none
    float title = 0.0f;         // how strongly the name shows, 0..1
    float countLevel = 0.0f;    // how strongly the count shows, 0..1
    float backdrop = 0.0f;      // how much of the screen behind is covered, 0..1
};

/// Where a song's preamble ends: the bars counted in before the band plays, which open
/// the song as a section named after it (as GroupCtl names it), up to four bars long.
/// 0 for a song without one.
double preambleEnd (const Song& song);

/// The flash at a beat of the song, for a song launched at launchBeat whose band starts
/// playing at startBeat.
LaunchFlash launchFlashAt (double beat, double launchBeat, double startBeat, double beatsPerBar);

} // namespace guitarrero
