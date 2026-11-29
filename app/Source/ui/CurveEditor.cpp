#include "CurveEditor.h"

#include "guitarrero/TakePeaks.h"

namespace
{
    const char* const letters[] = { "A", "B", "C", "D" };

    constexpr int toolbarHeight = 34;
    constexpr float smallestCell = 18.0f;       // the narrowest grid cell a finger can be put in on purpose
    constexpr float handleReach = 16.0f;        // how near a point or a segment a press must be to take it
    constexpr int maxMiniLanes = 4;
    const juce::String gridSetting ("curveGrid");

    float near01 (float value) noexcept { return juce::jlimit (0.0f, 1.0f, value); }
}

const std::vector<CurveEditor::GridChoice>& CurveEditor::gridChoices()
{
    // A bar is however many beats the song's bars have; 0 is no grid at all.
    static const std::vector<GridChoice> choices { { "Bar", -1.0 }, { "1/2", 2.0 }, { "1/4", 1.0 },
                                                   { "1/8", 0.5 }, { "1/16", 0.25 }, { "Off", 0.0 } };
    return choices;
}

CurveEditor::CurveEditor (Controller& controllerToUse) : controller (controllerToUse)
{
    chipView.setViewedComponent (&chipHolder, false);
    chipView.setScrollBarsShown (false, false, false, true);
    addAndMakeVisible (chipView);

    for (auto* button : { &addButton, &gridButton, &shapeButton, &doneButton })
        addAndMakeVisible (button);
    addAndMakeVisible (tools);
    addButton.getProperties().set (buttonStyle::quiet, true);

    addButton.onClick = [this] { chooseLaneToAdd(); };
    gridButton.onClick = [this] { chooseGrid(); };
    shapeButton.onClick = [this] { chooseShape(); };
    doneButton.onClick = [this] { if (onDone) onDone(); };
    tools.onChange = [this] (int index)
    {
        tool = (Tool) index;
        repaint();
    };
}

// --- what is shown ------------------------------------------------------------------------

void CurveEditor::refresh()
{
    range = controller.playhead().range();

    // A lane that went (its tone taken out, its block removed) gives way to another.
    if (! controller.arranger().laneExists (lane))
    {
        lane = {};
        const auto moving = controller.arranger().lanesIn (range);
        if (! moving.empty())
            lane = moving.front();
        else
        {
            // The control the live tone puts on the mod strip: the one it is meant to be played with.
            const auto& switches = controller.songData().switches;
            const int slot = switches.empty() ? controller.tones().liveSlot() : guitarrero::slotAt (switches, range.start);
            if (const auto* tone = controller.tones().slotTone (slot); tone != nullptr && tone->mod.isSet()
                                                               && controller.arranger().laneExists ({ slot, tone->mod.control }))
                lane = { slot, tone->mod.control };
        }
    }

    rebuildChips();
    resized();
    repaint();
}

void CurveEditor::focus (const Arranger::Lane& laneToShow)
{
    if (! controller.arranger().laneExists (laneToShow))
        return;
    lane = laneToShow;
    refresh();
}

void CurveEditor::rebuildChips()
{
    // The lanes that move in the range, the one in focus, and the volume, always there to be drawn.
    shownLanes.clear();
    for (const auto& moving : controller.arranger().lanesIn (range))
        if (! moving.isVolume())
            shownLanes.push_back (moving);
    if (! lane.isVolume() && std::find (shownLanes.begin(), shownLanes.end(), lane) == shownLanes.end())
    {
        const auto at = std::find_if (shownLanes.begin(), shownLanes.end(),
                                      [this] (const Arranger::Lane& l) { return l.slot > lane.slot; });
        shownLanes.insert (at, lane);
    }
    shownLanes.push_back ({});

    // The same lanes keep their chips; only which one is on changes.
    bool same = (int) shownLanes.size() == chips.size();
    for (size_t i = 0; same && i < shownLanes.size(); ++i)
        same = chips[(int) i]->getButtonText() == chipName (shownLanes[i]);
    if (! same)
    {
        chips.clear();
        for (size_t i = 0; i < shownLanes.size(); ++i)
        {
            auto* chip = chips.add (new juce::TextButton (chipName (shownLanes[i])));
            juce::Component::SafePointer<CurveEditor> safe (this);

            // Focusing may take this very chip away, so it is done once the click is over.
            chip->onClick = [safe, shown = shownLanes[i]]
            {
                juce::MessageManager::callAsync ([safe, shown] { if (safe != nullptr) safe->focus (shown); });
            };
            chipHolder.addAndMakeVisible (chip);
        }
    }
    for (size_t i = 0; i < shownLanes.size(); ++i)
        chips[(int) i]->setToggleState (shownLanes[i] == lane, juce::dontSendNotification);
}

