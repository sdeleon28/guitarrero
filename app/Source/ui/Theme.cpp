#include "Theme.h"

juce::Font theme::font (float height, bool emphasised)
{
    return juce::Font (juce::FontOptions ("Helvetica Neue", height, juce::Font::plain).withStyle (emphasised ? "Medium" : "Regular"));
}

juce::Colour theme::sectionColour (std::uint32_t rgb)
{
    const auto colour = juce::Colour ((juce::uint32) (0xff000000u | rgb));
    // Bitwig's palette runs from near black to very bright; keep every section readable.
    const float brightness = juce::jlimit (0.45f, 0.92f, colour.getBrightness());
    const float saturation = juce::jmin (0.85f, colour.getSaturation());
    return juce::Colour::fromHSV (colour.getHue(), saturation, brightness, 1.0f);
}

juce::Colour theme::textOn (juce::Colour fill)
{
    return fill.getPerceivedBrightness() > 0.55f ? juce::Colour (0xff101114) : juce::Colour (0xfff4f5f7);
}

GuitarreroLookAndFeel::GuitarreroLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, theme::background);
    setColour (juce::Label::textColourId, theme::text);
    setColour (juce::TextButton::buttonColourId, theme::raised);
    setColour (juce::TextButton::buttonOnColourId, theme::active);
    setColour (juce::TextButton::textColourOffId, theme::text);
    setColour (juce::TextButton::textColourOnId, theme::textOn (theme::active));

    setColour (juce::PopupMenu::backgroundColourId, theme::raised);
    setColour (juce::PopupMenu::textColourId, theme::text);
    setColour (juce::PopupMenu::headerTextColourId, theme::dim);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, theme::active);
    setColour (juce::PopupMenu::highlightedTextColourId, theme::textOn (theme::active));

    setColour (juce::AlertWindow::backgroundColourId, theme::surface);
    setColour (juce::AlertWindow::textColourId, theme::text);
    setColour (juce::AlertWindow::outlineColourId, theme::line);

    setColour (juce::TextEditor::backgroundColourId, theme::raised);
    setColour (juce::TextEditor::textColourId, theme::text);
    setColour (juce::TextEditor::outlineColourId, theme::line);
    setColour (juce::TextEditor::focusedOutlineColourId, theme::dim);
    setColour (juce::TextEditor::highlightColourId, theme::faint);
    setColour (juce::CaretComponent::caretColourId, theme::text);

    setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::ScrollBar::thumbColourId, theme::line);
}

void GuitarreroLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour&, bool, bool down)
{
    const auto bounds = button.getLocalBounds().toFloat().reduced (0.5f);
    const float radius = juce::jmin (theme::corner, bounds.getHeight() * 0.5f);
    const bool on = button.getToggleState();
    const bool danger = (bool) button.getProperties().getWithDefault (buttonStyle::danger, false);
    const bool quiet = (bool) button.getProperties().getWithDefault (buttonStyle::quiet, false);

    juce::Colour fill = on ? (danger ? theme::record : theme::active)
                           : (quiet ? juce::Colours::transparentBlack : theme::raised);
    if (down)
        fill = on ? fill.darker (0.12f) : theme::line;
    if (! button.isEnabled())
        fill = fill.withMultipliedAlpha (0.5f);

    g.setColour (fill);
    g.fillRoundedRectangle (bounds, radius);

    if (quiet && ! on)
    {
        g.setColour (theme::line);
        g.drawRoundedRectangle (bounds, radius, 1.0f);
    }
}

juce::Font GuitarreroLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    return theme::font (juce::jlimit (12.0f, 15.0f, (float) buttonHeight * 0.36f), true);
}

void GuitarreroLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button, bool, bool)
{
    const bool on = button.getToggleState();
    const bool danger = (bool) button.getProperties().getWithDefault (buttonStyle::danger, false);
    const auto fill = on ? (danger ? theme::record : theme::active) : theme::raised;

    const bool dimmed = (bool) button.getProperties().getWithDefault (buttonStyle::dimmed, false);
    juce::Colour colour = on ? theme::textOn (fill) : (danger ? theme::record.brighter (0.2f) : theme::text);
    if (dimmed)
        colour = on ? colour.withAlpha (0.45f) : theme::faint;
    if (! button.isEnabled())
        colour = theme::faint;

    g.setFont (getTextButtonFont (button, button.getHeight()));
    g.setColour (colour);
    const bool wraps = (bool) button.getProperties().getWithDefault (buttonStyle::twoLines, false);
    g.drawFittedText (button.getButtonText(), button.getLocalBounds().reduced (6, 0), juce::Justification::centred, wraps ? 2 : 1, 0.8f);
}

juce::Font GuitarreroLookAndFeel::getPopupMenuFont()          { return theme::font (16.0f); }
juce::Font GuitarreroLookAndFeel::getAlertWindowTitleFont()   { return theme::font (18.0f, true); }
juce::Font GuitarreroLookAndFeel::getAlertWindowMessageFont() { return theme::font (15.0f); }
juce::Font GuitarreroLookAndFeel::getAlertWindowFont()        { return theme::font (15.0f); }
juce::Font GuitarreroLookAndFeel::getLabelFont (juce::Label& label)
{
    return theme::font (label.getFont().getHeight());
}

void GuitarreroLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    g.fillAll (theme::raised);
    g.setColour (theme::line);
    g.drawRect (0, 0, width, height, 1);
}

void GuitarreroLookAndFeel::drawScrollbar (juce::Graphics& g, juce::ScrollBar&, int x, int y, int width, int height, bool vertical,
                                        int thumbStart, int thumbSize, bool, bool)
{
    if (thumbSize <= 0)
        return;
    const auto thumb = vertical ? juce::Rectangle<int> (x + width / 2 - 2, thumbStart, 4, thumbSize)
                                : juce::Rectangle<int> (thumbStart, y + height / 2 - 2, thumbSize, 4);
    g.setColour (theme::line);
    g.fillRoundedRectangle (thumb.toFloat(), 2.0f);
}

void GuitarreroLookAndFeel::drawAlertBox (juce::Graphics& g, juce::AlertWindow& alert, const juce::Rectangle<int>& textArea, juce::TextLayout& layout)
{
    const auto bounds = alert.getLocalBounds().toFloat();
    g.setColour (theme::surface);
    g.fillRoundedRectangle (bounds, theme::corner);
    g.setColour (theme::line);
    g.drawRoundedRectangle (bounds.reduced (0.5f), theme::corner, 1.0f);
    g.setColour (theme::text);
    layout.draw (g, textArea.toFloat());
}
