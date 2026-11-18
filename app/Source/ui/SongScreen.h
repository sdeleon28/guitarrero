#pragma once

#include "../Controller.h"
#include "Widgets.h"

/// The current song's set-up: which tones it uses, its program change, its
/// reference take and how passes are recorded. Levels are on the mix screen.
class SongScreen final : public juce::Component, private juce::ChangeListener
{
public:
    explicit SongScreen (Controller& controllerToUse);
    ~SongScreen() override;

    void resized() override;
    void paint (juce::Graphics&) override;
    void visibilityChanged() override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void refresh();
    void chooseTone (int slot);
    void showBoards();

    Controller& controller;

    Caption tonesCaption { "Tones" }, programCaption { "Program change" },
            takeCaption { "Reference take" }, recordCaption { "Tone changes snap to" };

    std::array<juce::TextButton, (size_t) guitarrero::ToneRack::numSlots> toneButtons;

    juce::TextButton boardsButton { "Boards" };
    juce::TextButton programDown { "-" }, programUp { "+" };
    juce::String programText;
    juce::Rectangle<int> programArea;

    juce::TextButton takeRecord { "Record" }, takePlay { "Listen" }, takeDelete { "Delete" };
    Segmented gridSwitch { { "Free", "1/16", "Beat", "Bar" } };
    juce::TextButton clearAutomation { "Clear recorded changes" };
};