juce::String CurveEditor::chipName (const Arranger::Lane& shown) const
{
    if (shown.isVolume())
        return "Volume";
    return juce::String (letters[juce::jlimit (0, 3, shown.slot)]) + " " + juce::String (juce::CharPointer_UTF8 ("\xc2\xb7")) + " "
         + controller.arranger().laneName (shown);
}

juce::Colour CurveEditor::laneColour (const Arranger::Lane& shown) const
{
    const auto& slots = controller.songData().slots;
    if (! shown.isVolume() && shown.slot < (int) slots.size() && slots[(size_t) shown.slot].colour != guitarrero::noColour)
        return theme::sectionColour (slots[(size_t) shown.slot].colour);
    return theme::active;
}

double CurveEditor::grid() const
{
    const auto& choices = gridChoices();
    const double bar = controller.song().beatsPerBar();
    const auto beatsOf = [bar] (const GridChoice& choice) { return choice.beats < 0.0 ? bar : choice.beats; };

    if (auto* settings = controller.settings())
    {
        const int chosen = settings->getIntValue (gridSetting, -1);
        if (chosen >= 0 && chosen < (int) choices.size())
            return beatsOf (choices[(size_t) chosen]);
    }

    // The finest grid whose cells a finger can still tell apart.
    const double length = viewEnd() - range.start;
    const double pixelsPerBeat = length > 0.0 ? laneArea.getWidth() / length : 0.0;
    for (const double beats : { 0.25, 0.5, 1.0, 2.0 })
        if (beats * pixelsPerBeat >= smallestCell)
            return beats;
    return bar;
}

juce::String CurveEditor::gridName() const
{
    const double current = grid();
    const double bar = controller.song().beatsPerBar();
    for (const auto& choice : gridChoices())
        if (std::abs ((choice.beats < 0.0 ? bar : choice.beats) - current) < 1.0e-9)
            return choice.name;
    return "Grid";
}

// --- geometry ---------------------------------------------------------------------------------

double CurveEditor::viewEnd() const noexcept
{
    // A beat past the range, dimmed, to see how the lane carries on after it.
    const double length = range.end - range.start;
    return std::max (range.end, std::min (controller.song().lengthBeats, range.end + std::min (1.0, length / 8.0)));
}

float CurveEditor::xOf (double beat) const noexcept
{
    const double length = viewEnd() - range.start;
    if (length <= 0.0)
        return laneArea.getX();
    return laneArea.getX() + (float) ((beat - range.start) / length) * laneArea.getWidth();
}

double CurveEditor::beatAt (float x) const noexcept
{
    if (laneArea.getWidth() <= 0.0f)
        return range.start;
    return range.start + (double) ((x - laneArea.getX()) / laneArea.getWidth()) * (viewEnd() - range.start);
}

float CurveEditor::yOf (float value, juce::Rectangle<float> area) const noexcept
{
    const auto inner = area.reduced (0.0f, juce::jmin (8.0f, area.getHeight() * 0.15f));
    return inner.getBottom() - near01 (value) * inner.getHeight();
}

float CurveEditor::valueAt (float y) const noexcept
{
    const auto inner = laneArea.reduced (0.0f, juce::jmin (8.0f, laneArea.getHeight() * 0.15f));
    if (inner.getHeight() <= 0.0f)
        return 0.0f;
    return near01 ((inner.getBottom() - y) / inner.getHeight());
}

double CurveEditor::snapped (double beat) const noexcept
{
    const double g = grid();
    const double at = g > 0.0 ? range.start + guitarrero::quantizeBeat (beat - range.start, g) : beat;
    return juce::jlimit (range.start, range.end, at);
}

float CurveEditor::shaped (float value) const noexcept
{
    const int steps = controller.arranger().laneSteps (lane);
    return steps >= 2 ? guitarrero::stepValue (guitarrero::stepOf (value, steps), steps) : near01 (value);
}

// --- layout -----------------------------------------------------------------------------------

