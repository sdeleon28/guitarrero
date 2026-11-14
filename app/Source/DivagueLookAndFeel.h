#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace palette
{
    const juce::Colour background { 0xff0d0b13 };
    const juce::Colour panel      { 0xff17141f };
    const juce::Colour panelEdge  { 0xff262231 };
    const juce::Colour knobBody   { 0xff25212f };
    const juce::Colour track      { 0xff34303f };
    const juce::Colour text       { 0xffece8f4 };
    const juce::Colour dimText    { 0xff8d879b };
    const juce::Colour warning    { 0xffffc857 };
    const juce::Colour danger     { 0xffff4d5e };

    juce::Colour accentForMode (int mode);
}

class DivagueLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    DivagueLookAndFeel();

    void setAccent (juce::Colour c) { accent = c; }
    juce::Colour getAccent() const { return accent; }

    static juce::Font font (float height, bool bold = true);

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float rotaryStartAngle, float rotaryEndAngle, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool highlighted, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;

private:
    juce::Colour accent { 0xffff4d6d };
};
