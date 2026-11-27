#pragma once

#include "Controller.h"
#include "SyncService.h"
#include "ui/Theme.h"

class PerformScreen;

/// The app's window: a rail of screens on the left and the chosen screen beside it.
class MainComponent final : public juce::Component, private juce::Timer
{
public:
    enum Screen { play = 0, mix, song, setlists, tones, tuner, settings, numScreens };

    MainComponent (Controller& controllerToUse, SyncService& syncToUse, const juce::String& startupError);
    ~MainComponent() override;

    void showScreen (Screen screen);

    /// The screen with a name ("play", "mix", "song", "setlists", "tones", "tuner", "settings"), for snapshots.
    static Screen screenNamed (const juce::String& name);

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    void timerCallback() override;
    void showMuteState();
    void showSaveState();

    Controller& controller;
    SyncService& sync;
    GuitarreroLookAndFeel lookAndFeel;

    std::array<juce::TextButton, (size_t) numScreens> railButtons;
    std::array<std::unique_ptr<juce::Component>, (size_t) numScreens> screens;
    PerformScreen* perform = nullptr;
    Screen current = play;

    juce::TextButton muteButton;    // the kill switch, in the top right corner of every screen
    juce::TextButton saveButton;    // beside it, lit while there are edits not saved
    juce::String notice;            // a startup problem shown along the top
    juce::Rectangle<int> noticeArea;

    class CatchUpOverlay;
    std::unique_ptr<CatchUpOverlay> catchUpOverlay;     // over everything while the library catches up with the server
    void showCatchUp();
};