void CurveEditor::resized()
{
    auto area = getLocalBounds();
    const bool narrow = getWidth() < 760;

    auto bar = area.removeFromTop (toolbarHeight);
    doneButton.setBounds (bar.removeFromRight (narrow ? 56 : 64));
    bar.removeFromRight (6);
    tools.setBounds (bar.removeFromRight (narrow ? 168 : 204));
    bar.removeFromRight (6);
    gridButton.setBounds (bar.removeFromRight (narrow ? 50 : 58));
    bar.removeFromRight (6);
    shapeButton.setBounds (bar.removeFromRight (narrow ? 60 : 68));
    bar.removeFromRight (10);
    addButton.setBounds (bar.removeFromRight (34));
    bar.removeFromRight (4);
    chipView.setBounds (bar);

    // The chips sit in a row that slides sideways when there are more than fit.
    int x = 0;
    const auto font = theme::font (14.0f, true);
    for (auto* chip : chips)
    {
        const int width = juce::roundToInt (juce::GlyphArrangement::getStringWidth (font, chip->getButtonText())) + 26;
        chip->setBounds (x, 0, width, toolbarHeight);
        x += width + 4;
    }
    chipHolder.setSize (juce::jmax (bar.getWidth(), x), toolbarHeight);

    area.removeFromTop (6);
    auto canvas = area.toFloat();
    stripArea = canvas.removeFromTop (20.0f);
    bandArea = canvas.removeFromBottom (14.0f);
    canvas.removeFromBottom (4.0f);

    // With room to spare, the other lanes moving in the range show as thin strips under the one in focus.
    miniLanes.clear();
    if (canvas.getHeight() > 260.0f)
    {
        for (const auto& other : shownLanes)
        {
            if (other == lane || (int) miniLanes.size() >= maxMiniLanes
                || (! other.isVolume() && controller.arranger().lanePoints (other).empty())
                || (other.isVolume() && controller.songData().volume.empty()))
                continue;
            miniLanes.push_back ({ other, {} });
        }
        for (auto it = miniLanes.rbegin(); it != miniLanes.rend(); ++it)
        {
            it->second = canvas.removeFromBottom (22.0f);
            canvas.removeFromBottom (4.0f);
        }
    }
    laneArea = canvas;
    gridButton.setButtonText (gridName());     // an automatic grid follows the width
}

// --- painting ---------------------------------------------------------------------------------

juce::Path CurveEditor::curvePath (const std::vector<guitarrero::AutomationPoint>& points, float base, bool stepped,
                                   juce::Rectangle<float> area) const
{
    const double from = range.start, to = viewEnd();
    const auto corner = [&] (double beat, float value) { return juce::Point<float> (xOf (beat), yOf (value, area)); };

    juce::Path path;
    float last = guitarrero::valueAt (points, from, base, stepped);
    path.startNewSubPath (corner (from, last));
    bool beforeFirst = points.empty() || points.front().beat > from;
    for (const auto& p : points)
    {
        if (p.beat <= from || p.beat >= to)
        {
            if (p.beat <= from)
                beforeFirst = false;
            continue;
        }
        // A lane holds base up to its first point and jumps there; a stepped one holds every value.
        if (beforeFirst || stepped)
            path.lineTo (corner (p.beat, last));
        beforeFirst = false;
        path.lineTo (corner (p.beat, p.value));
        last = p.value;
    }
    path.lineTo (corner (to, guitarrero::valueAt (points, to, base, stepped)));
    return path;
}

void CurveEditor::paintStrip (juce::Graphics& g, juce::Rectangle<float> area) const
{
    const auto& song = controller.song();
    if (song.sections.empty())
        return;
    const double to = viewEnd();

    // The sections the range runs through, as coloured bars like the pads'.
    for (int i = juce::jmax (0, song.sectionAt (range.start)); i < (int) song.sections.size() && song.sections[(size_t) i].beat < to; ++i)
    {
        const double from = juce::jmax (range.start, song.sections[(size_t) i].beat);
        const double end = juce::jmin (to, song.sectionEnd (i));
        if (end <= from)
            continue;
        const float x0 = xOf (from), x1 = xOf (end);
        g.setColour (theme::sectionColour (song.sections[(size_t) i].colour));
        g.fillRect (juce::Rectangle<float> (x0, area.getBottom() - 4.0f, juce::jmax (1.0f, x1 - x0 - 1.0f), 4.0f));
    }

    // Bar numbers, with a section's name where it starts.
    const double bar = song.beatsPerBar();
    g.setFont (theme::font (12.0f, true));
    int lastSection = -1;
    for (double b = std::ceil (range.start / bar - 1.0e-9) * bar; b < to - 1.0e-9; b += bar)
    {
        const int number = (int) std::floor (b / bar + 1.0e-9) + 1;
        const int section = song.sectionAt (b);
        juce::String label (number);
        if (section >= 0 && section != lastSection)
        {
            const auto& name = song.sections[(size_t) section].name;
            if (! name.empty() && (song.sections[(size_t) section].beat >= b - 1.0e-9 || lastSection < 0))
                label << "  " << juce::String::fromUTF8 (name.c_str());
            lastSection = section;
        }
        g.setColour (b >= range.end - 1.0e-9 ? theme::faint : theme::dim);
        g.drawText (label, juce::Rectangle<float> (xOf (b) + 3.0f, area.getY(), 200.0f, area.getHeight() - 5.0f),
                    juce::Justification::centredLeft, false);
    }
}

