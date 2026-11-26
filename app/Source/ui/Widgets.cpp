#include "Widgets.h"

#include "guitarrero/TakePeaks.h"

// --- HoldButton ------------------------------------------------------------------

HoldButton::HoldButton()
{
    onClick = [this]
    {
        // The release that ends a hold is not a tap.
        if (std::exchange (held, false))
            return;
        if (onTap)
            onTap();
    };
}

void HoldButton::mouseDown (const juce::MouseEvent& e)
{
    held = false;
    dragging = false;
    holding = canHold != nullptr && canHold();
    progress = 0.0f;
    pressedAt = juce::Time::getMillisecondCounter();
    TextButton::mouseDown (e);
    if (holding)
        startTimerHz (60);
}

void HoldButton::mouseDrag (const juce::MouseEvent& e)
{
    TextButton::mouseDrag (e);
    if (! dragging && onDrag != nullptr && e.getDistanceFromDragStart() > 8)
    {
        // Moving away makes it a drag: no hold, and no tap when it ends.
        dragging = true;
        holding = false;
        progress = 0.0f;
        repaint();
    }
    if (dragging)
        onDrag (e);
}

void HoldButton::mouseUp (const juce::MouseEvent& e)
{
    if (! dragging)
    {
        TextButton::mouseUp (e);
        return;
    }
    dragging = false;
    held = true;            // swallows the click should it be let go over itself
    TextButton::mouseUp (e);
    if (onDrop)
        onDrop (e);
}

void HoldButton::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounter();
    if (holding)
    {
        // Sliding off the button or letting go before the end gives up the hold.
        if (! isDown())
        {
            holding = false;
            progress = 0.0f;
        }
        else
        {
            progress = juce::jmin (1.0f, (float) (now - pressedAt) / (float) holdMs);
            if (progress >= 1.0f)
            {
                holding = false;
                held = true;
                heldAt = now;
                flash = 1.0f;
                if (onHold)
                    onHold();
            }
        }
    }
    else if (flash > 0.0f)
    {
        flash = juce::jmax (0.0f, 1.0f - (float) (now - heldAt) / 350.0f);
    }

    if (! holding && flash <= 0.0f)
        stopTimer();
    repaint();
}

void HoldButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    TextButton::paintButton (g, over, down);
    if (! holding && flash <= 0.0f)
        return;

    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    juce::Path shape;
    shape.addRoundedRectangle (bounds, juce::jmin (theme::corner, bounds.getHeight() * 0.5f));
    juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (shape);

    // Light over a dark button; on the bright fill of a button that is on, dark.
    const auto ink = getToggleState() ? juce::Colours::black : juce::Colours::white;
    if (holding)
    {
        g.setColour (ink.withAlpha (0.3f));
        g.fillRect (bounds.withWidth (bounds.getWidth() * progress));
    }
    else
    {
        g.setColour (ink.withAlpha (0.55f * flash));
        g.fillRect (bounds);
    }
}

// --- ValueBar ------------------------------------------------------------------

ValueBar::ValueBar (const juce::String& nameToShow) : title (nameToShow)
{
    format = [] (float v) { return ui::percent (v); };
}

void ValueBar::setName (const juce::String& newName)
{
    title = newName;
    juce::Component::setName (newName);
    repaint();
}

void ValueBar::setValue (float newValue)
{
    newValue = juce::jlimit (0.0f, 1.0f, newValue);
    if (std::abs (newValue - value) < 1.0e-5f)
        return;
    value = newValue;
    repaint();
}

void ValueBar::setDimmed (bool shouldDim)
{
    if (dimmed != shouldDim)
    {
        dimmed = shouldDim;
        repaint();
    }
}

void ValueBar::setBadge (const juce::String& newBadge)
{
    if (badge != newBadge)
    {
        badge = newBadge;
        repaint();
    }
}

void ValueBar::setMarked (bool shouldMark)
{
    if (marked != shouldMark)
    {
        marked = shouldMark;
        repaint();
    }
}

void ValueBar::setMovedTo (float where)
{
    where = where < 0.0f ? -1.0f : juce::jlimit (0.0f, 1.0f, where);
    if (std::abs (where - movedTo) > 0.002f || (where < 0.0f) != (movedTo < 0.0f))
    {
        movedTo = where;
        repaint();
    }
}

