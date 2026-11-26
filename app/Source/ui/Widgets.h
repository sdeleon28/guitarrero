#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include "Theme.h"

namespace guitarrero { class TakePeaks; }

/// A horizontal value control: the whole bar is the handle, the fill shows the
/// value, the name sits inside on the left and the reading on the right. Used
/// for every continuous setting in the app, from amp gain to stem levels.
class ValueBar final : public juce::Component
{
public:
    explicit ValueBar (const juce::String& nameToShow = {});

    void setName (const juce::String& newName) override;

    /// 0..1. Does not call onChange.
    void setValue (float newValue);
    float getValue() const noexcept { return value; }

    /// Where a double tap returns the control to.
    void setDefaultValue (float v) noexcept { defaultValue = v; }

    /// Turns the value into the text shown on the right.
    std::function<juce::String (float)> format;

    std::function<void (float)> onChange;
    std::function<void()> onDragStart, onDragEnd;

    /// Called on a right click or a long press without moving, for a menu about the control.
    std::function<void()> onMenu;

    /// A short tag drawn beside the reading, such as the macro knob the control is assigned to.
    void setBadge (const juce::String& newBadge);

    /// A dimmed bar still works; it shows that what it controls is switched off.
    void setDimmed (bool shouldDim);

    /// Draws a small marker, for a control that is being automated.
    void setMarked (bool shouldMark);

    /// Marks where something moving the control (an LFO) has it right now; negative for nothing.
    void setMovedTo (float where);

    /// Fills the bar from its middle, for a control that goes either way from nothing.
    void setCentred (bool shouldCentre);

    /// The range something (an LFO) moves the control over: its two ends, each an offset of
    /// -1..1 from where the control is set, so that the range goes with the setting.
    struct Range { float start = 0.0f, end = 0.0f; };

    /// Gives the bar a lane along its foot for the range it is moved over, its own to set: a
    /// drag in the lane moves the nearer end, a double tap there puts the start back on the
    /// setting, and onRangeChange hears which end (0 the start, 1 the end) and its new offset.
    /// While an end is dragged the reading is rangeFormat's. The rest of the bar sets the
    /// control as ever. Only a bar lying down, not a fader or a picker, has the lane.
    void setRange (Range newRange);
    void clearRange();
    bool hasRange() const noexcept { return ranged && ! vertical && steps == 0; }
    std::function<void (int end, float offset)> onRangeChange;
    std::function<juce::String (float from, float to)> rangeFormat;

    /// Stands the bar up as a fader: dragged up and down, filled from where it
    /// rests (its default value), with its name below and its reading above.
    void setVertical (bool shouldBeVertical);

    /// Makes the bar a picker: one cell for each of a few choices, evenly spaced over
    /// 0..1 and named by format, of which the one tapped or dragged onto is chosen.
    void setSteps (int numChoices);

    bool isBeingDragged() const noexcept { return dragging; }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    void paintFader (juce::Graphics&);
    void paintPicker (juce::Graphics&);
    juce::Rectangle<float> faderTravel() const;
    juce::Rectangle<float> pickerCells() const;
    float nameHeight() const;
    void pick (juce::Point<float> position);

    juce::String title, badge;
    float value = 0.0f, defaultValue = 0.5f, dragStartValue = 0.0f, movedTo = -1.0f;
    bool centred = false, ranged = false, draggingRange = false;
    Range range;
    int draggedEnd = 1;
    juce::Rectangle<float> rangeLane() const;
    bool dragging = false, dimmed = false, marked = false, moved = false, vertical = false;
    int steps = 0;
    juce::uint32 pressedAt = 0;
};

/// A row of mutually exclusive choices drawn as one control.
class Segmented final : public juce::Component
{
public:
    explicit Segmented (const juce::StringArray& choices);

    void setSelected (int index);
    int getSelected() const noexcept { return selected; }
    std::function<void (int)> onChange;

    void resized() override;

private:
    juce::OwnedArray<juce::TextButton> buttons;
    int selected = 0;
};

/// A button that does one thing when tapped and another when held. While it is
/// held a light fill sweeps across it from the left; when the fill reaches the
/// right edge onHold is called, the button flashes, and letting go is not a tap.
/// Given onDrag, it can also be dragged: a press that moves away is a drag
/// rather than a tap or a hold, and onDrop hears where it was let go.
class HoldButton final : public juce::TextButton, private juce::Timer
{
public:
    HoldButton();

    /// Asked on each press: whether holding does anything right now. Without
    /// it, or while it says no, the button is a plain one.
    std::function<bool()> canHold;
    std::function<void()> onTap, onHold;
    std::function<void (const juce::MouseEvent&)> onDrag, onDrop;

    static constexpr int holdMs = 300;

    void paintButton (juce::Graphics&, bool over, bool down) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    void timerCallback() override;

    bool holding = false, held = false, dragging = false;
    juce::uint32 pressedAt = 0, heldAt = 0;
    float progress = 0.0f, flash = 0.0f;
};

/// A thin level meter with a clip light.
class LevelMeter final : public juce::Component
{
public:
    void setLevel (float linearPeak);
    void paint (juce::Graphics&) override;

private:
    float display = 0.0f;
    int clipHold = 0;
};

/// A small caption above a group of controls.
class Caption final : public juce::Component
{
public:
    explicit Caption (const juce::String& textToShow = {}) : text (textToShow) { setInterceptsMouseClicks (false, false); }
    void setText (const juce::String& newText) { text = newText; repaint(); }
    void paint (juce::Graphics&) override;

private:
    juce::String text;
};

/// A list of rows with a title, a detail and an optional badge, drawn in the
/// app's style. The owner supplies the rows and hears about taps.
class RowList final : public juce::Component, private juce::ListBoxModel
{
public:
    struct Row
    {
        juce::String title, detail, badge;
        juce::Colour swatch;            // transparent for none
        bool dimmed = false;
    };

    RowList();

    void setRows (std::vector<Row> newRows);
    void setSelected (int index);
    int getSelected() const noexcept { return list.getSelectedRow(); }

    std::function<void (int)> onSelect;        // a row was tapped
    std::function<void (int)> onDoubleTap;

    void resized() override;

private:
    int getNumRows() override { return (int) rows.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;

    juce::ListBox list;
    std::vector<Row> rows;
};

namespace ui
{
    /// The top right corner of every screen belongs to the save and mute buttons,
    /// which sit above the screens. Screens keep this much of their first row clear.
    constexpr int muteWidth = 88, muteHeight = 34, saveWidth = 64;
    constexpr int cornerWidth = 100 + saveWidth + 6, cornerHeight = 40;

    /// Asks for a line of text. The callback gets the trimmed text when the user confirms something non-empty.
    void askForText (const juce::String& title, const juce::String& initial, std::function<void (juce::String)> done);

    /// Asks before doing something that cannot be undone.
    void confirm (const juce::String& title, const juce::String& message, const juce::String& actionName, std::function<void()> action);

    /// The area of a component that is clear of the notch and home indicator.
    juce::Rectangle<int> safeArea (const juce::Component& component);

    juce::String percent (float value);

    /// Draws a stretch of a take's waveform whose frame 0 is at originBeat: one column per
    /// pixel, as tall as the loudest sample in it, on a dB scale. A dry guitar is quiet, and
    /// its dynamics read better that way than in plain amplitude.
    void drawTakeWave (juce::Graphics&, const guitarrero::TakePeaks& wave, double originBeat, double bpm,
                       juce::Rectangle<float> area, double startBeat, double endBeat, juce::Colour colour);
}
