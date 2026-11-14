#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "AppState.h"
#include "AudioHost.h"
#include "DivagueLookAndFeel.h"

/// A rotary control with its name underneath.
class Knob final : public juce::Component
{
public:
    Knob (const juce::String& name, divague::Param param);

    void resized() override;
    void paint (juce::Graphics&) override;

    juce::Slider slider;
    const divague::Param param;

private:
    juce::String title;
};

/// Horizontal level meter with a clip indicator.
class LevelMeter final : public juce::Component
{
public:
    explicit LevelMeter (const juce::String& name) : title (name) {}
    void setLevel (float linearPeak);
    void setAccent (juce::Colour c) { accent = c; }
    void paint (juce::Graphics&) override;

private:
    juce::String title;
    juce::Colour accent { juce::Colours::white };
    float display = 0.0f;
    int clipHold = 0;
};

class MainComponent final : public juce::Component, private juce::Timer
{
public:
    MainComponent (AudioHost& host, AppState& state, const juce::String& startupError);
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void refreshFromState();
    void updateEnablement();
    void showDeviceMenu();
    Knob& addKnob (const juce::String& name, divague::Param p);
    juce::TextButton& styleToggle (juce::TextButton& b, divague::Param p);
    juce::Rectangle<int> safeBounds() const;

    AudioHost& host;
    AppState& state;
    DivagueLookAndFeel lookAndFeel;
    juce::String errorText;

    std::array<juce::TextButton, 3> modeButtons;
    juce::TextButton voicingButton, cabButton, muteButton, deviceButton, inputButton, bufferButton, resetButton;
    juce::TextButton boostToggle { "BOOST" }, cabToggle { "CAB" }, delayToggle { "DELAY" }, reverbToggle { "REVERB" };
    juce::OwnedArray<Knob> knobs;
    LevelMeter inputMeter { "IN" }, outputMeter { "OUT" };
    juce::Label statusLabel;
    juce::Rectangle<int> ampPanel, fxPanel;
    int statusCounter = 0;
};