void ValueBar::clearRange()
{
    if (ranged)
    {
        ranged = false;
        repaint();
    }
}

void ValueBar::setRange (Range newRange)
{
    // The end under the finger stays where the finger has it.
    if (draggingRange)
        (draggedEnd == 0 ? newRange.start : newRange.end) = draggedEnd == 0 ? range.start : range.end;
    const bool changed = ! ranged || std::abs (newRange.start - range.start) > 1.0e-5f || std::abs (newRange.end - range.end) > 1.0e-5f;
    ranged = true;
    range = newRange;
    if (changed)
        repaint();
}

juce::Rectangle<float> ValueBar::rangeLane() const
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    return bounds.withTop (bounds.getBottom() - juce::jmax (10.0f, bounds.getHeight() * 0.36f));
}

void ValueBar::setCentred (bool shouldCentre)
{
    if (centred != shouldCentre)
    {
        centred = shouldCentre;
        repaint();
    }
}

void ValueBar::setVertical (bool shouldBeVertical)
{
    if (vertical != shouldBeVertical)
    {
        vertical = shouldBeVertical;
        repaint();
    }
}

void ValueBar::setSteps (int numChoices)
{
    numChoices = numChoices > 1 ? numChoices : 0;
    if (steps != numChoices)
    {
        steps = numChoices;
        repaint();
    }
}

float ValueBar::nameHeight() const
{
    return juce::jlimit (12.0f, 15.0f, (float) getHeight() * 0.36f);
}

juce::Rectangle<float> ValueBar::pickerCells() const
{
    // To the right of the name, and of its tag when it has one.
    float left = 12.0f + (float) juce::GlyphArrangement::getStringWidthInt (theme::font (nameHeight(), true), title) + 12.0f;
    if (badge.isNotEmpty())
        left += (float) juce::GlyphArrangement::getStringWidthInt (theme::font (11.0f, true), badge) + 20.0f;
    auto area = getLocalBounds().toFloat().reduced (3.5f);
    return area.withTrimmedLeft (juce::jmin (left, area.getWidth() * 0.4f));
}

void ValueBar::pick (juce::Point<float> position)
{
    const auto cells = pickerCells();
    const int step = juce::jlimit (0, steps - 1, (int) std::floor ((position.x - cells.getX()) / juce::jmax (1.0f, cells.getWidth()) * (float) steps));
    const float wanted = (float) step / (float) (steps - 1);
    if (std::abs (wanted - value) < 1.0e-5f)
        return;
    value = wanted;
    repaint();
    if (onChange)
        onChange (value);
}

