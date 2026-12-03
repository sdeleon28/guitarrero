#pragma once

#include <optional>

#include <juce_gui_basics/juce_gui_basics.h>

class Controller;

/// Over every screen while a song a note launched counts in: its name as big as the
/// screen takes, white on black, pulsing on the beats the band counts, with the count
/// under it, fading out into the song. Lets every touch through to the screen below.
class LaunchFlashOverlay final : public juce::Component, private juce::Timer
{
public:
    explicit LaunchFlashOverlay (Controller& controllerToUse);

    /// Shows the current song's flash as it is at a beat of a two-bar count-in, standing still: for snapshots.
    void preview (double beat);

    void paint (juce::Graphics&) override;

private:
    void timerCallback() override;

    Controller& controller;
    int seenLaunches = 0;
    double launchBeat = 0.0;
    int song = -1;
    juce::String title;
    std::optional<double> previewBeat;
};