void CurveEditor::paintToneBand (juce::Graphics& g, juce::Rectangle<float> area) const
{
    const auto& data = controller.songData();
    if (data.switches.empty())
        return;

    // Which tone plays where: the bands of the lane's own slot are the ones it is heard in.
    const double to = viewEnd();
    g.setFont (theme::font (11.0f, true));
    for (double b = range.start; b < to - 1.0e-9;)
    {
        const int slot = guitarrero::slotAt (data.switches, b);
        const double next = guitarrero::nextSwitchAfter (data.switches, b);
        const double end = next < 0.0 ? to : juce::jmin (next, to);
        const auto band = juce::Rectangle<float> (xOf (b), area.getY(), juce::jmax (1.0f, xOf (end) - xOf (b) - 1.0f), area.getHeight());

        const bool silent = slot == guitarrero::silentSlot;
        const Arranger::Lane ofSlot { slot, {} };
        auto fill = silent ? theme::background : laneColour (ofSlot) == theme::active ? theme::raised : laneColour (ofSlot).withAlpha (0.55f);
        if (! lane.isVolume() && slot == lane.slot)
            fill = fill.brighter (0.25f);
        g.setColour (fill);
        g.fillRoundedRectangle (band, 3.0f);
        if (band.getWidth() > 14.0f)
        {
            g.setColour (silent ? theme::faint : theme::text);
            g.drawText (silent ? juce::String ("Mute") : juce::String (letters[juce::jlimit (0, 3, slot)]),
                        band.reduced (4.0f, 0.0f), juce::Justification::centredLeft, false);
        }
        b = end;
    }
}