void ValueBar::paintPicker (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    const float radius = juce::jmin (theme::corner, bounds.getHeight() * 0.5f);
    g.setColour (theme::raised);
    g.fillRoundedRectangle (bounds, radius);

    const auto inner = getLocalBounds().reduced (12, 0);
    const float height = nameHeight();
    g.setFont (theme::font (height, true));
    g.setColour (dimmed ? theme::dim : theme::text);
    g.drawText (title, inner, juce::Justification::centredLeft);

    if (badge.isNotEmpty())
    {
        const int nameWidth = juce::GlyphArrangement::getStringWidthInt (theme::font (height, true), title);
        const int tagWidth = juce::GlyphArrangement::getStringWidthInt (theme::font (11.0f, true), badge) + 12;
        const auto tag = inner.withX (inner.getX() + nameWidth + 8).withWidth (tagWidth).withSizeKeepingCentre (tagWidth, juce::jmin (20, getHeight() - 8));
        g.setColour (theme::background.withAlpha (0.55f));
        g.fillRoundedRectangle (tag.toFloat(), 6.0f);
        g.setColour (theme::text.withAlpha (0.9f));
        g.setFont (theme::font (11.0f, true));
        g.drawText (badge, tag, juce::Justification::centred);
    }

    // One cell for each choice, the chosen one lit.
    const auto cells = pickerCells();
    const float each = cells.getWidth() / (float) steps;
    const int chosen = juce::jlimit (0, steps - 1, juce::roundToInt (value * (float) (steps - 1)));
    const float textHeight = juce::jlimit (9.5f, height, each * 0.3f);
    for (int i = 0; i < steps; ++i)
    {
        const auto cell = juce::Rectangle<float> (cells.getX() + each * (float) i, cells.getY(), each, cells.getHeight()).reduced (1.0f, 0.0f);
        if (i == chosen)
        {
            g.setColour (dimmed ? theme::line : (dragging ? theme::faint.brighter (0.25f) : theme::faint));
            g.fillRoundedRectangle (cell, juce::jmin (radius - 2.0f, cell.getHeight() * 0.5f));
        }
        if (movedTo >= 0.0f && i == juce::jlimit (0, steps - 1, juce::roundToInt (movedTo * (float) (steps - 1))))
        {
            // Where an LFO has it now.
            g.setColour (theme::warning.withAlpha (dimmed ? 0.4f : 0.9f));
            g.drawRoundedRectangle (cell.reduced (1.0f, 3.0f), juce::jmin (radius - 2.0f, cell.getHeight() * 0.5f), 1.5f);
        }
        g.setFont (theme::font (textHeight, i == chosen));
        g.setColour (i == chosen ? (dimmed ? theme::dim : theme::text) : (dimmed ? theme::faint : theme::dim));
        g.drawFittedText (format ? format ((float) i / (float) (steps - 1)) : juce::String (i + 1), cell.toNearestInt(), juce::Justification::centred, 1, 0.6f);
    }

    if (marked)
    {
        g.setColour (theme::record);
        g.fillEllipse (bounds.getRight() - 9.0f, bounds.getY() + 5.0f, 4.0f, 4.0f);
    }
}

juce::Rectangle<float> ValueBar::faderTravel() const
{
    // Between the reading at the top and the name at the bottom.
    return getLocalBounds().toFloat().reduced (0.5f).withTrimmedTop (22.0f).withTrimmedBottom (24.0f);
}

void ValueBar::paintFader (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    const float radius = juce::jmin (theme::corner, bounds.getWidth() * 0.5f);
    const auto travel = faderTravel();
    const auto yFor = [&travel] (float v) { return travel.getBottom() - travel.getHeight() * v; };

    g.setColour (theme::raised);
    g.fillRoundedRectangle (bounds, radius);

    // Filled from where the fader rests to where it is, so a flat EQ is an empty row.
    const float rest = yFor (defaultValue), at = yFor (value);
    g.setColour (dimmed ? theme::line : (dragging ? theme::faint.brighter (0.25f) : theme::faint));
    g.fillRect (juce::Rectangle<float> (bounds.getX(), juce::jmin (rest, at), bounds.getWidth(), std::abs (rest - at)));
    g.setColour (theme::line);
    g.fillRect (juce::Rectangle<float> (bounds.getX(), rest - 0.5f, bounds.getWidth(), 1.0f));
    g.setColour (dimmed ? theme::dim : theme::text);
    g.fillRoundedRectangle (juce::Rectangle<float> (bounds.getX() + 3.0f, at - 2.0f, bounds.getWidth() - 6.0f, 4.0f), 2.0f);
    if (movedTo >= 0.0f)
    {
        g.setColour (theme::warning.withAlpha (dimmed ? 0.4f : 0.9f));
        g.fillRect (juce::Rectangle<float> (bounds.getX() + 3.0f, yFor (movedTo) - 1.0f, bounds.getWidth() - 6.0f, 2.0f));
    }

    const auto inner = getLocalBounds().reduced (1, 0);
    g.setFont (theme::font (10.5f));
    g.setColour (dimmed ? theme::faint : theme::text.withAlpha (0.85f));
    g.drawFittedText (format ? format (value) : juce::String(), inner.withHeight (20).withY (2), juce::Justification::centred, 1, 0.6f);

    g.setFont (theme::font (11.5f, true));
    g.setColour (dimmed ? theme::dim : theme::text);
    g.drawFittedText (title, inner.withTop (getHeight() - 22).withHeight (20), juce::Justification::centred, 1, 0.6f);

    if (badge.isNotEmpty())
    {
        g.setFont (theme::font (9.0f, true));
        g.setColour (theme::text.withAlpha (0.7f));
        g.drawFittedText (badge, inner.withTop (getHeight() - 34).withHeight (12), juce::Justification::centred, 1, 0.6f);
    }

    if (marked)
    {
        g.setColour (theme::record);
        g.fillEllipse (bounds.getRight() - 7.0f, bounds.getY() + 3.0f, 4.0f, 4.0f);
    }
}

