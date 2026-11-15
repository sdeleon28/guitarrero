#pragma once

#include "../Controller.h"
#include "Widgets.h"

/// How a control's position reads to a guitarist: "6.4", "320 ms", "+3.0 dB".
juce::String paramText (divague::Param param, float value);

/// Edits one tone, a module at a time: a row of chips picks the part of the
/// signal chain, and only that part's controls are shown.
///
/// It edits either a slot of the current song (moves are recorded as automation
/// while a pass is being recorded, and the bars follow automation on playback)
/// or a tone of the library directly.
class ToneEditor final : public juce::Component, private juce::Timer
{
public:
    explicit ToneEditor (Controller& controllerToUse);
    ~ToneEditor() override;

    /// Edit the tone in a slot of the current song.
    void showSlot (int slot);

    /// Edit a tone of the library, whether or not the current song uses it.
    void showTone (const std::string& toneId);

    /// Rebuilds after the tone, its amp or the song changed.
    void refresh();

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    struct Control
    {
        divague::Param param;
        std::unique_ptr<ValueBar> bar;
        std::unique_ptr<juce::TextButton> toggle;
    };

    void timerCallback() override;
    void showModule (divague::Module module);
    void buildControls();
    const divague::Tone* tone() const;
    float valueOf (divague::Param param) const;
    void setValue (divague::Param param, float value);
    void chooseAmp();
    void chooseCab();
    bool moduleIsOn (divague::Module module) const;
    static divague::Param switchOf (divague::Module module);

    Controller& controller;
    int slot = -1;                 // >= 0 when editing a slot of the song
    std::string toneId;            // otherwise the library tone being edited
    divague::Module module = divague::Module::amp;

    juce::OwnedArray<juce::TextButton> chips;
    std::vector<divague::Module> chipModules;
    std::vector<Control> controls;
    juce::TextButton ampButton, cabButton;
};
