#pragma once

#include "../Controller.h"
#include "Widgets.h"

/// The current song's set-up: which tones it uses and how loud, the backing
/// mix, its program change, its reference take and how passes are recorded.
class MixScreen final : public juce::Component, private juce::ChangeListener
{
public:
    explicit MixScreen (Controller& controllerToUse);
    ~MixScreen() override;

    void resized() override;
    void paint (juce::Graphics&) override;
    void visibilityChanged() override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void refresh();
    void rebuildStems();
    void chooseTone (int slot);
    void showBoards();

    Controller& controller;

    Caption tonesCaption { "Tones" }, backingCaption { "Backing" }, programCaption { "Program change" },
            takeCaption { "Reference take" }, recordCaption { "Tone changes snap to" };

    std::array<juce::TextButton, (size_t) divague::ToneRack::numSlots> toneButtons;
    std::array<ValueBar, (size_t) divague::ToneRack::numSlots> toneFaders;

    Segmented modeSwitch { { "Practice", "Live" } };
    juce::OwnedArray<ValueBar> stemFaders;
    juce::OwnedArray<juce::TextButton> stemMutes;
    juce::String backingNote;
    juce::Rectangle<int> backingNoteArea;

    juce::TextButton boardsButton { "Boards" };
    juce::TextButton programDown { "-" }, programUp { "+" };
    juce::String programText;
    juce::Rectangle<int> programArea;

    juce::TextButton takeRecord { "Record" }, takePlay { "Listen" }, takeDelete { "Delete" };
    Segmented gridSwitch { { "Free", "1/16", "Beat", "Bar" } };
    juce::TextButton clearAutomation { "Clear recorded changes" };
    std::string shownSong;
};