void ValueBar::paint (juce::Graphics& g)
{
    if (vertical)
    {
        paintFader (g);
        return;
    }
    if (steps > 0)
    {
        paintPicker (g);
        return;
    }

    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    const float radius = juce::jmin (theme::corner, bounds.getHeight() * 0.5f);

    g.setColour (theme::raised);
    g.fillRoundedRectangle (bounds, radius);

    // The fill is clipped to the rounded track so its right edge stays straight.
    {
        juce::Graphics::ScopedSaveState state (g);
        juce::Path track;
        track.addRoundedRectangle (bounds, radius);
        g.reduceClipRegion (track);
        g.setColour (dimmed ? theme::line : (dragging ? theme::faint.brighter (0.25f) : theme::faint));
        if (centred)
        {
            const float middle = bounds.getCentreX(), at = bounds.getX() + bounds.getWidth() * value;
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (juce::jmin (middle, at), bounds.getY(), juce::jmax (middle, at), bounds.getBottom()));
            g.setColour (theme::line);
            g.fillRect (middle - 0.5f, bounds.getY(), 1.0f, bounds.getHeight());
        }
        else
        {
            g.fillRect (bounds.withWidth (bounds.getWidth() * value));
        }

        // The lane for the range it is moved over: the stretch between the ends, each end a tick,
        // the end the brighter, all going with the setting.
        if (hasRange())
        {
            const auto lane = rangeLane();
            g.setColour (theme::background.withAlpha (0.45f));
            g.fillRect (lane);
            const auto xFor = [&bounds] (float v) { return bounds.getX() + bounds.getWidth() * juce::jlimit (0.0f, 1.0f, v); };
            const float from = xFor (value + range.start), to = xFor (value + range.end);
            g.setColour (theme::text.withAlpha (dimmed ? 0.12f : (draggingRange ? 0.42f : 0.3f)));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (juce::jmin (from, to), lane.getY(), juce::jmax (from, to) + 0.01f, lane.getBottom()));
            g.setColour (theme::text.withAlpha (dimmed ? 0.3f : 0.55f));
            g.fillRect (from - 1.0f, lane.getY(), 2.0f, lane.getHeight());
            g.setColour (dimmed ? theme::dim : theme::text);
            g.fillRect (to - 1.5f, lane.getY(), 3.0f, lane.getHeight());
        }

        // Where an LFO has the control now: a line that moves while the setting stays.
        if (movedTo >= 0.0f)
        {
            g.setColour (theme::warning.withAlpha (dimmed ? 0.4f : 0.9f));
            g.fillRect (bounds.getX() + bounds.getWidth() * movedTo - 1.0f, bounds.getY(), 2.0f, bounds.getHeight());
        }
    }

    // With a range lane the words sit above it.
    const auto inner = getLocalBounds().reduced (12, 0).withTrimmedBottom (hasRange() ? juce::roundToInt (rangeLane().getHeight()) : 0);
    const float height = juce::jlimit (12.0f, 15.0f, (float) getHeight() * 0.36f);
    g.setFont (theme::font (height, true));
    g.setColour (dimmed ? theme::dim : theme::text);
    g.drawText (title, inner, juce::Justification::centredLeft);

    g.setFont (theme::font (height));
    g.setColour (dimmed ? theme::faint : theme::text.withAlpha (0.85f));
    const auto reading = draggingRange && rangeFormat ? rangeFormat (value + range.start, value + range.end)
                                                      : (format ? format (value) : juce::String());
    g.drawText (reading, inner, juce::Justification::centredRight);

    if (badge.isNotEmpty())
    {
        const int nameWidth = juce::GlyphArrangement::getStringWidthInt (theme::font (height, true), title);
        const int tagWidth = juce::GlyphArrangement::getStringWidthInt (theme::font (11.0f, true), badge) + 12;
        auto tag = inner.withX (inner.getX() + nameWidth + 8).withWidth (tagWidth).withSizeKeepingCentre (tagWidth, juce::jmin (20, getHeight() - 8));
        g.setColour (theme::background.withAlpha (0.55f));
        g.fillRoundedRectangle (tag.toFloat(), 6.0f);
        g.setColour (theme::text.withAlpha (0.9f));
        g.setFont (theme::font (11.0f, true));
        g.drawText (badge, tag, juce::Justification::centred);
    }

    if (marked)
    {
        g.setColour (theme::record);
        g.fillEllipse (bounds.getRight() - 9.0f, bounds.getY() + 5.0f, 4.0f, 4.0f);
    }
}