void CurveEditor::paintLane (juce::Graphics& g) const
{
    const auto& song = controller.song();
    const auto& data = controller.songData();
    const double to = viewEnd();
    const int steps = controller.arranger().laneSteps (lane);
    const bool stepped = steps > 0;
    const float base = controller.arranger().laneBase (lane);
    const auto colour = laneColour (lane);

    g.setColour (theme::surface);
    g.fillRoundedRectangle (laneArea, 6.0f);

    juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (laneArea.toNearestInt());

    // The guitar as recorded, faintly, to put the lane against what is played.
    if (const auto peaks = controller.session().takePeaks())
        ui::drawTakeWave (g, *peaks, 0.0, song.bpm, laneArea.reduced (0.0f, laneArea.getHeight() * 0.2f), range.start, to,
                          theme::faint.withAlpha (0.28f));

    // The grid, beats and bars, finer to coarser.
    const double cell = grid();
    const double bar = song.beatsPerBar();
    const auto lines = [&] (double step, juce::Colour lineColour, float thickness)
    {
        if (step <= 0.0 || (to - range.start) / step > 512.0)
            return;
        g.setColour (lineColour);
        for (double b = range.start + step; b < to - 1.0e-9; b += step)
            g.fillRect (juce::Rectangle<float> (xOf (b) - thickness * 0.5f, laneArea.getY(), thickness, laneArea.getHeight()));
    };
    if (cell > 0.0 && cell < 1.0)
        lines (cell, theme::line.withAlpha (0.45f), 1.0f);
    lines (1.0, theme::line, 1.0f);
    {
        g.setColour (theme::faint);
        for (double b = std::ceil (range.start / bar - 1.0e-9) * bar; b < to - 1.0e-9; b += bar)
            if (b > range.start + 1.0e-9)
                g.fillRect (juce::Rectangle<float> (xOf (b) - 1.0f, laneArea.getY(), 2.0f, laneArea.getHeight()));
    }

    // Where the lane's tone is not the one playing, it is dimmed: still moved, and its tails still heard.
    if (! lane.isVolume() && ! data.switches.empty())
        for (double b = range.start; b < to - 1.0e-9;)
        {
            const double next = guitarrero::nextSwitchAfter (data.switches, b);
            const double end = next < 0.0 ? to : juce::jmin (next, to);
            if (guitarrero::slotAt (data.switches, b) != lane.slot)
            {
                g.setColour (theme::background.withAlpha (0.4f));
                g.fillRect (juce::Rectangle<float> (xOf (b), laneArea.getY(), xOf (end) - xOf (b), laneArea.getHeight()));
            }
            b = end;
        }

    // The tone's own setting, which the lane holds before its first point.
    if (! lane.isVolume())
    {
        const float y = yOf (base, laneArea);
        const float dashes[] = { 5.0f, 5.0f };
        g.setColour (theme::dim.withAlpha (0.6f));
        g.drawDashedLine ({ laneArea.getX(), y, laneArea.getRight(), y }, dashes, 2, 1.0f);
    }

    // The lane itself, or what the finger is making of it.
    const auto points = previewing ? preview : controller.arranger().lanePoints (lane);
    const auto path = curvePath (points, base, stepped, laneArea);
    auto fill = path;
    fill.lineTo (laneArea.getRight(), laneArea.getBottom());
    fill.lineTo (laneArea.getX(), laneArea.getBottom());
    fill.closeSubPath();
    g.setColour (colour.withAlpha (0.13f));
    g.fillPath (fill);
    g.setColour (colour);
    g.strokePath (path, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // The points themselves, to take hold of.
    if (tool == Tool::points)
        for (size_t i = 0; i < points.size(); ++i)
        {
            const auto& p = points[i];
            if (p.beat < range.start - 1.0e-9 || p.beat > to)
                continue;
            const auto at = juce::Point<float> (xOf (p.beat), yOf (p.value, laneArea));
            const bool held = gesture == Gesture::point && (int) i == heldPoint;
            const float r = held ? 7.0f : 5.0f;
            g.setColour (theme::background);
            g.fillEllipse (juce::Rectangle<float> (r * 2.0f + 3.0f, r * 2.0f + 3.0f).withCentre (at));
            g.setColour (colour);
            g.fillEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (at));
        }

    // After the range the lane is only shown, not drawn on.
    if (to > range.end)
    {
        g.setColour (theme::background.withAlpha (0.55f));
        g.fillRect (juce::Rectangle<float> (xOf (range.end), laneArea.getY(), laneArea.getRight() - xOf (range.end), laneArea.getHeight()));
    }

    // The playhead.
    const double now = controller.playhead().position();
    if (now >= range.start && now <= to)
    {
        g.setColour (theme::text.withAlpha (0.85f));
        g.fillRect (juce::Rectangle<float> (xOf (now) - 1.0f, laneArea.getY(), 2.0f, laneArea.getHeight()));
    }

    // The lane's name and where it stands: at the playhead while it is in view, else at the range's start.
    {
        const double at = now >= range.start && now <= range.end ? now : range.start;
        const auto label = chipName (lane) + "   " + controller.arranger().laneReading (lane, guitarrero::valueAt (points, at, base, stepped));
        const auto font = theme::font (13.0f, true);
        const auto tag = juce::Rectangle<float> (juce::GlyphArrangement::getStringWidth (font, label) + 14.0f, 20.0f)
                             .withPosition (laneArea.getX() + 6.0f, laneArea.getY() + 6.0f);
        g.setColour (theme::background.withAlpha (0.75f));
        g.fillRoundedRectangle (tag, 5.0f);
        g.setFont (font);
        g.setColour (theme::dim);
        g.drawText (label, tag, juce::Justification::centred, false);
    }

    // What the finger has, read in the control's own units, above it.
    if (gesture != Gesture::none)
    {
        const auto reading = controller.arranger().laneReading (lane, fingerValue);
        const auto font = theme::font (13.0f, true);
        const float width = juce::GlyphArrangement::getStringWidth (font, reading) + 16.0f;
        auto bubble = juce::Rectangle<float> (width, 22.0f).withCentre ({ finger.x, finger.y - 34.0f });
        bubble = bubble.constrainedWithin (laneArea.reduced (2.0f));
        g.setColour (theme::raised.withAlpha (0.95f));
        g.fillRoundedRectangle (bubble, 6.0f);
        g.setColour (theme::text);
        g.setFont (font);
        g.drawText (reading, bubble, juce::Justification::centred, false);
    }
}

void CurveEditor::paintMiniLanes (juce::Graphics& g) const
{
    for (const auto& [other, area] : miniLanes)
    {
        g.setColour (theme::surface);
        g.fillRoundedRectangle (area, 4.0f);
        const auto colour = laneColour (other);
        const auto path = curvePath (controller.arranger().lanePoints (other), controller.arranger().laneBase (other), controller.arranger().laneSteps (other) > 0,
                                     area.reduced (0.0f, 1.0f));
        g.setColour (colour.withAlpha (0.8f));
        g.strokePath (path, juce::PathStrokeType (1.5f));
        g.setColour (theme::dim);
        g.setFont (theme::font (11.0f, true));
        g.drawText (chipName (other), area.reduced (8.0f, 0.0f), juce::Justification::centredLeft, true);
    }
}

