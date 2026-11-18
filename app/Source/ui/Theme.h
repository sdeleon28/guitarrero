#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

/// The one look shared by every screen: neutral, flat and quiet, so that the
/// only saturated colours on screen are the song's own: its sections, and the
/// faders of its mixer.
namespace theme
{
    const juce::Colour background { 0xff0e0f11 };
    const juce::Colour surface    { 0xff16181b };   // panels and list rows
    const juce::Colour raised     { 0xff202328 };   // buttons, tracks
    const juce::Colour line       { 0xff2c3036 };   // hairlines
    const juce::Colour text       { 0xffeceef1 };
    const juce::Colour dim        { 0xff8c929b };   // secondary text
    const juce::Colour faint      { 0xff5b6169 };   // disabled, hints
    const juce::Colour active     { 0xffe9ebef };   // fill of whatever is on or selected
    const juce::Colour record     { 0xffe5484d };
    const juce::Colour good       { 0xff46b98a };
    const juce::Colour warning    { 0xffe0a53a };

    constexpr float corner = 9.0f;
    constexpr int gap = 8;
    constexpr int rowHeight = 44;       // comfortable for a thumb

    juce::Font font (float height, bool emphasised = false);

    /// A section colour from a song (0xRRGGBB), toned to sit on the dark background.
    juce::Colour sectionColour (std::uint32_t rgb);

    /// Black or white, whichever reads better on a fill.
    juce::Colour textOn (juce::Colour fill);
}

class GuitarreroLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    GuitarreroLookAndFeel();

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool highlighted, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    juce::Font getPopupMenuFont() override;
    juce::Font getAlertWindowTitleFont() override;
    juce::Font getAlertWindowMessageFont() override;
    juce::Font getAlertWindowFont() override;
    juce::Font getLabelFont (juce::Label&) override;
    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;
    void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int width, int height, bool vertical,
                        int thumbStart, int thumbSize, bool mouseOver, bool mouseDown) override;
    void drawAlertBox (juce::Graphics&, juce::AlertWindow&, const juce::Rectangle<int>& textArea, juce::TextLayout&) override;
};

/// Property a button can carry to be drawn in the record colour when on.
namespace buttonStyle
{
    const juce::Identifier danger ("danger");   // on state uses the record colour
    const juce::Identifier quiet ("quiet");     // no fill when off, for secondary actions
    const juce::Identifier twoLines ("twoLines"); // long text may wrap, for tone names on small screens
    const juce::Identifier dimmed ("dimmed");     // text drawn faintly, for something that is switched off
}