void ValueBar::mouseDown (const juce::MouseEvent& e)
{
    moved = false;
    pressedAt = juce::Time::getMillisecondCounter();
    if (e.mods.isPopupMenu() && onMenu)
    {
        onMenu();
        return;
    }
    dragStartValue = value;
    draggingRange = hasRange() && rangeLane().contains (e.position);
    if (draggingRange)
    {
        // The end nearer the finger; the end itself where both are in one place.
        const float at = (float) e.x / (float) juce::jmax (1, getWidth());
        const float from = juce::jlimit (0.0f, 1.0f, value + range.start), to = juce::jlimit (0.0f, 1.0f, value + range.end);
        draggedEnd = std::abs (at - to) <= std::abs (at - from) ? 1 : 0;
        dragStartValue = draggedEnd == 0 ? range.start : range.end;
    }
    dragging = true;
    if (onDragStart)
        onDragStart();
    repaint();
}

void ValueBar::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;
    const int distance = vertical ? -e.getDistanceFromDragStartY() : e.getDistanceFromDragStartX();
    if (std::abs (distance) > 3)
        moved = true;

    // A picker takes the choice under the finger once it has started to move.
    if (steps > 0)
    {
        if (moved)
            pick (e.position);
        return;
    }

    // Relative to where the finger went down, so a touch never makes the value jump.
    const float travel = (float) distance / (vertical ? juce::jmax (60.0f, faderTravel().getHeight()) : (float) juce::jmax (60, getWidth()));
    if (draggingRange)
    {
        // An end goes no further than the ends of the control's scale.
        const float wanted = juce::jlimit (-value, 1.0f - value, dragStartValue + travel);
        auto& end = draggedEnd == 0 ? range.start : range.end;
        if (std::abs (wanted - end) < 1.0e-5f)
            return;
        end = wanted;
        repaint();
        if (onRangeChange)
            onRangeChange (draggedEnd, wanted);
        return;
    }
    const float wanted = juce::jlimit (0.0f, 1.0f, dragStartValue + travel);
    if (std::abs (wanted - value) < 1.0e-5f)
        return;
    value = wanted;
    repaint();
    if (onChange)
        onChange (value);
}

void ValueBar::mouseUp (const juce::MouseEvent& e)
{
    if (! dragging)
        return;

    // A tap on a picker chooses the cell it landed on; a long press is still the menu's.
    const bool longPress = juce::Time::getMillisecondCounter() - pressedAt > 550;
    if (steps > 0 && ! moved && ! (longPress && onMenu))
        pick (e.position);

    dragging = false;
    draggingRange = false;
    if (onDragEnd)
        onDragEnd();
    repaint();

    // A long press that went nowhere asks for the control's menu.
    if (! moved && onMenu && longPress)
        onMenu();
}

void ValueBar::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (steps > 0)
        return;     // on a picker a second tap is a second choice
    if (hasRange() && rangeLane().contains (e.position))
    {
        range.start = 0.0f;
        repaint();
        if (onRangeChange)
            onRangeChange (0, 0.0f);
        return;
    }
    value = defaultValue;
    repaint();
    if (onDragStart) onDragStart();
    if (onChange)    onChange (value);
    if (onDragEnd)   onDragEnd();
}

// --- Segmented ------------------------------------------------------------------

