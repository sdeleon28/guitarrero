#pragma once

#include "../Controller.h"
#include "Widgets.h"

/// The current song's set-up: which tones it uses, the note that launches it and its
/// tone changes. Levels are on the mix screen; the reference take is recorded
/// from the play screen.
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

    Caption tonesCaption { "Tones" }, programCaption { "Launched by note" }, changesCaption { "Tone changes and fades" };

    std::array<juce::TextButton, (size_t) guitarrero::ToneRack::numSlots> toneButtons;

    juce::TextButton boardsButton { "Boards" };
    juce::TextButton programDown { "-" }, programUp { "+" };
    juce::String programText;
    juce::Rectangle<int> programArea;


    juce::TextButton clearAutomation { "Clear tone changes and fades" };
};