void CurveEditor::paint (juce::Graphics& g)
{
    if (range.isEmpty())
    {
        g.setColour (theme::dim);
        g.setFont (theme::font (15.0f));
        g.drawFittedText ("Pick a range to draw across: tap Range, then the first and last pad", getLocalBounds().reduced (20),
                          juce::Justification::centred, 3);
        return;
    }
    paintStrip (g, stripArea);
    paintLane (g);
    paintMiniLanes (g);
    paintToneBand (g, bandArea);
}

void CurveEditor::tick()
{
    const double now = controller.playhead().position();
    if (std::abs (now - shownPlayhead) > 1.0e-6)
    {
        const bool wasShown = shownPlayhead >= range.start && shownPlayhead <= viewEnd();
        const bool isShown = now >= range.start && now <= viewEnd();
        shownPlayhead = now;
        if (wasShown || isShown)
            repaint (laneArea.expanded (2.0f).toNearestInt());
    }
}

// --- menus ------------------------------------------------------------------------------------

void CurveEditor::chooseLaneToAdd()
{
    // The tones that play in the range come first, in the order they play; then the others.
    const auto& data = controller.songData();
    std::vector<int> order;
    if (! data.switches.empty())
        for (const int slot : guitarrero::slotsIn (data.switches, range))
            if (slot >= 0)
                order.push_back (slot);
    for (int slot = 0; slot < guitarrero::maxSongSlots; ++slot)
        if (std::find (order.begin(), order.end(), slot) == order.end())
            order.push_back (slot);

    auto candidates = std::make_shared<std::vector<Arranger::Lane>>();
    const auto item = [&] (juce::PopupMenu& menu, const Arranger::Lane& candidate, const juce::String& name)
    {
        if (! controller.arranger().laneExists (candidate))
            return;
        candidates->push_back (candidate);
        menu.addItem ((int) candidates->size(), name, true, ! controller.arranger().lanePoints (candidate).empty());
    };

    juce::PopupMenu menu;
    for (const int slot : order)
    {
        const auto* tone = controller.tones().slotTone (slot);
        if (tone == nullptr)
            continue;
        juce::PopupMenu toneMenu;
        if (tone->mod.isSet())
        {
            item (toneMenu, { slot, tone->mod.control }, "Mod strip: " + controller.arranger().laneName ({ slot, tone->mod.control }));
            toneMenu.addSeparator();
        }
        for (const auto& block : tone->chain)
        {
            const auto* type = guitarrero::findBlockType (block.type);
            if (type == nullptr)
                continue;
            juce::PopupMenu blockMenu;
            item (blockMenu, { slot, guitarrero::makeKey (block.id, "on") }, "On / Off");
            for (const auto& spec : type->params)
                item (blockMenu, { slot, guitarrero::makeKey (block.id, spec.id) }, juce::String::fromUTF8 (spec.name));
            const auto blockName = controller.arranger().laneName ({ slot, guitarrero::makeKey (block.id, "on") }).upToLastOccurrenceOf (" On", false, false);
            toneMenu.addSubMenu (blockName, blockMenu);
        }
        menu.addSubMenu (juce::String (letters[slot]) + "  " + juce::String::fromUTF8 (tone->name.c_str()), toneMenu);
    }
    menu.addSeparator();
    item (menu, {}, "Volume");

    juce::Component::SafePointer<CurveEditor> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (addButton), [safe, candidates] (int result)
    {
        if (safe != nullptr && result > 0 && result <= (int) candidates->size())
            safe->focus ((*candidates)[(size_t) result - 1]);
    });
}

void CurveEditor::chooseGrid()
{
    const auto& choices = gridChoices();
    auto* settings = controller.settings();
    const int chosen = settings != nullptr ? settings->getIntValue (gridSetting, -1) : -1;

    juce::PopupMenu menu;
    menu.addItem (1000, "Auto", true, chosen < 0);
    for (size_t i = 0; i < choices.size(); ++i)
        menu.addItem ((int) i + 1, choices[i].name, settings != nullptr, chosen == (int) i);

    juce::Component::SafePointer<CurveEditor> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (gridButton), [safe] (int result)
    {
        if (safe == nullptr || result <= 0)
            return;
        if (auto* chosenSettings = safe->controller.settings())
            chosenSettings->setValue (gridSetting, result == 1000 ? -1 : result - 1);
        safe->gridButton.setButtonText (safe->gridName());
        safe->repaint();
    });
}

