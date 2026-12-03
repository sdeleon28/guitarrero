#pragma once

#include <memory>
#include <optional>

#include <juce_gui_basics/juce_gui_basics.h>

class Controller;

/// Over every screen while a song a note launched counts in: its name as big as the
/// screen takes, white on black, pulsing with the count the band plays, the count under
/// it, fading to black until the band starts. Lets every touch through to the screen below.
///
/// Drawn on every frame of the display, from a clock that runs smoothly at the song's
/// tempo and follows the transport, which only moves a block of audio at a time.
class LaunchFlashOverlay final : public juce::Component, private juce::Timer
{
public:
    explicit LaunchFlashOverlay (Controller& controllerToUse);
    ~LaunchFlashOverlay() override;

    /// Shows the current song's flash as it is at a beat of a launch from beat 0, standing still: for snapshots.
    void preview (double beat);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void start();
    void frame();
    void finish();
    double beatNow();

    Controller& controller;
    int seenLaunches = 0;
    int song = -1;
    double launchBeat = 0.0, startBeat = 0.0, beatsPerBar = 4.0, bpm = 120.0;
    juce::String title;

    // The clock: a beat at a time, carried on at the tempo and pulled gently towards the transport.
    double anchorBeat = 0.0, anchorMs = 0.0, shownBeat = 0.0;
    std::optional<double> previewBeat;

    juce::Image titleImage;     // the name drawn once, white on clear, at the size it is shown
    std::unique_ptr<juce::VBlankAttachment> vblank;
};