Segmented::Segmented (const juce::StringArray& choices)
{
    for (int i = 0; i < choices.size(); ++i)
    {
        auto* button = buttons.add (new juce::TextButton (choices[i]));
        button->setClickingTogglesState (false);
        button->setConnectedEdges ((i > 0 ? juce::Button::ConnectedOnLeft : 0)
                                   | (i < choices.size() - 1 ? juce::Button::ConnectedOnRight : 0));
        button->onClick = [this, i]
        {
            if (selected != i)
            {
                setSelected (i);
                if (onChange)
                    onChange (i);
            }
        };
        addAndMakeVisible (button);
    }
    setSelected (0);
}

void Segmented::setSelected (int index)
{
    selected = index;
    for (int i = 0; i < buttons.size(); ++i)
        buttons[i]->setToggleState (i == index, juce::dontSendNotification);
}

void Segmented::resized()
{
    if (buttons.isEmpty())
        return;
    auto area = getLocalBounds();
    const int each = area.getWidth() / buttons.size();
    for (int i = 0; i < buttons.size(); ++i)
        buttons[i]->setBounds (i == buttons.size() - 1 ? area : area.removeFromLeft (each).withTrimmedRight (2));
}

// --- LevelMeter -----------------------------------------------------------------

void LevelMeter::setLevel (float linearPeak)
{
    const float db = juce::Decibels::gainToDecibels (linearPeak, -60.0f);
    const float target = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
    const float next = target > display ? target : display + 0.25f * (target - display);
    if (linearPeak >= 0.98f)
        clipHold = 30;
    else if (clipHold > 0)
        --clipHold;

    if (std::abs (next - display) > 0.002f || clipHold > 0 || next < 0.003f)
    {
        display = next;
        repaint();
    }
}

void LevelMeter::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const float radius = bounds.getHeight() * 0.5f;
    g.setColour (theme::raised);
    g.fillRoundedRectangle (bounds, radius);
    if (display > 0.004f)
    {
        g.setColour (clipHold > 0 ? theme::record : theme::dim);
        g.fillRoundedRectangle (bounds.withWidth (juce::jmax (bounds.getHeight(), bounds.getWidth() * display)), radius);
    }
}

// --- Caption --------------------------------------------------------------------

void Caption::paint (juce::Graphics& g)
{
    g.setFont (theme::font (12.0f, true));
    g.setColour (theme::dim);
    g.drawText (text.toUpperCase(), getLocalBounds(), juce::Justification::centredLeft);
}

// --- RowList --------------------------------------------------------------------

RowList::RowList()
{
    list.setModel (this);
    list.setRowHeight (theme::rowHeight + 6);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list.setOutlineThickness (0);
    addAndMakeVisible (list);
}

void RowList::setRows (std::vector<Row> newRows)
{
    const int selected = list.getSelectedRow();
    rows = std::move (newRows);
    list.updateContent();
    if (selected >= 0 && selected < (int) rows.size())
        list.selectRow (selected, true, true);
    else
        list.deselectAllRows();
    list.repaint();
}

void RowList::setSelected (int index)
{
    if (index >= 0 && index < (int) rows.size())
        list.selectRow (index, false, true);
    else
        list.deselectAllRows();
}

void RowList::resized()
{
    list.setBounds (getLocalBounds());
}