void CurveEditor::chooseShape()
{
    const bool stepped = controller.arranger().laneSteps (lane) > 0;
    const bool has = ! controller.arranger().lanePoints (lane).empty();
    juce::PopupMenu menu;
    menu.addSectionHeader ("Across the range");
    menu.addItem (1, "Ramp up", ! stepped);
    menu.addItem (2, "Ramp down", ! stepped);
    menu.addItem (3, "Hold");
    menu.addItem (4, "Reset in range", has);
    menu.addSeparator();
    menu.addItem (5, "Clear the whole lane", has);

    juce::Component::SafePointer<CurveEditor> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (shapeButton), [safe] (int result)
    {
        if (safe != nullptr && result > 0)
            safe->applyShape (result);
    });
}

void CurveEditor::applyShape (int shape)
{
    const bool stepped = controller.arranger().laneSteps (lane) > 0;
    const auto points = controller.arranger().lanePoints (lane);
    const float held = guitarrero::valueAt (points, range.start, controller.arranger().laneBase (lane), stepped);
    bool done = false;
    juce::String what;
    switch (shape)
    {
        case 1: done = controller.arranger().drawLane (lane, range, { { range.start, 0.0f }, { range.end, 1.0f } }); what = "rises across the range"; break;
        case 2: done = controller.arranger().drawLane (lane, range, { { range.start, 1.0f }, { range.end, 0.0f } }); what = "falls across the range"; break;
        case 3: done = controller.arranger().drawLane (lane, range, { { range.start, held } }); what = "holds across the range"; break;
        case 4: done = controller.arranger().resetLane (lane, range); what = "is back to what came into the range"; break;
        case 5: done = controller.arranger().setLanePoints (lane, {}); what = "is cleared from the whole song"; break;
        default: break;
    }
    if (done && onHint)
        onHint (chipName (lane) + " " + what);
    refresh();
}

// --- gestures ----------------------------------------------------------------------------------

int CurveEditor::pointNear (juce::Point<float> where) const
{
    const auto points = controller.arranger().lanePoints (lane);
    int found = -1;
    float nearest = handleReach;
    for (size_t i = 0; i < points.size(); ++i)
    {
        if (points[i].beat < range.start - 1.0e-9 || points[i].beat > range.end + 1.0e-9)
            continue;
        const float distance = where.getDistanceFrom ({ xOf (points[i].beat), yOf (points[i].value, laneArea) });
        if (distance <= nearest)
        {
            nearest = distance;
            found = (int) i;
        }
    }
    return found;
}

void CurveEditor::audition (float value)
{
    fingerValue = value;
    if (controller.playhead().isPlaying() || lane.isVolume())
        return;
    const auto chain = controller.tones().slotChain (lane.slot);
    if (chain == nullptr)
        return;
    if (! auditioning)
    {
        auditionWas = chain->get (lane.key);
        auditioning = true;
    }
    chain->set (lane.key, value);
}

void CurveEditor::endAudition()
{
    if (! auditioning)
        return;
    auditioning = false;
    if (const auto chain = controller.tones().slotChain (lane.slot))
        chain->set (lane.key, auditionWas);
}

void CurveEditor::mouseDown (const juce::MouseEvent& e)
{
    gesture = Gesture::none;
    previewing = false;
    moved = false;
    if (range.isEmpty())
        return;

    const auto at = e.position;
    for (const auto& [other, area] : miniLanes)
        if (area.contains (at))
        {
            const auto chosen = other;      // focusing lays the strips out again
            focus (chosen);
            return;
        }
    if (! laneArea.contains (at))
        return;

    const int steps = controller.arranger().laneSteps (lane);
    const bool stepped = steps > 0;
    const float base = controller.arranger().laneBase (lane);
    const double beat = juce::jlimit (range.start, range.end - 1.0e-6, beatAt (at.x));
    const float value = shaped (valueAt (at.y));
    const auto points = controller.arranger().lanePoints (lane);
    finger = at;

    // A second tap: on a point takes it away, anywhere else puts the cell under it back.
    if (e.getNumberOfClicks() >= 2)
    {
        if (tool == Tool::points)
        {
            if (const int index = pointNear (at); index >= 0)
            {
                auto edited = points;
                edited.erase (edited.begin() + index);
                controller.arranger().setLanePoints (lane, edited);
            }
            return;
        }
        const double cell = grid() > 0.0 ? grid() : 1.0;
        const double from = range.start + std::floor ((beat - range.start) / cell) * cell;
        controller.arranger().resetLane (lane, { from, juce::jmin (range.end, from + cell) });
        return;
    }

    if (tool == Tool::draw || (tool == Tool::line && stepped))
    {
        gesture = Gesture::stroke;
        stroke = { { beat, value } };
        const auto drawn = guitarrero::drawnStretch (stroke, range, grid(), steps);
        preview = guitarrero::writeStretch (points, drawn.stretch, drawn.points, base, stepped);
        previewing = true;
        audition (value);
    }
    else if (tool == Tool::line)
    {
        gesture = Gesture::line;
        lineFrom = lineTo = { snapped (beat), value };
        audition (value);
    }
    else
    {
        working = points;
        if (const int index = pointNear (at); index >= 0)
        {
            gesture = Gesture::point;
            heldPoint = index;
            fingerValue = points[(size_t) index].value;
        }
        else
        {
            // On the line between two points the segment is taken whole; anywhere else a point is added there.
            const auto after = std::upper_bound (points.begin(), points.end(), beat,
                                                 [] (double b, const guitarrero::AutomationPoint& p) { return b < p.beat; });
            const bool between = after != points.begin() && after != points.end();
            const float lineY = yOf (guitarrero::valueAt (points, beat, base, stepped), laneArea);
            if (between && std::abs (at.y - lineY) <= handleReach)
            {
                gesture = Gesture::segment;
                heldPoint = (int) (after - points.begin()) - 1;
                segmentFrom = valueAt (at.y);
                fingerValue = guitarrero::valueAt (points, beat, base, stepped);
            }
            else
            {
                gesture = Gesture::point;
                heldPoint = guitarrero::addPoint (working, snapped (beat), base, stepped, range);
                fingerValue = heldPoint >= 0 ? working[(size_t) heldPoint].value : value;
                moved = true;       // added, so kept even if not dragged
            }
        }
        preview = working;
        previewing = true;
    }
    repaint();
}

void CurveEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (gesture == Gesture::none)
        return;

    const int steps = controller.arranger().laneSteps (lane);
    const bool stepped = steps > 0;
    const float base = controller.arranger().laneBase (lane);
    const auto points = controller.arranger().lanePoints (lane);
    const double beat = juce::jlimit (range.start, range.end - 1.0e-6, beatAt (e.position.x));
    const float value = shaped (valueAt (e.position.y));
    finger = e.position;
    moved = moved || e.getDistanceFromDragStart() > 2;

    switch (gesture)
    {
        case Gesture::stroke:
        {
            stroke.push_back ({ beat, value });
            const auto drawn = guitarrero::drawnStretch (stroke, range, grid(), steps);
            preview = guitarrero::writeStretch (points, drawn.stretch, drawn.points, base, stepped);
            audition (value);
            break;
        }
        case Gesture::line:
        {
            lineTo = { snapped (beat), e.mods.isShiftDown() ? lineFrom.value : value };
            previewing = std::abs (lineTo.beat - lineFrom.beat) > 1.0e-9;
            if (previewing)
            {
                const auto& first = lineFrom.beat < lineTo.beat ? lineFrom : lineTo;
                const auto& second = lineFrom.beat < lineTo.beat ? lineTo : lineFrom;
                preview = guitarrero::writeStretch (points, { first.beat, second.beat }, { first, second }, base, stepped);
            }
            audition (lineTo.value);
            break;
        }
        case Gesture::point:
        {
            preview = working;
            const float v = e.mods.isShiftDown() ? std::round (value * 100.0f) / 100.0f : value;
            guitarrero::movePoint (preview, heldPoint, snapped (beat), v);
            audition (v);
            break;
        }
        case Gesture::segment:
        {
            preview = working;
            guitarrero::shiftSegment (preview, heldPoint, valueAt (e.position.y) - segmentFrom);
            if (stepped)
                for (const int i : { heldPoint, heldPoint + 1 })
                    preview[(size_t) i].value = shaped (preview[(size_t) i].value);
            audition (preview[(size_t) heldPoint].value);
            break;
        }
        case Gesture::none:
            break;
    }
    repaint();
}

void CurveEditor::mouseUp (const juce::MouseEvent&)
{
    endAudition();
    const auto ended = gesture;
    gesture = Gesture::none;
    previewing = false;

    switch (ended)
    {
        case Gesture::stroke:
        {
            const auto drawn = guitarrero::drawnStretch (stroke, range, grid(), controller.arranger().laneSteps (lane));
            controller.arranger().drawLane (lane, drawn.stretch, drawn.points);
            break;
        }
        case Gesture::line:
            if (std::abs (lineTo.beat - lineFrom.beat) > 1.0e-9)
            {
                const auto& first = lineFrom.beat < lineTo.beat ? lineFrom : lineTo;
                const auto& second = lineFrom.beat < lineTo.beat ? lineTo : lineFrom;
                controller.arranger().drawLane (lane, { first.beat, second.beat }, { first, second });
            }
            break;
        case Gesture::point:
        case Gesture::segment:
            if (moved)
                controller.arranger().setLanePoints (lane, preview);
            break;
        case Gesture::none:
            break;
    }
    stroke.clear();
    heldPoint = -1;
    refresh();
}
