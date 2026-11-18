#pragma once

#include "../Controller.h"
#include "Widgets.h"

/// A tuner: the note being played, large, and how far off it is. The guitar is
/// silent while this screen is showing.
class TunerScreen final : public juce::Component, private juce::Timer
{
public:
    explicit TunerScreen (Controller& controllerToUse);

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

private:
    void timerCallback() override;

    Controller& controller;
    juce::TextButton referenceDown { "-" }, referenceUp { "+" };
    juce::Rectangle<int> referenceArea;

    guitarrero::Tuner::Reading shown;
    double smoothedCents = 0.0;
    int quietTicks = 0;
};
