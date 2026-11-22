#pragma once

#include "../Controller.h"
#include "Widgets.h"

/// The current song's set-up: which tones it uses, its program change, its
/// reference take and its tone changes. Levels are on the mix screen.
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
            takeCaption { "Reference take" }, changesCaption { "Tone changes and fades" };

    std::array<juce::TextButton, (size_t) guitarrero::ToneRack::numSlots> toneButtons;

    juce::TextButton boardsButton { "Boards" };
    juce::TextButton programDown { "-" }, programUp { "+" };
    juce::String programText;
    juce::Rectangle<int> programArea;

    juce::TextButton takeRecord { "Record" }, takePlay { "Listen" }, takeDelete { "Delete" };
    juce::TextButton clearAutomation { "Clear tone changes and fades" };
};
