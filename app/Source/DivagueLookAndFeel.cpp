#include "DivagueLookAndFeel.h"

juce::Colour palette::accentForMode (int mode)
{
    switch (mode)
    {
        case 0:  return juce::Colour (0xffff4d6d); // modern: hot red
        case 1:  return juce::Colour (0xffffa53a); // boogie: amber
        default: return juce::Colour (0xff4fd6ff); // clean: ice blue
    }
}

DivagueLookAndFeel::DivagueLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, palette::background);
    setColour (juce::Label::textColourId, palette::text);
}

juce::Font DivagueLookAndFeel::font (float height, bool bold)
{
    return juce::Font (juce::FontOptions (height, bold ? juce::Font::bold : juce::Font::plain));
}

void DivagueLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos,
                                           float startAngle, float endAngle, juce::Slider& slider)
{
    const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat();
    const float size = juce::jmin (bounds.getWidth(), bounds.getHeight());
    const auto centre = bounds.getCentre();
    const float arcRadius = size * 0.5f - size * 0.06f;
    const float arcWidth = juce::jmax (2.5f, size * 0.07f);
    const float angle = startAngle + sliderPos * (endAngle - startAngle);
    const bool enabled = slider.isEnabled();
    const auto colour = enabled ? accent : palette::dimText.withAlpha (0.5f);

    juce::Path track;
    track.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, startAngle, endAngle, true);
    g.setColour (palette::track);
    g.strokePath (track, juce::PathStrokeType (arcWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    juce::Path value;
    value.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, startAngle, angle, true);
    g.setColour (colour);
    g.strokePath (value, juce::PathStrokeType (arcWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float bodyRadius = arcRadius - arcWidth * 1.15f;
    const auto body = juce::Rectangle<float> (bodyRadius * 2.0f, bodyRadius * 2.0f).withCentre (centre);
    g.setGradientFill (juce::ColourGradient (palette::knobBody.brighter (0.25f), centre.x, body.getY(),
                                             palette::knobBody.darker (0.35f), centre.x, body.getBottom(), false));
    g.fillEllipse (body);
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.drawEllipse (body, 1.0f);

    juce::Path pointer;
    const float pointerLength = bodyRadius * 0.55f, pointerWidth = juce::jmax (2.0f, size * 0.05f);
    pointer.addRoundedRectangle (-pointerWidth * 0.5f, -bodyRadius * 0.9f, pointerWidth, pointerLength, pointerWidth * 0.5f);
    g.setColour (enabled ? palette::text : palette::dimText);
    g.fillPath (pointer, juce::AffineTransform::rotation (angle).translated (centre.x, centre.y));
}

void DivagueLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour&, bool, bool down)
{
    const auto bounds = button.getLocalBounds().toFloat().reduced (1.0f);
    const float radius = juce::jmin (9.0f, bounds.getHeight() * 0.35f);
    const bool on = button.getToggleState();
    const auto colour = button.findColour (juce::TextButton::buttonOnColourId, true);
    const auto fill = on ? (button.isColourSpecified (juce::TextButton::buttonOnColourId) ? colour : accent) : palette::panelEdge;

    g.setColour (down ? fill.brighter (0.15f) : fill);
    g.fillRoundedRectangle (bounds, radius);
    if (! on)
    {
        g.setColour (palette::track);
        g.drawRoundedRectangle (bounds, radius, 1.0f);
    }
}

void DivagueLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button, bool, bool)
{
    const bool on = button.getToggleState();
    g.setFont (font (juce::jmin (15.0f, (float) button.getHeight() * 0.42f)));
    g.setColour (on ? palette::background : palette::text.withAlpha (button.isEnabled() ? 0.9f : 0.4f));
    g.drawFittedText (button.getButtonText(), button.getLocalBounds().reduced (4, 0), juce::Justification::centred, 1, 0.8f);
}
