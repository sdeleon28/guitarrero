#pragma once

#include "../Controller.h"
#include "Widgets.h"

/// One channel of the mixer: a name plate in the channel's colour, a fader
/// that travels up and down, its reading, and a button under it.
class MixerStrip final : public juce::Component
{
public:
    MixerStrip();

    void setName (const juce::String& newName) override;
    void setTint (juce::Colour newColour);

    /// A dimmed strip still works; it shows that its channel is not being heard.
    void setDimmed (bool shouldDim);

    /// 0..1, with unity in the middle. Does not call onMove.
    void setValue (float newValue);
    bool isBeingDragged() const noexcept { return dragging; }

    /// The button under the fader. A strip without one keeps the space empty.
    void setButton (const juce::String& text, bool on);

    std::function<void (float)> onMove;      // the fader was moved
    std::function<void()> onButton;
    std::function<void()> onPlate;           // the name plate was tapped

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    /// The name plate, for a menu to open beside.
    juce::Rectangle<int> plateArea() const;

private:
    juce::Rectangle<float> travel() const;

    juce::String title;
    juce::Colour colour;
    juce::TextButton button;
    float value = 0.5f, dragStartValue = 0.0f;
    bool dragging = false, dimmed = false;
};

/// The mixer: a click and the backing's stems, and the song's tones, each a group with a
/// fader of its own on top of a fader for each of its channels, and a master
/// on top of everything that goes out.
class MixScreen final : public juce::Component, private juce::ChangeListener, private juce::Timer
{
public:
    explicit MixScreen (Controller& controllerToUse);
    ~MixScreen() override;

    void resized() override;
    void paint (juce::Graphics&) override;
    void visibilityChanged() override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void refresh();

    /// Bounce: offers the full mix or the guitar alone; while one runs, it shows how far
    /// along it is and stops it. The file it wrote, or why it wrote none, takes the note.
    void bounceClicked();
    void showBounce();
    void rebuildStems();

    /// Offers the colours for a fader; apply gets the choice, or guitarrero::noColour for the one it comes with.
    void chooseColour (MixerStrip& strip, std::uint32_t current, std::function<void (std::uint32_t)> apply);

    Controller& controller;

    Caption backingCaption { "Backing" }, guitarsCaption { "Guitars" };
    juce::OwnedArray<MixerStrip> stemStrips;
    std::array<MixerStrip, (size_t) guitarrero::ToneRack::numSlots> toneStrips;
    MixerStrip clickStrip, groupStrip, backingStrip, masterStrip;

    juce::TextButton bounceButton { "Bounce" };
    bool wasBouncing = false;
    juce::String bounceNote;            // where the last bounce went, until something else needs saying

    juce::String note;                  // why there is nothing to mix, or nothing to hear of it
    juce::Rectangle<int> noteArea, groupArea, backingArea, masterArea;
    std::string shownSong;
};