void RowList::paintListBoxItem (int index, juce::Graphics& g, int width, int height, bool selected)
{
    if (index < 0 || index >= (int) rows.size())
        return;
    const Row& row = rows[(size_t) index];

    auto bounds = juce::Rectangle<int> (0, 0, width, height).reduced (0, 3);
    g.setColour (selected ? theme::active : theme::surface);
    g.fillRoundedRectangle (bounds.toFloat(), theme::corner);

    const auto ink = selected ? theme::textOn (theme::active) : (row.dimmed ? theme::dim : theme::text);
    const auto secondary = selected ? theme::textOn (theme::active).withAlpha (0.65f) : theme::dim;

    auto content = bounds.reduced (12, 0);
    if (! row.swatch.isTransparent())
    {
        g.setColour (row.swatch);
        g.fillRoundedRectangle (content.removeFromLeft (6).withSizeKeepingCentre (6, height - 22).toFloat(), 3.0f);
        content.removeFromLeft (10);
    }

    if (row.badge.isNotEmpty())
    {
        g.setFont (theme::font (13.0f, true));
        const int badgeWidth = juce::jmax (30, juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), row.badge) + 14);
        auto badge = content.removeFromRight (badgeWidth).withSizeKeepingCentre (badgeWidth, 24);
        g.setColour (selected ? theme::textOn (theme::active).withAlpha (0.12f) : theme::raised);
        g.fillRoundedRectangle (badge.toFloat(), 12.0f);
        g.setColour (secondary);
        g.drawText (row.badge, badge, juce::Justification::centred);
        content.removeFromRight (8);
    }

    g.setColour (ink);
    g.setFont (theme::font (16.0f, true));
    if (row.detail.isEmpty())
    {
        g.drawText (row.title, content, juce::Justification::centredLeft);
    }
    else
    {
        g.drawText (row.title, content.withTrimmedBottom (height / 2 - 4).withTrimmedTop (7), juce::Justification::centredLeft);
        g.setColour (secondary);
        g.setFont (theme::font (12.5f));
        g.drawText (row.detail, content.withTrimmedTop (height / 2 - 1).withTrimmedBottom (7), juce::Justification::centredLeft);
    }
}

void RowList::listBoxItemClicked (int row, const juce::MouseEvent&)
{
    if (onSelect)
        onSelect (row);
}

void RowList::listBoxItemDoubleClicked (int row, const juce::MouseEvent&)
{
    if (onDoubleTap)
        onDoubleTap (row);
}

// --- helpers --------------------------------------------------------------------

void ui::askForText (const juce::String& title, const juce::String& initial, std::function<void (juce::String)> done)
{
    auto* window = new juce::AlertWindow (title, {}, juce::MessageBoxIconType::NoIcon);
    window->addTextEditor ("text", initial);
    window->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    window->enterModalState (true, juce::ModalCallbackFunction::create ([window, done = std::move (done)] (int result)
    {
        const auto text = window->getTextEditorContents ("text").trim();
        if (result == 1 && text.isNotEmpty() && done)
            done (text);
    }), true);
}

void ui::confirm (const juce::String& title, const juce::String& message, const juce::String& actionName, std::function<void()> action)
{
    const auto options = juce::MessageBoxOptions()
                             .withIconType (juce::MessageBoxIconType::NoIcon)
                             .withTitle (title)
                             .withMessage (message)
                             .withButton (actionName, 1)
                             .withButton ("Cancel", 0);

    juce::AlertWindow::showAsync (options, [action = std::move (action)] (int result)
    {
        if (result == 1 && action)
            action();
    });
}

juce::Rectangle<int> ui::safeArea (const juce::Component& component)
{
    auto bounds = component.getLocalBounds();
    if (auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect (component.getScreenBounds()))
        bounds = display->safeAreaInsets.subtractedFrom (bounds);
    return bounds;
}

juce::String ui::percent (float value)
{
    return juce::String (juce::roundToInt (value * 100.0f));
}

void ui::drawTakeWave (juce::Graphics& g, const guitarrero::TakePeaks& wave, double originBeat, double bpm,
                       juce::Rectangle<float> area, double startBeat, double endBeat, juce::Colour colour)
{
    if (bpm <= 0.0 || endBeat <= startBeat || area.getWidth() < 2.0f)
        return;

    const double framesPerBeat = wave.sampleRate() * 60.0 / bpm;
    const int columns = (int) area.getWidth();
    const double beatsPerColumn = (endBeat - startBeat) / columns;
    const float middle = area.getCentreY(), half = area.getHeight() * 0.5f;
    g.setColour (colour);
    for (int x = 0; x < columns; ++x)
    {
        const double from = startBeat + x * beatsPerColumn - originBeat;
        const float peak = wave.peakBetween ((std::int64_t) (from * framesPerBeat), (std::int64_t) ((from + beatsPerColumn) * framesPerBeat));
        if (peak <= 1.0e-4f)
            continue;
        const float height = juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (peak) + 54.0f) / 54.0f) * half;
        if (height >= 0.5f)
            g.fillRect (area.getX() + (float) x, middle - height, 1.0f, height * 2.0f);
    }
}
