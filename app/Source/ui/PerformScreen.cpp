#include "PerformScreen.h"
#include "Haptics.h"

using guitarrero::ToneRack;

namespace
{
    constexpr int largestPadCount = 128;    // two Launchpads' worth: fine enough to give a few bars their own tone
    const char* const slotLetters[] = { "A", "B", "C", "D" };

    /// A section's name as shown. A song imported from Bitwig opens with the
    /// marker that names the song itself; on screen that stretch is the intro.
    juce::String sectionLabel (const guitarrero::Song& song, const guitarrero::SongUserData& data, int index)
    {
        const auto name = guitarrero::sectionNameOf (song, data, index);
        if (index == 0 && (name == song.title || name.empty()) && song.sections.size() > 1)
            return "Intro";
        return juce::String::fromUTF8 (name.c_str());
    }

    juce::String barsOf (const guitarrero::Song& song, guitarrero::BeatRange range)
    {
        const double bar = song.beatsPerBar();
        const int first = (int) std::floor (range.start / bar + 1.0e-6) + 1;
        const int last = juce::jmax (first, (int) std::ceil (range.end / bar - 1.0e-6));
        return first == last ? "bar " + juce::String (first) : "bars " + juce::String (first) + " to " + juce::String (last);
    }
}

// --- TakeLanes ------------------------------------------------------------------------

namespace
{
    constexpr int lanesHeader = 30, laneNumberWidth = 30;
}

TakeLanes::TakeLanes (Arranger& arrangerToUse) : arranger (arrangerToUse)
{
    closeButton.getProperties().set (buttonStyle::quiet, true);
    closeButton.onClick = [this] { if (onClose) onClose(); };
    addAndMakeVisible (closeButton);

    // Settles the loop as it sounds; the other takes are deleted.
    commitButton.onClick = [this]
    {
        const auto& groups = arranger.takes().groups;
        if (shownGroup < 0 || shownGroup >= (int) groups.size())
            return;
        const auto range = groups[(size_t) shownGroup].range;
        juce::Component::SafePointer<TakeLanes> safe (this);
        ui::confirm ("Commit these takes?", "The loop keeps what it plays now; the takes it does not play are deleted.", "Commit",
                     [safe, range]
        {
            if (safe == nullptr)
                return;
            if (safe->arranger.commitTakes (range) == 0)
            {
                if (safe->onHint)
                    safe->onHint ("Stop recording to commit takes");
                return;
            }
            if (safe->onHint)
                safe->onHint ("Takes committed: " + barsOf (safe->arranger.document().song(), range) + " keep what they play");
        });
    };
    addAndMakeVisible (commitButton);
}

int TakeLanes::heightFor (int takes, int available)
{
    const int lane = juce::jlimit (16, 30, (available - lanesHeader - 6) / juce::jmax (1, takes));
    return lanesHeader + takes * lane + 6;
}

void TakeLanes::show (int groupIndex, guitarrero::BeatRange shownStretch)
{
    shownGroup = groupIndex;
    stretch = shownStretch;
    repaint();
}

void TakeLanes::resized()
{
    auto header = getLocalBounds().removeFromTop (lanesHeader);
    closeButton.setBounds (header.removeFromRight (lanesHeader).reduced (3));
    commitButton.setBounds (header.removeFromRight (72).reduced (2, 3));
}

juce::Rectangle<int> TakeLanes::laneArea (int take) const
{
    const auto& groups = arranger.takes().groups;
    if (shownGroup < 0 || shownGroup >= (int) groups.size())
        return {};
    const int count = (int) groups[(size_t) shownGroup].takes.size();
    auto area = getLocalBounds().reduced (3).withTrimmedTop (lanesHeader - 3);
    const int lane = area.getHeight() / juce::jmax (1, count);
    return area.withHeight (lane).withY (area.getY() + take * lane).reduced (0, 1);
}

void TakeLanes::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (theme::surface.withAlpha (0.97f));
    g.fillRoundedRectangle (bounds, theme::corner);
    g.setColour (theme::line);
    g.drawRoundedRectangle (bounds.reduced (0.5f), theme::corner, 1.0f);

    const auto& groups = arranger.takes().groups;
    if (shownGroup < 0 || shownGroup >= (int) groups.size())
        return;
    const auto& group = groups[(size_t) shownGroup];
    const auto& song = arranger.document().song();

    auto header = getLocalBounds().removeFromTop (lanesHeader).reduced (10, 0).withTrimmedRight (lanesHeader + 72);
    g.setColour (theme::text);
    g.setFont (theme::font (12.5f, true));
    g.drawFittedText ("Takes for " + barsOf (song, stretch) + "  (number: whole loop)", header,
                      juce::Justification::centredLeft, 1, 0.75f);

    const auto heard = group.takesIn (stretch);
    const int playing = heard.size() == 1 ? heard.front() : -1;
    const bool wholeLoop = group.takesIn (group.range).size() == 1;

    for (int i = 0; i < (int) group.takes.size(); ++i)
    {
        const auto lane = laneArea (i);
        const bool chosen = i == playing;
        auto number = lane.withWidth (laneNumberWidth);
        const auto wave = lane.withTrimmedLeft (laneNumberWidth + 4);

        // The number is lit when its take plays the whole loop; the lane when it plays this stretch.
        g.setColour (chosen && wholeLoop ? theme::active : theme::raised);
        g.fillRoundedRectangle (number.toFloat(), 5.0f);
        g.setColour (chosen && wholeLoop ? theme::textOn (theme::active) : theme::text);
        g.setFont (theme::font (12.0f, true));
        g.drawText (juce::String (i + 1), number, juce::Justification::centred, false);

        g.setColour (chosen ? theme::active.withAlpha (0.22f) : theme::raised);
        g.fillRoundedRectangle (wave.toFloat(), 5.0f);
        if (chosen)
        {
            g.setColour (theme::active);
            g.drawRoundedRectangle (wave.toFloat().reduced (0.5f), 5.0f, 1.5f);
        }
        if (const auto peaks = arranger.peaksOfTake (group.takes[(size_t) i]))
            ui::drawTakeWave (g, *peaks, group.range.start, song.bpm, wave.toFloat().reduced (4.0f, 2.0f), stretch.start, stretch.end,
                      (chosen ? theme::text : theme::dim).withAlpha (0.85f));
    }
}

void TakeLanes::mouseUp (const juce::MouseEvent& e)
{
    const auto& groups = arranger.takes().groups;
    if (shownGroup < 0 || shownGroup >= (int) groups.size() || e.mouseWasDraggedSinceMouseDown())
        return;

    for (int i = 0; i < (int) groups[(size_t) shownGroup].takes.size(); ++i)
    {
        const auto lane = laneArea (i);
        if (! lane.contains (e.getPosition()))
            continue;
        const bool whole = e.getPosition().x < lane.getX() + laneNumberWidth;
        const auto range = whole ? groups[(size_t) shownGroup].range : stretch;
        if (! arranger.chooseTake (shownGroup, range, i))
        {
            if (onHint)
                onHint ("Stop recording to choose between takes");
            return;
        }
        if (onHint)
            onHint ("Take " + juce::String (i + 1) + " now plays " + barsOf (arranger.document().song(), range));
        repaint();
        return;
    }
}

// --- PadGrid ------------------------------------------------------------------------

PadGrid::PadGrid (Controller& controllerToUse) : controller (controllerToUse), lanes (controllerToUse.arranger())
{
    addChildComponent (lanes);
    lanes.onClose = [this] { closeLanes(); };
    lanes.onHint = [this] (const juce::String& line) { if (onHint) onHint (line); };
    rebuild();
}

void PadGrid::openLanes (int padIndex)
{
    if (padIndex < 0 || padIndex >= (int) pads.size())
        return;
    const auto& pad = pads[(size_t) padIndex];
    const int group = controller.arranger().takes().groupAt (pad.startBeat);
    if (group < 0)
    {
        if (onHint)
            onHint ("Takes are recorded round a loop: pick a range, turn on Loop and press Rec in Playback");
        return;
    }

    lanesPad = padIndex;
    lanes.show (group, { pad.startBeat, pad.endBeat });
    lanes.setVisible (true);
    lanes.toFront (false);
    resized();
}

void PadGrid::closeLanes()
{
    lanesPad = -1;
    lanes.setVisible (false);
}

void PadGrid::rebuild()
{
    const auto& song = controller.song();

    // A new song starts at the finest zoom that fits; a zoom chosen by hand is kept within a song.
    if (laidOutSong != song.id || ! zoomedByHand)
    {
        barsEach = guitarrero::fitBarsPerPad (song, largestPadCount);
        zoomedByHand = false;
        rangeAnchor = -1;
    }
    laidOutSong = song.id;
    pads = guitarrero::buildPads (song, barsEach);

    // With no recorded switches the tone is the player's to choose, so the pads name none.
    const auto& switches = controller.songData().switches;
    toneLabels.assign (pads.size(), {});
    if (! switches.empty())
        for (size_t i = 0; i < pads.size(); ++i)
        {
            juce::StringArray letters;
            for (int slot : guitarrero::slotsIn (switches, { pads[i].startBeat, pads[i].endBeat }))
                if (slot == guitarrero::silentSlot)
                    letters.add ("Mute");
                else if (slot >= 0 && slot < ToneRack::numSlots)
                    letters.add (slotLetters[slot]);
            toneLabels[i] = letters.joinIntoString (" / ");
        }

    // The guitar's volume is piecewise straight, so its corners inside a pad draw it exactly.
    const auto& volume = controller.songData().volume;
    volumeShapes.assign (pads.size(), {});
    if (! volume.empty())
        for (size_t i = 0; i < pads.size(); ++i)
        {
            const double start = pads[i].startBeat, end = pads[i].endBeat, length = end - start;
            if (length <= 0.0)
                continue;
            const auto at = [&] (double beat) { return guitarrero::valueAt (volume, beat, guitarrero::fullVolume, false); };
            const auto arriving = [&] (double beat) { return at (beat - 1.0e-9); };

            std::vector<juce::Point<float>> shape { { 0.0f, at (start) } };
            for (const auto& point : volume)
                if (point.beat > start && point.beat < end)
                {
                    const auto x = (float) ((point.beat - start) / length);
                    shape.push_back ({ x, arriving (point.beat) });
                    shape.push_back ({ x, at (point.beat) });
                }
            shape.push_back ({ 1.0f, arriving (end) });

            const bool full = std::all_of (shape.begin(), shape.end(), [] (auto p) { return p.y >= guitarrero::fullVolume - 1.0e-4f; });
            if (! full)
                volumeShapes[i] = std::move (shape);
        }

    // Pads where a control of a tone is drawn to move get a mark.
    movedPads.assign (pads.size(), false);
    if (! controller.songData().lanes.empty())
        for (size_t i = 0; i < pads.size(); ++i)
            movedPads[i] = controller.arranger().anyControlMovesIn ({ pads[i].startBeat, pads[i].endBeat });

    // Takes still showing for a pad whose loop is gone (committed, or another song) are put away.
    if (lanes.isVisible())
    {
        const int group = lanesPad >= 0 && lanesPad < (int) pads.size() ? controller.arranger().takes().groupAt (pads[(size_t) lanesPad].startBeat) : -1;
        if (group < 0)
            closeLanes();
        else
            lanes.show (group, { pads[(size_t) lanesPad].startBeat, pads[(size_t) lanesPad].endBeat });
    }

    shownPlayingPad = -2;
    fitToView();
    resized();
    repaint();
}

namespace
{
    constexpr int smallestRow = 40;     // zoomed in, rows never get shorter than this: the grid scrolls instead
}

void PadGrid::fitToView()
{
    auto* view = findParentComponentOfClass<juce::Viewport>();
    if (view == nullptr || view->getWidth() <= 0)
        return;

    const auto heightAt = [this, view] (int width)
    {
        int cols = 16;
        while (cols > 4 && (float) width / (float) cols < 34.0f)
            cols /= 2;
        const float columnWidth = (float) width / (float) cols;
        const auto laid = guitarrero::placePads (pads, barsEach, controller.song().beatsPerBar(), cols, 18.0 / columnWidth);
        const int rowCount = laid.empty() ? 1 : laid.back().row + 1;
        const int row = juce::jmin (smallestRow, (int) (columnWidth * 1.15f));
        return juce::jmax (view->getHeight(), rowCount * row);
    };

    // With rows that do not fit, the scroll bar takes its width from the pads.
    int width = view->getWidth(), height = heightAt (width);
    if (height > view->getHeight())
    {
        width -= view->getScrollBarThickness();
        height = heightAt (width);
    }
    if (getWidth() != width || getHeight() != height)
        setSize (width, height);
}

bool PadGrid::canZoom (int direction) const noexcept
{
    return direction > 0 ? barsEach > guitarrero::minBarsPerPad : barsEach < guitarrero::maxBarsPerPad;
}

void PadGrid::zoom (int direction)
{
    const double wanted = direction > 0 ? guitarrero::finerBarsPerPad (barsEach) : guitarrero::coarserBarsPerPad (barsEach);
    if (wanted == barsEach)
        return;
    barsEach = wanted;
    zoomedByHand = true;
    laidOutSong = controller.song().id;
    pads = guitarrero::buildPads (controller.song(), barsEach);
    rebuild();
}

void PadGrid::flash (guitarrero::BeatRange range)
{
    flashed = range;
    flashedAt = juce::Time::getMillisecondCounter();
    flashLeft = 1.0f;
    repaint();
}

void PadGrid::setSelectingSection (bool shouldSelect)
{
    selectingSection = shouldSelect;
    if (shouldSelect)
        selectingRange = false;
    rangeAnchor = -1;
    repaint();
}

void PadGrid::setSelectingRange (bool shouldSelect)
{
    selectingRange = shouldSelect;
    if (shouldSelect)
        selectingSection = false;
    rangeAnchor = -1;
    repaint();
}

void PadGrid::setPickingCopy (bool shouldPick)
{
    pickingCopy = shouldPick && ! controller.playhead().range().isEmpty();
    copying = false;
    copyOver = -1;
    repaint();
}

guitarrero::BeatRange PadGrid::copyTarget() const
{
    const auto range = controller.playhead().range();
    if (! copying || copyOver < 0 || copyOver >= (int) pads.size() || range.isEmpty())
        return {};
    const double start = juce::jmax (0.0, pads[(size_t) copyOver].startBeat - copyGrabbedAt);
    return { start, juce::jmin (start + (range.end - range.start), controller.song().lengthBeats) };
}

void PadGrid::resized()
{
    const int count = (int) pads.size();
    if (count == 0 || getWidth() <= 0 || getHeight() <= 0)
        return;

    // Sixteen across reads as four-bar phrases; fewer when the pads would get too small to hit.
    columns = 16;
    while (columns > 4 && (float) getWidth() / (float) columns < 34.0f)
        columns /= 2;
    padWidth = (float) getWidth() / (float) columns;

    // A pad is as wide as it is long, so a short one reads as short; never too narrow to hit.
    places = guitarrero::placePads (pads, barsEach, controller.song().beatsPerBar(), columns, 18.0 / padWidth);
    rows = places.empty() ? 1 : places.back().row + 1;
    padHeight = juce::jmin ((float) getHeight() / (float) rows, padWidth * 1.15f, 72.0f);

    // The takes drop down from their pad, wide enough to read, and up from it when there is no room below.
    if (lanes.isVisible() && lanesPad >= 0 && lanesPad < count)
    {
        const auto pad = padBounds (lanesPad).toNearestInt();
        const auto& groups = controller.arranger().takes().groups;
        const int takes = lanes.group() >= 0 && lanes.group() < (int) groups.size() ? (int) groups[(size_t) lanes.group()].takes.size() : 1;
        const int width = juce::jmin (getWidth(), juce::jmax (pad.getWidth(), 300));
        const int below = getHeight() - pad.getBottom() - 4, above = pad.getY() - 4;
        const int height = TakeLanes::heightFor (takes, juce::jmax (below, above));
        auto area = juce::Rectangle<int> (width, height).withCentre (pad.getCentre());
        area.setY (height <= below || below >= above ? pad.getBottom() + 4 : pad.getY() - 4 - height);
        lanes.setBounds (area.constrainedWithin (getLocalBounds()));
    }
}

float PadGrid::padsTop() const noexcept
{
    return juce::jmax (0.0f, ((float) getHeight() - padHeight * (float) rows) * 0.5f);
}

juce::Rectangle<float> PadGrid::padBounds (int index) const
{
    if (index < 0 || index >= (int) places.size())
        return {};
    const auto& place = places[(size_t) index];
    const float top = ((float) getHeight() - padHeight * (float) rows) * 0.5f;
    return juce::Rectangle<float> ((float) place.x * padWidth, top + (float) place.row * padHeight,
                                   (float) place.width * padWidth, padHeight).reduced (2.5f);
}

int PadGrid::padAtPoint (juce::Point<int> point) const
{
    for (int i = 0; i < (int) pads.size(); ++i)
        if (padBounds (i).expanded (2.5f).contains (point.toFloat()))
            return i;
    return -1;
}

void PadGrid::tick()
{
    ++blink;

    // A pad held still for a moment is armed: a drag up or down now sets its level, and
    // the pads stop scrolling under the finger.
    if (pressedPad >= 0 && press.tick (juce::Time::getMillisecondCounter()))
    {
        setViewportIgnoreDragFlag (true);
        const auto& pad = pads[(size_t) pressedPad];
        levelRange = controller.arranger().levelStretchFor ({ pad.startBeat, pad.endBeat });
        levelFrom = levelNow = controller.arranger().volumeAt (levelRange);
        haptics::armed();
        repaint();
    }

    if (wheeling && juce::Time::getMillisecondCounter() - lastWheelAt > 400)
    {
        commitLevel();
        pressedPad = -1;
    }
    const int playing = guitarrero::padAt (pads, controller.playhead().position());
    const auto& transport = controller.session().transport();
    const int pending = transport.hasPendingSeek() ? guitarrero::padAt (pads, transport.pendingSeek()) : -1;
    const auto range = controller.playhead().range();
    const bool loopOn = controller.playhead().isLoopEnabled();

    if (flashLeft > 0.0f)
        flashLeft = juce::jmax (0.0f, 1.0f - (float) (juce::Time::getMillisecondCounter() - flashedAt) / 600.0f);

    // The take's waveform: a new take, or more of it recorded, is drawn a few times a second.
    const auto nowPeaks = controller.session().takePeaks();
    const bool recording = controller.playhead().isTakeRecording();
    bool waveChanged = nowPeaks != peaks || recording != shownRecording;
    if (nowPeaks != nullptr && nowPeaks->version() != shownPeaksVersion && blink % 3 == 0)
        waveChanged = true;
    if (waveChanged)
    {
        peaks = nowPeaks;
        shownPeaksVersion = peaks != nullptr ? peaks->version() : 0;
        shownRecording = recording;
    }

    // Round a loop, the pass being recorded.
    const auto loop = controller.playhead().loopBeingRecorded();
    const int pass = loop != nullptr ? loop->currentPass() : -1;
    const auto nowPass = loop != nullptr ? loop->peaksOf (pass) : nullptr;
    if (pass != shownPass || nowPass != passPeaks || (nowPass != nullptr && nowPass->version() != shownPassVersion && blink % 3 == 0))
    {
        passPeaks = nowPass;
        shownPass = pass;
        shownPassVersion = nowPass != nullptr ? nowPass->version() : 0;
        waveChanged = true;
    }

    // Zoomed in, the grid scrolls to keep the pad playing in view.
    if (playing != shownPlayingPad && playing >= 0)
        if (auto* view = findParentComponentOfClass<juce::Viewport>())
        {
            const auto pad = padBounds (playing).toNearestInt();
            const auto seen = view->getViewArea();
            if (pad.getY() < seen.getY() || pad.getBottom() > seen.getBottom())
                view->setViewPosition (0, juce::jmax (0, pad.getY() - pad.getHeight() / 2));
        }

    const bool animating = pending >= 0 || (selectingRange && rangeAnchor >= 0);
    if (waveChanged || playing != shownPlayingPad || pending != shownPendingPad || loopOn != shownLoopEnabled
        || range.start != shownRange.start || range.end != shownRange.end || (animating && blink % 4 == 0) || flashLeft > 0.0f)
    {
        shownPlayingPad = playing;
        shownPendingPad = pending;
        shownRange = range;
        shownLoopEnabled = loopOn;
        repaint();
    }
}

void PadGrid::paint (juce::Graphics& g)
{
    if (pads.empty())
    {
        g.setFont (theme::font (15.0f));
        g.setColour (theme::dim);
        g.drawFittedText (controller.library().songs().empty()
                              ? "No songs yet. Sync with your computer in Settings, or just play: the tones below are live."
                              : "Choose a song in Setlists.",
                          getLocalBounds().reduced (20), juce::Justification::centred, 2);
        return;
    }

    const bool pulse = (blink / 8) % 2 == 0;
    const auto range = shownRange;
    int lastSection = -1;

    for (int i = 0; i < (int) pads.size(); ++i)
    {
        const auto& pad = pads[(size_t) i];
        const auto bounds = padBounds (i);
        const float radius = juce::jmin (7.0f, bounds.getHeight() * 0.22f);
        const auto colour = theme::sectionColour (pad.colour);
        const bool playing = i == shownPlayingPad;
        const bool hasRange = ! range.isEmpty();
        const bool inRange = hasRange && pad.startBeat >= range.start - 1.0e-6 && pad.endBeat <= range.end + 1.0e-6;

        // The playhead is the one bright pad; its section colour stays as a rim. With a
        // range picked, the pads outside it are dimmed.
        g.setColour (playing ? theme::active : colour.withMultipliedBrightness (inRange || ! hasRange ? 1.0f : 0.45f));
        g.fillRoundedRectangle (bounds, radius);
        if (playing)
        {
            g.setColour (colour);
            g.drawRoundedRectangle (bounds.reduced (1.5f), radius, 3.0f);
        }

        // With the loop on, a bar along the top of each pad it goes round.
        if (inRange && shownLoopEnabled)
        {
            juce::Graphics::ScopedSaveState state (g);
            juce::Path clip;
            clip.addRoundedRectangle (bounds, radius);
            g.reduceClipRegion (clip);
            g.setColour (playing ? theme::background.withAlpha (0.6f) : theme::active);
            g.fillRect (bounds.withHeight (3.0f));
        }

        const auto ink = theme::textOn (playing ? theme::active : colour);

        // The take under everything else on the pad; round a loop being recorded, the pass coming in.
        const auto waveArea = bounds.reduced (2.0f, 3.0f);
        const auto waveInk = ink.withAlpha (0.38f);
        const auto loop = controller.playhead().loopBeingRecorded();
        if (loop != nullptr && passPeaks != nullptr && pad.startBeat >= loop->loop().start - 1.0e-6 && pad.endBeat <= loop->loop().end + 1.0e-6)
            drawWaveform (g, *passPeaks, loop->loop().start, waveArea, pad.startBeat, pad.endBeat, waveInk);
        else if (peaks != nullptr)
            drawWaveform (g, *peaks, 0.0, waveArea, pad.startBeat, pad.endBeat, waveInk);

        // Which of a loop's takes the pad plays, top right: "T3", or "T1+3" where it changes.
        const auto& takes = controller.arranger().takes();
        if (const int group = takes.groupAt (pad.startBeat); group >= 0 && bounds.getWidth() >= 24.0f)
        {
            juce::StringArray numbers;
            for (const int take : takes.groups[(size_t) group].takesIn ({ pad.startBeat, pad.endBeat }))
                numbers.add (juce::String (take + 1));
            g.setFont (theme::font (juce::jlimit (8.0f, 11.0f, bounds.getHeight() * 0.3f), true));
            g.setColour (ink.withAlpha (0.9f));
            g.drawFittedText ("T" + numbers.joinIntoString ("+"), bounds.reduced (4.0f, 3.0f).toNearestInt(),
                              juce::Justification::topRight, 1, 0.7f);
        }

        // Name each section on its first pad when there is room; a section cut in two by a
        // colour goes on under its name, unnamed again.
        const auto& sections = controller.song().sections;
        const bool carriesOn = pad.section > 0 && pad.section < (int) sections.size()
                            && sections[(size_t) pad.section - 1].name == sections[(size_t) pad.section].name;
        if (pad.section != lastSection && ! carriesOn && bounds.getWidth() >= 30.0f)
        {
            g.setFont (theme::font (juce::jmin (11.0f, bounds.getHeight() * 0.3f), true));
            g.setColour (ink.withAlpha (0.9f));
            g.drawText (sectionLabel (controller.song(), controller.songData(), pad.section), bounds.reduced (4.0f, 3.0f), juce::Justification::topLeft, true);
        }
        lastSection = pad.section;

        // The guitar's volume across the pad: what it is turned down by is shaded, a fade a wedge.
        // While a level is being dragged, or a pad is armed for one, the pads it covers show it.
        const bool levelling = (settingLevel || press.isArmed()) && pad.startBeat >= levelRange.start - 1.0e-6 && pad.endBeat <= levelRange.end + 1.0e-6;
        const std::vector<juce::Point<float>> levelShape { { 0.0f, levelNow }, { 1.0f, levelNow } };
        if (const auto& shape = levelling ? levelShape : volumeShapes[(size_t) i];
            ! shape.empty() && ! (levelling && levelNow >= guitarrero::fullVolume))
        {
            const auto inner = bounds.reduced (1.0f);
            const auto pointAt = [&inner] (juce::Point<float> p)
            {
                return juce::Point<float> (inner.getX() + p.x * inner.getWidth(), inner.getBottom() - p.y * inner.getHeight());
            };
            juce::Path line, shade;
            shade.startNewSubPath (inner.getTopLeft());
            for (size_t k = 0; k < shape.size(); ++k)
            {
                const auto p = pointAt (shape[k]);
                if (k == 0)
                    line.startNewSubPath (p);
                else
                    line.lineTo (p);
                shade.lineTo (p);
            }
            shade.lineTo (inner.getTopRight());
            shade.closeSubPath();

            juce::Graphics::ScopedSaveState state (g);
            juce::Path clip;
            clip.addRoundedRectangle (bounds, radius);
            g.reduceClipRegion (clip);
            g.setColour (theme::background.withAlpha (0.5f));
            g.fillPath (shade);
            g.setColour (ink.withAlpha (0.8f));
            g.strokePath (line, juce::PathStrokeType (1.5f));
        }

        // The tones heard in the pad, by letter.
        if (const auto& label = toneLabels[(size_t) i]; label.isNotEmpty() && bounds.getWidth() >= 16.0f)
        {
            g.setFont (theme::font (juce::jlimit (8.0f, 12.0f, bounds.getHeight() * 0.34f), true));
            g.setColour (ink.withAlpha (0.85f));
            g.drawFittedText (label, bounds.reduced (3.0f, 2.0f).toNearestInt(), juce::Justification::bottomRight, 1, 0.6f);
        }

        // A small wave where a control is drawn to move.
        if (i < movedPads.size() && movedPads[(size_t) i] && bounds.getWidth() >= 22.0f && bounds.getHeight() >= 18.0f)
        {
            const auto mark = juce::Rectangle<float> (12.0f, 6.0f).withPosition (bounds.getX() + 5.0f, bounds.getBottom() - 11.0f);
            juce::Path wave;
            wave.startNewSubPath (mark.getX(), mark.getCentreY());
            wave.cubicTo (mark.getX() + 3.0f, mark.getY() - 2.0f, mark.getX() + 3.0f, mark.getY() - 2.0f, mark.getCentreX(), mark.getCentreY());
            wave.cubicTo (mark.getCentreX() + 3.0f, mark.getBottom() + 2.0f, mark.getCentreX() + 3.0f, mark.getBottom() + 2.0f, mark.getRight(), mark.getCentreY());
            g.setColour (ink.withAlpha (0.85f));
            g.strokePath (wave, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // A stretch that was just changed lights up and fades back.
        if (flashLeft > 0.0f && pad.startBeat >= flashed.start - 1.0e-6 && pad.endBeat <= flashed.end + 1.0e-6)
        {
            g.setColour (juce::Colours::white.withAlpha (0.7f * flashLeft * flashLeft));
            g.fillRoundedRectangle (bounds, radius);
        }

        // While recording, the pads being written are ringed in red.
        if (shownRecording)
        {
            const auto window = controller.playhead().takeWindow();
            if (pad.endBeat > window.start + 1.0e-6 && pad.startBeat < window.end - 1.0e-6)
            {
                g.setColour (theme::record);
                g.drawRoundedRectangle (bounds.reduced (1.0f), radius, 2.0f);
            }
        }

        // Where a copy of the range would land, while it is being placed.
        if (copying)
        {
            const auto target = copyTarget();
            if (! target.isEmpty() && pad.endBeat > target.start + 1.0e-6 && pad.startBeat < target.end - 1.0e-6)
            {
                g.setColour (juce::Colours::white.withAlpha (0.25f));
                g.fillRoundedRectangle (bounds, radius);
                g.setColour (theme::active);
                g.drawRoundedRectangle (bounds.reduced (1.0f), radius, 2.5f);
            }
        }

        const bool pendingSeek = i == shownPendingPad && pulse;
        const bool anchor = selectingRange && i == rangeAnchor && pulse;
        if (pendingSeek || anchor || (levelling && ! wheeling))
        {
            g.setColour (theme::active);
            g.drawRoundedRectangle (bounds.reduced (0.5f), radius, 2.5f);
        }
    }

    // While a level is dragged, or a pad armed for one, what it comes to, over the pad.
    if ((settingLevel || press.isArmed()) && pressedPad >= 0)
    {
        const float gain = guitarrero::volumeGain (levelNow);
        const juce::String reading = gain <= 0.0f ? juce::String ("Mute")
                                                  : juce::String (juce::Decibels::gainToDecibels (gain), 1) + " dB";
        const auto pad = padBounds (pressedPad);
        auto bubble = juce::Rectangle<float> (64.0f, 26.0f).withCentre ({ pad.getCentreX(), pad.getY() - 16.0f });
        if (bubble.getY() < 0.0f)
            bubble.setY (pad.getBottom() + 3.0f);
        bubble = bubble.constrainedWithin (getLocalBounds().toFloat());
        g.setColour (theme::background.withAlpha (0.92f));
        g.fillRoundedRectangle (bubble, 6.0f);
        g.setColour (theme::active);
        g.drawRoundedRectangle (bubble.reduced (0.5f), 6.0f, 1.5f);
        g.setFont (theme::font (13.0f, true));
        g.setColour (theme::text);
        g.drawText (reading, bubble, juce::Justification::centred, false);
    }
}

void PadGrid::drawWaveform (juce::Graphics& g, const guitarrero::TakePeaks& wave, double originBeat,
                            juce::Rectangle<float> area, double startBeat, double endBeat, juce::Colour colour) const
{
    ui::drawTakeWave (g, wave, originBeat, controller.song().bpm, area, startBeat, endBeat, colour);
}

void PadGrid::mouseDown (const juce::MouseEvent& e)
{
    pressedPad = -1;
    settingLevel = false;
    endPress();

    // With takes showing, a press anywhere else only puts them away.
    if (lanes.isVisible())
    {
        closeLanes();
        return;
    }

    const int index = padAtPoint (e.getPosition());
    if (index < 0)
        return;

    // Shift-click picks the range from the last pad tapped (or the range's start) to this one, as in a DAW.
    const auto range = controller.playhead().range();
    if (e.mods.isShiftDown() && ! pickingCopy)
    {
        const double from = shiftAnchor >= 0.0 ? shiftAnchor : ! range.isEmpty() ? range.start : pads[(size_t) index].startBeat;
        const int found = guitarrero::padAt (pads, from);
        const int anchor = found >= 0 ? found : index;
        shiftAnchor = pads[(size_t) anchor].startBeat;
        controller.playhead().setRange (guitarrero::rangeOfPads (pads, anchor, index));
        selectingRange = false;
        rangeAnchor = -1;
        repaint();
        if (onRangeChosen)
            onRangeChosen();
        return;
    }

    // Option-click, or a tap after Section, picks the whole section the pad belongs to.
    if ((e.mods.isAltDown() || selectingSection) && ! pickingCopy)
    {
        const auto section = guitarrero::rangeOfSection (pads, index);
        shiftAnchor = section.start;
        controller.playhead().setRange (section);
        selectingRange = selectingSection = false;
        rangeAnchor = -1;
        repaint();
        if (onRangeChosen)
            onRangeChosen();
        return;
    }

    // Placing a copy of the range: after Copy, wherever the finger goes down; with Cmd, by a pad of the range.
    const auto& pressed = pads[(size_t) index];
    const bool grabbed = e.mods.isCommandDown() && ! range.isEmpty() && ! selectingRange
                         && pressed.startBeat >= range.start - 1.0e-6 && pressed.endBeat <= range.end + 1.0e-6;
    if (pickingCopy || grabbed)
    {
        copying = true;
        copyOver = index;
        copyGrabbedAt = pickingCopy ? 0.0 : pressed.startBeat - range.start;
        repaint();
        return;
    }

    if (! selectingRange)
    {
        pressedPad = index;     // played when let go, unless it turns into a drag or is held
        press.begin (juce::Time::getMillisecondCounter(), e.source.isTouch());
        return;
    }

    if (rangeAnchor < 0)
    {
        rangeAnchor = index;
        repaint();
        return;
    }

    controller.playhead().setRange (guitarrero::rangeOfPads (pads, rangeAnchor, index));
    shiftAnchor = pads[(size_t) rangeAnchor].startBeat;
    selectingRange = false;
    rangeAnchor = -1;
    repaint();
    if (onRangeChosen)
        onRangeChosen();
}

void PadGrid::mouseDrag (const juce::MouseEvent& e)
{
    if (copying)
    {
        const int over = padAtPoint (e.getPosition());
        if (over != copyOver)
        {
            copyOver = over;
            repaint();
        }
        return;
    }

    if (pressedPad < 0 || pressedPad >= (int) pads.size())
        return;

    const auto offset = e.getOffsetFromDragStart();
    if (! press.drag ((float) offset.x, (float) offset.y))
        return;
    if (! settingLevel)
    {
        const auto& pad = pads[(size_t) pressedPad];
        levelRange = controller.arranger().levelStretchFor ({ pad.startBeat, pad.endBeat });
        levelFrom = controller.arranger().volumeAt (levelRange);
        settingLevel = true;
    }

    // The whole travel of the pedal in about the height of a phone's pad grid.
    constexpr float pixelsForFullTravel = 180.0f;
    levelNow = juce::jlimit (0.0f, guitarrero::fullVolume, levelFrom - press.levelTravel() / pixelsForFullTravel);
    repaint();
}

void PadGrid::endPress()
{
    press.cancel();
    setViewportIgnoreDragFlag (false);
}

void PadGrid::commitLevel()
{
    settingLevel = wheeling = false;
    // A level brought back to where it was is no edit.
    if (std::abs (levelNow - levelFrom) > 1.0e-3f && controller.arranger().setVolumeAcross (levelRange, levelNow))
        flash (levelRange);
    repaint();
}

void PadGrid::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    // Without Option a pan scrolls the pads, even over one.
    if (! e.mods.isAltDown() && ! wheeling)
    {
        Component::mouseWheelMove (e, wheel);
        return;
    }
    if (selectingRange || (settingLevel && ! wheeling))
        return;
    if (! wheeling)
    {
        const int index = padAtPoint (e.getPosition());
        if (index < 0)
            return;
        const auto& pad = pads[(size_t) index];
        pressedPad = index;
        levelRange = controller.arranger().levelStretchFor ({ pad.startBeat, pad.endBeat });
        levelFrom = levelNow = controller.arranger().volumeAt (levelRange);
        settingLevel = wheeling = true;
    }
    // Fingers up turn it up; with natural scrolling the delta comes reversed.
    const float delta = (wheel.isReversed ? -wheel.deltaY : wheel.deltaY);
    levelNow = juce::jlimit (0.0f, guitarrero::fullVolume, levelNow + delta * 0.5f);
    lastWheelAt = juce::Time::getMillisecondCounter();
    repaint();
}

void PadGrid::mouseUp (const juce::MouseEvent&)
{
    if (copying)
    {
        const auto target = copyTarget();
        const bool moved = std::abs (target.start - controller.playhead().range().start) > 1.0e-6;
        pickingCopy = copying = false;
        copyOver = -1;
        repaint();
        if (! target.isEmpty() && moved && onCopyTo)
            onCopyTo (target.start);
        else if (onHint)
            onHint ("Nothing copied");
        return;
    }

    const int index = pressedPad;
    pressedPad = -1;
    const auto outcome = press.end();
    endPress();
    if (settingLevel)
    {
        commitLevel();
        return;
    }
    repaint();      // takes down the armed look
    if (index < 0 || index >= (int) pads.size())
        return;
    if (outcome == ui::PadPress::Outcome::takes)
    {
        // Held and let go without a drag: the takes, where the loop has some.
        if (controller.arranger().takes().groupAt (pads[(size_t) index].startBeat) >= 0)
            openLanes (index);
        return;
    }
    if (outcome == ui::PadPress::Outcome::tap)
    {
        shiftAnchor = pads[(size_t) index].startBeat;
        controller.playhead().padTapped (pads[(size_t) index].startBeat);
    }
}

// --- ModStrip -----------------------------------------------------------------------------

void ModStrip::tick()
{
    const auto now = tones.mod (tones.liveSlot());
    if (now.available != shown.available || now.name != shown.name || now.reading != shown.reading
        || std::abs (now.position - shown.position) > 0.002f)
    {
        shown = now;
        repaint();
    }
}

void ModStrip::mouseDrag (const juce::MouseEvent& e)
{
    if (! shown.available || getHeight() <= 24)
        return;
    // The strip is a ribbon: the control goes to where the finger is.
    const float position = 1.0f - juce::jlimit (0.0f, 1.0f, ((float) e.y - 12.0f) / ((float) getHeight() - 24.0f));
    tones.setModPosition (tones.liveSlot(), position);
    tick();
}

void ModStrip::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    const float radius = juce::jmin (theme::corner, bounds.getWidth() * 0.5f);
    g.setColour (theme::raised);
    g.fillRoundedRectangle (bounds, radius);

    if (shown.available)
    {
        juce::Graphics::ScopedSaveState state (g);
        juce::Path track;
        track.addRoundedRectangle (bounds, radius);
        g.reduceClipRegion (track);
        const float top = 12.0f + (1.0f - shown.position) * (bounds.getHeight() - 24.0f);
        g.setColour (theme::faint);
        g.fillRect (bounds.withTop (top));
        g.setColour (theme::active);
        g.fillRect (juce::Rectangle<float> (bounds.getX(), top - 1.5f, bounds.getWidth(), 3.0f));
    }

    // What it moves, written up the strip, and where it stands along the bottom.
    g.setColour (shown.available ? theme::text : theme::faint);
    g.setFont (theme::font (12.0f, true));
    {
        juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::rotation (-juce::MathConstants<float>::halfPi, bounds.getCentreX(), bounds.getCentreY()));
        const auto along = juce::Rectangle<float> (bounds.getHeight() - 40.0f, bounds.getWidth()).withCentre (bounds.getCentre());
        g.drawText (shown.available ? shown.name.toUpperCase() : juce::String ("NO MOD"), along.toNearestInt(), juce::Justification::centred, true);
    }
    if (shown.available)
    {
        g.setFont (theme::font (10.5f));
        g.setColour (theme::text.withAlpha (0.85f));
        g.drawFittedText (shown.reading, getLocalBounds().removeFromBottom (18).reduced (1, 0), juce::Justification::centred, 1, 0.7f);
    }
}

// --- PerformScreen ----------------------------------------------------------------------

// --- RangeColours --------------------------------------------------------------------------

namespace
{
    constexpr int paletteColumns = 9, paletteRows = 3, swatchGap = 4, palettePadding = 6;
}

juce::Rectangle<int> RangeColours::sizeFor (int swatchHeight)
{
    const int swatchWidth = swatchHeight * 3 / 2;
    return { paletteColumns * swatchWidth + (paletteColumns - 1) * swatchGap + 2 * palettePadding,
             paletteRows * swatchHeight + (paletteRows - 1) * swatchGap + 2 * palettePadding };
}

juce::Rectangle<float> RangeColours::swatchBounds (int index) const
{
    const auto inner = getLocalBounds().toFloat().reduced ((float) palettePadding);
    const float width = (inner.getWidth() - (float) ((paletteColumns - 1) * swatchGap)) / (float) paletteColumns;
    const float height = (inner.getHeight() - (float) ((paletteRows - 1) * swatchGap)) / (float) paletteRows;
    const int column = index % paletteColumns, row = index / paletteColumns;
    return { inner.getX() + (float) column * (width + (float) swatchGap), inner.getY() + (float) row * (height + (float) swatchGap),
             width, height };
}

void RangeColours::refresh()
{
    const auto colour = arranger.rangeColour();
    if (colour != shown)
    {
        shown = colour;
        repaint();
    }
}

void RangeColours::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (theme::surface);
    g.fillRoundedRectangle (bounds, theme::corner);
    g.setColour (theme::line);
    g.drawRoundedRectangle (bounds.reduced (0.5f), theme::corner, 1.0f);

    const auto& palette = guitarrero::sectionPalette();
    for (int i = 0; i < (int) palette.size(); ++i)
    {
        const auto swatch = swatchBounds (i);
        const float radius = juce::jmin (5.0f, swatch.getHeight() * 0.25f);
        g.setColour (theme::sectionColour (palette[(size_t) i]));
        g.fillRoundedRectangle (swatch, radius);
        if (palette[(size_t) i] == shown)
        {
            g.setColour (theme::active);
            g.drawRoundedRectangle (swatch.expanded (1.5f), radius + 1.5f, 2.0f);
        }
    }
}

void RangeColours::mouseUp (const juce::MouseEvent& e)
{
    if (! getLocalBounds().contains (e.getPosition()))
        return;
    const auto& palette = guitarrero::sectionPalette();
    for (int i = 0; i < (int) palette.size(); ++i)
        if (swatchBounds (i).expanded ((float) swatchGap * 0.5f).contains (e.position))
        {
            if (onPick)
                onPick (palette[(size_t) i]);
            return;
        }
}

// --- TileButton ------------------------------------------------------------------------------

void TileButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto bounds = getLocalBounds().toFloat().reduced (2.5f);
    const float radius = juce::jmin (7.0f, bounds.getHeight() * 0.22f);
    g.setColour (down ? theme::active : over ? theme::raised.brighter (0.15f) : theme::raised);
    g.fillRoundedRectangle (bounds, radius);
    g.setColour (theme::line);
    g.drawRoundedRectangle (bounds.reduced (0.5f), radius, 1.0f);

    // The sign drawn, not set in type, so + and - are the same weight and size.
    const auto ink = ! isEnabled() ? theme::faint : down ? theme::textOn (theme::active) : theme::text;
    const float arm = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.2f;
    const auto centre = bounds.getCentre();
    g.setColour (ink);
    g.fillRoundedRectangle (juce::Rectangle<float> (arm * 2.0f, 2.5f).withCentre (centre), 1.0f);
    if (getName() == "+")
        g.fillRoundedRectangle (juce::Rectangle<float> (2.5f, arm * 2.0f).withCentre (centre), 1.0f);
}

PerformScreen::PerformScreen (Controller& controllerToUse, std::function<void()> openMix)
    : controller (controllerToUse), showMix (std::move (openMix)), grid (controllerToUse), modStrip (controllerToUse.tones()),
      editedSlot (controllerToUse.tones()), editor (editedSlot), curves (controllerToUse), rangeColours (controllerToUse.arranger())
{
    // Two-finger pans scroll the pads; with Option, over a pad, they set its level instead.
    gridView.setViewedComponent (&grid, false);
    gridView.setScrollBarsShown (true, false);
    gridView.setScrollBarThickness (12);
    addAndMakeVisible (gridView);
    addAndMakeVisible (modStrip);
    addChildComponent (editor);
    addChildComponent (curves);
    addAndMakeVisible (modeSwitch);
    addAndMakeVisible (inputMeter);
    addAndMakeVisible (outputMeter);

    for (auto* button : { &previousButton, &nextButton, &playButton, &loopButton, &recordButton,
                          &zoomOutButton, &zoomInButton, &editButton, &mixButton })
        addAndMakeVisible (button);
    addAndMakeVisible (rangeButton);
    addChildComponent (clearRangeButton);
    // On a phone, with no Option key, Section then a pad picks that pad's section.
    addChildComponent (sectionButton);
    addChildComponent (sectionNameButton);
   #if JUCE_IOS
    sectionButton.setVisible (true);
   #endif
    addChildComponent (rangeColours);
    addChildComponent (addTileButton);
    addChildComponent (removeTileButton);
    rangeButton.setButtonText ("Range");
    clearRangeButton.getProperties().set (buttonStyle::twoLines, true);

    for (auto* button : { &previousButton, &nextButton, &zoomOutButton, &zoomInButton, &mixButton })
        button->getProperties().set (buttonStyle::quiet, true);
    recordButton.getProperties().set (buttonStyle::danger, true);

    // Drawing lanes, < and > step the range through the song a phrase at a time; else they change song.
    previousButton.onClick = [this]
    {
        if (drawing)
            controller.playhead().stepRange (-1);
        else
            controller.selectSong (controller.songIndex() - 1);
    };
    nextButton.onClick = [this]
    {
        if (drawing)
            controller.playhead().stepRange (1);
        else
            controller.selectSong (controller.songIndex() + 1);
    };
    playButton.onClick = [this] { controller.playhead().togglePlay(); };

    // The take is recorded in playback, where the song's take plays wherever the guitar is not being recorded.
    recordButton.onClick = [this]
    {
        // Takes are only recorded in Playback: arming from another mode goes there.
        const bool switching = controller.mode() != Controller::Mode::playback && ! controller.playhead().isTakeRecording();
        if (switching)
            controller.setMode (Controller::Mode::playback);
        controller.playhead().setTakeRecording (! controller.playhead().isTakeRecording());
        if (switching && controller.playhead().isTakeRecording())
            notify ("Switched to Playback to record the take");
        refresh();
    };
    mixButton.onClick = [this] { if (showMix) showMix(); };
    editButton.onClick = [this] { setEditing (! editing); };
    zoomOutButton.onClick = [this] { grid.zoom (-1); refresh(); };
    zoomInButton.onClick = [this] { grid.zoom (1); refresh(); };

    // Range: tap it, then the first and last pad; tapped again while picking, it gives up.
    // Holding it, or Clear range beside the colours, lets go of it. The loop goes round
    // it, and only turns on and off.
    sectionButton.onClick = [this]
    {
        setDrawing (false);     // the section is picked on the pads
        grid.setSelectingSection (! grid.isSelectingSection());
        refresh();
    };
    sectionNameButton.onClick = [this]
    {
        const int index = selectedSection();
        if (index < 0)
            return;
        juce::Component::SafePointer<PerformScreen> safe (this);
        ui::askForText ("Rename section", sectionLabel (controller.song(), controller.songData(), index),
                        [safe, index] (juce::String name)
        {
            if (safe == nullptr)
                return;
            auto& c = safe->controller;
            c.document().edit ([&] (guitarrero::SongUserData& data)
                            { guitarrero::renameSection (c.song(), data, index, name.trim().toStdString()); });
            safe->grid.repaint();
            safe->refresh();
        });
    };
    const auto letGoOfRange = [this]
    {
        clearRange();
        notify ("Range cleared");
    };
    rangeButton.onTap = [this]
    {
        setDrawing (false);     // the range is picked on the pads
        grid.setSelectingRange (! grid.isSelectingRange());
        refresh();
    };
    // Held with a range picked, Range lets go of it; a tap never does.
    rangeButton.canHold = [this] { return controller.playhead().hasRange() && ! grid.isSelectingRange() && ! grid.isSelectingSection(); };
    rangeButton.onHold = letGoOfRange;
    clearRangeButton.onClick = letGoOfRange;

    // With a range picked, a colour is given to its bars, as Bitwig colours a marker.
    rangeColours.onPick = [this] (std::uint32_t colour)
    {
        if (controller.arranger().colourRange (colour))
            grid.flash (controller.playhead().range());
    };

    // The tiles at the foot of the pads stay put, to be tapped over and over.
    addTileButton.onClick = [this] { addTile(); };
    removeTileButton.onClick = [this] { removeTile(); };
    loopButton.onClick = [this]
    {
        if (! controller.playhead().hasRange())
        {
            notify ("Pick a range to loop first: tap Range, then the first and last pad");
            return;
        }
        controller.playhead().setLoopEnabled (! controller.playhead().isLoopEnabled());
        refresh();
    };
    grid.onHint = [this] (const juce::String& line) { notify (line); };
    grid.onRangeChosen = [this]
    {
        refresh();
        notify ("Hold a tone to give it these bars, a fade to fade the guitar across them, or tap Loop to go round them");
    };

    commitButton.onClick = [this] { commitTakes (controller.playhead().range()); };
    addChildComponent (commitButton);

    // Copy: tap it, then press the pad the copy starts on, sliding to correct; it is
    // copied when the finger comes up. Tapped again while placing, it gives up.
    copyButton.onClick = [this]
    {
        grid.setPickingCopy (! grid.isPickingCopy());
        if (grid.isPickingCopy())
            notify ("Press the pad the copy starts on, slide to correct, let go to copy");
        refresh();
    };
    addChildComponent (copyButton);
    grid.onCopyTo = [this] (double startBeat) { copyRange (startBeat); };

    // Curves: the range's automation, drawn across the width of the pads.
    curvesButton.onClick = [this] { setDrawing (! drawing); };
    addChildComponent (curvesButton);
    curves.onDone = [this] { setDrawing (false); };
    curves.onHint = [this] (const juce::String& line) { notify (line); };
    editedSlot.onDrawInSong = [this] (int slot, const std::string& key)
    {
        const Arranger::Lane lane { slot, key };
        drawLanes (&lane);
    };

    // With a range picked, holding a fade draws it across those bars on the guitar's volume.
    for (auto* button : { &fadeInButton, &fadeOutButton })
    {
        const bool in = button == &fadeInButton;
        button->setButtonText (in ? "Fade in" : "Fade out");
        button->getProperties().set (buttonStyle::twoLines, true);
        button->canHold = [this] { return controller.playhead().hasRange() && ! grid.isSelectingRange() && ! grid.isSelectingSection(); };
        button->onHold = [this, in] { fadeRange (in ? Arranger::Fade::in : Arranger::Fade::out); };
        button->onTap = [this, in] { notify ("Hold to fade the guitar " + juce::String (in ? "in" : "out") + " across the range"); };
        addChildComponent (button);
    }

    modeSwitch.onChange = [this] (int index)
    {
        controller.setMode (index == 1 ? Controller::Mode::playback : index == 2 ? Controller::Mode::live : Controller::Mode::practice);
    };

    for (int i = 0; i < ToneRack::numSlots; ++i)
    {
        auto& button = slotButtons[(size_t) i];
        button.getProperties().set (buttonStyle::twoLines, true);

        // With a range picked, holding a tone gives it those bars.
        button.canHold = [this] { return controller.playhead().hasRange() && ! grid.isSelectingRange() && ! grid.isSelectingSection(); };
        button.onHold = [this, i] { giveRangeTo (i); };
        button.onDrag = [this, i] (const juce::MouseEvent& e) { slotDragged (i, e); };
        button.onDrop = [this, i] (const juce::MouseEvent&) { slotDropped (i); };
        button.onTap = [this, i]
        {
            controller.tones().selectSlot (i);
            if (editing)
            {
                editedSlot.setSlot (i);
                editor.refresh();
            }
        };
        addAndMakeVisible (button);
    }

    controller.addChangeListener (this);
    refresh();
}

PerformScreen::~PerformScreen()
{
    controller.removeChangeListener (this);
}

void PerformScreen::changeListenerCallback (juce::ChangeBroadcaster*)
{
    grid.rebuild();
    refresh();
    if (drawing)
        curves.refresh();

    // Takes kept from going round a loop are pointed out, the first time they appear.
    int count = 0;
    for (const auto& group : controller.arranger().takes().groups)
        count += (int) group.takes.size();
    if (controller.song().id == shownTakesSong && count > shownTakeCount)
        notify (juce::String (count - shownTakeCount) + (count - shownTakeCount == 1 ? " take" : " takes")
                + " kept, the newest playing: hold a pad to choose another");
    shownTakesSong = controller.song().id;
    shownTakeCount = count;
}

void PerformScreen::setEditing (bool shouldEdit)
{
    editing = shouldEdit;
    if (editing)
    {
        drawing = false;
        curves.setVisible (false);
        editedSlot.setSlot (juce::jmax (0, controller.tones().liveSlot()));
        editor.refresh();
    }
    editor.setVisible (editing);
    gridView.setVisible (! editing && ! drawing);
    refresh();
    resized();
}

void PerformScreen::setDrawing (bool shouldDraw)
{
    shouldDraw = shouldDraw && controller.playhead().hasRange();
    if (shouldDraw == drawing)
        return;
    drawing = shouldDraw;
    if (drawing)
    {
        editing = false;
        editor.setVisible (false);
        grid.setPickingCopy (false);
        curves.refresh();
        notify ("Draw sweeps, Line draws a line, Points moves points; < and > go to the next bars");
    }
    curves.setVisible (drawing);
    gridView.setVisible (! drawing && ! editing);
    refresh();
    resized();
}

void PerformScreen::drawLanes (const Arranger::Lane* lane)
{
    // With no range, the four bars the playhead is in: a phrase to start from.
    if (! controller.playhead().hasRange() && controller.hasSong())
    {
        const double phrase = 4.0 * controller.song().beatsPerBar();
        const double start = std::floor (juce::jmax (0.0, controller.playhead().position()) / phrase) * phrase;
        controller.playhead().setRange ({ start, juce::jmin (controller.song().lengthBeats, start + phrase) });
    }
    setDrawing (true);
    if (lane != nullptr)
        curves.focus (*lane);
}

void PerformScreen::notify (const juce::String& message)
{
    notice = message;
    noticeUntil = juce::Time::getMillisecondCounter() + 3000;
    shownStatus = statusLine();
    repaint (headerArea);
}

void PerformScreen::clearRange()
{
    grid.setSelectingRange (false);
    grid.setSelectingSection (false);
    controller.playhead().setRange ({});
    refresh();
}

void PerformScreen::addTile()
{
    const auto& song = controller.song();
    if (! controller.hasSong() || song.sections.empty())
        return;

    // A pad's worth, counted from where the last section starts: a last pad cut short is filled out first.
    const double tile = grid.barsPerPad() * song.beatsPerBar();
    const double from = song.sections.back().beat;
    const double end = from + (std::floor ((song.lengthBeats - from) / tile + 1.0e-6) + 1.0) * tile;
    const guitarrero::BeatRange added { song.lengthBeats, end };
    if (! controller.arranger().setSongLength (end))
    {
        if (controller.playhead().isTakeRecording())
            notify ("Not while a take records");
        return;
    }
    notify ("Added " + barsOf (controller.song(), added) + ": tap again for more, Undo to take them back");
}

void PerformScreen::removeTile()
{
    const auto& pads = grid.padList();
    if (! controller.hasSong() || pads.empty())
        return;
    const double end = pads.back().startBeat;
    if (end < 1.0 - 1.0e-9)
    {
        notify ("A song keeps its first pad");
        return;
    }
    const guitarrero::BeatRange removed { end, controller.song().lengthBeats };
    const auto bars = barsOf (controller.song(), removed);
    if (! controller.arranger().setSongLength (end))
    {
        if (controller.playhead().isTakeRecording())
            notify ("Not while a take records");
        return;
    }
    notify ("Took away " + bars + ": Undo brings them back");
}

void PerformScreen::giveRangeTo (int slot)
{
    // Held on the tone that already plays the whole range, the bars are left silent.
    const auto range = controller.playhead().range();
    const bool silencing = controller.arranger().rangePlays (slot);
    if (! controller.arranger().giveRangeTo (silencing ? guitarrero::silentSlot : slot))
        return;

    // Shown at once rather than when the change message comes round.
    grid.rebuild();
    grid.flash (range);
    refresh();

    const double bar = controller.song().beatsPerBar();
    const int first = (int) std::floor (range.start / bar + 1.0e-6) + 1;
    const int last = juce::jmax (first, (int) std::ceil (range.end / bar - 1.0e-6));
    const juce::String bars = first == last ? "bar " + juce::String (first) : "bars " + juce::String (first) + " to " + juce::String (last);
    if (silencing)
        notify (bars.substring (0, 1).toUpperCase() + bars.substring (1) + (first == last ? " is" : " are") + " silent now");
    else
        notify (juce::String (slotLetters[slot]) + " now plays " + bars + "; hold it again to silence them");
}

void PerformScreen::copyRange (double startBeat)
{
    const auto from = controller.playhead().range();
    const auto copy = [this, from, startBeat]
    {
        const auto written = controller.arranger().copyRangeTo (startBeat);
        if (written.isEmpty())
        {
            notify ("Nothing copied");
            return;
        }
        // Shown at once rather than when the change message comes round.
        grid.rebuild();
        grid.flash (written);
        refresh();
        const auto& song = controller.song();
        notify (barsOf (song, from).substring (0, 1).toUpperCase() + barsOf (song, from).substring (1)
                + " copied onto " + barsOf (song, written));
    };

    // Loops with takes where the copy lands are committed first, which deletes the takes they do not play.
    const guitarrero::BeatRange target { startBeat, startBeat + (from.end - from.start) };
    if (! controller.arranger().hasTakesIn (target))
    {
        copy();
        return;
    }
    juce::Component::SafePointer<PerformScreen> safe (this);
    ui::confirm ("Copy over the takes in " + barsOf (controller.song(), target) + "?",
                 "Each loop with takes there is committed first: it keeps what it plays now, and the takes it does not play are deleted.",
                 "Copy", [safe, copy] { if (safe != nullptr) copy(); });
}

bool PerformScreen::keyPressed (const juce::KeyPress& key)
{
    if (key != juce::KeyPress (juce::KeyPress::backspaceKey) && key != juce::KeyPress (juce::KeyPress::deleteKey))
        return false;
    if (! controller.playhead().hasRange())
        return false;

    const auto range = controller.playhead().range();
    const auto clear = [this, range]
    {
        if (! controller.arranger().clearTakeInRange())
        {
            notify ("No recorded guitar to clear");
            return;
        }
        grid.rebuild();
        grid.flash (range);
        refresh();
        const auto bars = barsOf (controller.song(), range);
        notify ("Recorded guitar cleared from " + bars);
    };

    if (! controller.arranger().hasTakesIn (range))
    {
        clear();
        return true;
    }
    juce::Component::SafePointer<PerformScreen> safe (this);
    ui::confirm ("Clear the guitar in " + barsOf (controller.song(), range) + "?",
                 "Each loop with takes there is committed first: it keeps what it plays now, and the takes it does not play are deleted.",
                 "Clear", [safe, clear] { if (safe != nullptr) clear(); });
    return true;
}

void PerformScreen::commitTakes (guitarrero::BeatRange stretch)
{
    juce::Component::SafePointer<PerformScreen> safe (this);
    ui::confirm ("Commit the takes in " + barsOf (controller.song(), stretch) + "?",
                 "Each loop with takes there keeps what it plays now; the takes it does not play are deleted.", "Commit",
                 [safe, stretch]
    {
        if (safe == nullptr)
            return;
        const int settled = safe->controller.arranger().commitTakes (stretch);
        if (settled == 0)
            safe->notify ("Stop recording to commit takes");
        else
            safe->notify (juce::String (settled) + (settled == 1 ? " loop's takes" : " loops' takes") + " committed");
    });
}

void PerformScreen::fadeRange (Arranger::Fade fade)
{
    // Held on the fade the range already has, the guitar is back at full there.
    const auto range = controller.playhead().range();
    const bool removing = controller.arranger().rangeFades (fade);
    if (! controller.arranger().fadeRange (removing ? Arranger::Fade::none : fade))
        return;

    grid.rebuild();
    grid.flash (range);
    refresh();

    if (removing)
        notify ("The guitar is at full across the range again");
    else
        notify (juce::String ("The guitar fades ") + (fade == Arranger::Fade::in ? "in" : "out")
                + " across the range; hold it again to take the fade off");
}

int PerformScreen::slotButtonAt (juce::Point<float> point) const
{
    for (int i = 0; i < ToneRack::numSlots; ++i)
        if (slotButtons[(size_t) i].getBounds().toFloat().expanded ((float) theme::gap * 0.5f).contains (point))
            return i;
    return -1;
}

void PerformScreen::slotDragged (int from, const juce::MouseEvent& e)
{
    dragFrom = from;
    dragAt = e.getEventRelativeTo (this).position;
    const int over = slotButtonAt (dragAt);
    dragOver = over == from ? -1 : over;
    dragCopy = e.mods.isCommandDown();

    // Dragged up off the tones, well clear of them, it comes out of the song.
    const auto strip = slotButtons.front().getBounds().getUnion (slotButtons.back().getBounds()).toFloat();
    dragRemove = over < 0 && ! dragCopy && dragAt.y < strip.getY() - strip.getHeight() && controller.tones().slotTone (from) != nullptr;
    repaint();
}

void PerformScreen::slotDropped (int from)
{
    const int to = dragOver;
    const bool copy = dragCopy, remove = dragRemove;
    dragFrom = dragOver = -1;
    dragRemove = false;
    repaint();

    const auto nameIn = [this] (int slot)
    {
        const auto* tone = controller.tones().slotTone (slot);
        return tone != nullptr ? juce::String::fromUTF8 (tone->name.c_str()) : juce::String();
    };

    if (remove)
    {
        const auto name = nameIn (from);
        if (controller.tones().removeSlot (from))
        {
            refresh();
            notify (name + " is out of the song: its bars are silent");
        }
        return;
    }
    if (to < 0)
        return;
    const auto moving = nameIn (from), displaced = nameIn (to);

    if (copy ? controller.tones().duplicateSlot (from, to) : controller.tones().moveSlot (from, to))
    {
        refresh();
        if (copy)
            notify (nameIn (to) + " is now " + slotLetters[to]);
        else
            notify (moving + " moved to " + slotLetters[to]
                    + (displaced.isNotEmpty() ? ", " + displaced + " to " + slotLetters[from] : juce::String()));
    }
}

void PerformScreen::paintOverChildren (juce::Graphics& g)
{
    if (dragFrom < 0)
        return;

    const auto source = slotButtons[(size_t) dragFrom].getBounds().toFloat();

    // Where it would land, ringed; a tone that is moving leaves its slot dimmed.
    if (dragOver >= 0)
    {
        g.setColour (theme::active);
        g.drawRoundedRectangle (slotButtons[(size_t) dragOver].getBounds().toFloat().reduced (1.0f), theme::corner, 2.5f);
    }
    if (! dragCopy)
    {
        g.setColour (theme::background.withAlpha (0.55f));
        g.fillRoundedRectangle (source, theme::corner);
    }

    // The tone itself follows the finger, red where letting go takes it out of the song.
    const auto ghost = source.withCentre (dragAt).reduced (source.getWidth() * 0.06f, 4.0f);
    g.setColour (dragRemove ? theme::record.withAlpha (0.92f) : theme::raised.brighter (0.25f).withAlpha (0.92f));
    g.fillRoundedRectangle (ghost, theme::corner);
    g.setColour ((dragRemove ? theme::text : theme::active).withAlpha (0.6f));
    g.drawRoundedRectangle (ghost, theme::corner, 1.0f);

    const auto* tone = controller.tones().slotTone (dragFrom);
    const auto name = tone != nullptr ? juce::String::fromUTF8 (tone->name.c_str()) : juce::String();
    g.setColour (dragRemove ? theme::textOn (theme::record) : theme::text);
    g.setFont (theme::font (13.0f, true));
    g.drawFittedText ((dragRemove ? "Remove " : dragCopy ? "+ " : "") + name, ghost.reduced (8.0f, 2.0f).toNearestInt(),
                      juce::Justification::centred, 1, 0.7f);
}

juce::String PerformScreen::statusLine() const
{
    const auto& song = controller.song();
    if (controller.audio().isMuted())
        return "Guitar muted: tap the red button to be heard";
    if (notice.isNotEmpty() && juce::Time::getMillisecondCounter() < noticeUntil)
        return notice;
    if (! controller.hasSong())
        return "No song loaded";
    if (grid.isSelectingRange())
        return "Picking a range: tap its first and last pad";
    if (grid.isSelectingSection())
        return "Picking a section: tap one of its pads";
    if (controller.areStemsLoading())
        return "Loading backing";

    const double beat = controller.playhead().position();
    const int bar = juce::jlimit (1, juce::jmax (1, song.numBars()), (int) std::floor (juce::jmax (0.0, beat) / song.beatsPerBar()) + 1);
    const auto section = sectionLabel (song, controller.songData(), song.sectionAt (beat));
    const juce::String where = section + "   bar " + juce::String (bar) + " of " + juce::String (song.numBars());

    const auto barOf = [&song] (double at) { return juce::String ((int) std::floor (at / song.beatsPerBar() + 1.0e-9) + 1); };
    if (! controller.playhead().isPlaying())
    {
        if (! controller.playhead().isTakeRecording())
            return "Stopped at " + where;
        return controller.playhead().hasRange() ? "Ready to record bars " + barOf (controller.playhead().range().start) + " to "
                                           + barOf (controller.playhead().range().end - 1.0e-6) + ": press Play"
                                     : "Ready to record from bar " + barOf (juce::jmax (0.0, beat)) + ": press Play or a pad";
    }
    if (controller.playhead().isTakeRecording())
    {
        const auto window = controller.playhead().takeWindow();
        if (beat < window.start)
            return "Counting in: recording from bar " + barOf (window.start);
        if (const auto loop = controller.playhead().loopBeingRecorded())
        {
            const int pass = loop->currentPass();
            if (pass >= loop->maxPasses())
                return "No room for more takes: stop to keep them";
            return "Recording take " + juce::String (pass + 1) + ", round bars " + barOf (window.start) + " to " + barOf (window.end - 1.0e-6);
        }
        if (beat >= window.end)
            return "Recorded to bar " + barOf (window.end - 1.0e-6) + ": " + where;
        return "Recording: " + where;
    }
    if (beat < 0.0)
        return "Counting in";
    if (controller.mode() == Controller::Mode::playback)
        return (controller.arranger().hasTake() ? "Playing your take: " : "No take yet, press Rec to record one: ") + where;
    return "Playing: " + where;
}

int PerformScreen::selectedSection() const
{
    if (! controller.hasSong() || ! controller.playhead().hasRange())
        return -1;
    const auto& song = controller.song();
    const auto range = controller.playhead().range();
    const int index = song.sectionAt (range.start);
    if (index < 0 || index >= (int) song.sections.size())
        return -1;
    const double start = song.sections[(size_t) index].beat;
    const double end = index + 1 < (int) song.sections.size() ? song.sections[(size_t) index + 1].beat
                                                               : song.numBars() * song.beatsPerBar();
    return std::abs (range.start - start) < 1.0e-6 && std::abs (range.end - end) < 1.0e-6 ? index : -1;
}

void PerformScreen::refresh()
{
    const bool playing = controller.playhead().isPlaying();
    const int count = (int) controller.songList().size();
    const int index = controller.songIndex();

    playButton.setButtonText (playing ? "Stop" : "Play");
    playButton.setToggleState (playing, juce::dontSendNotification);
    playButton.setEnabled (controller.hasSong());

    loopButton.setToggleState (controller.playhead().isLoopEnabled(), juce::dontSendNotification);
    loopButton.setEnabled (controller.hasSong());

    rangeButton.setToggleState (controller.playhead().hasRange() || grid.isSelectingRange(), juce::dontSendNotification);
    rangeColours.refresh();
    rangeButton.setButtonText (grid.isSelectingRange() ? "Pick 2" : "Range");
    rangeButton.setEnabled (controller.hasSong());
    sectionButton.setToggleState (grid.isSelectingSection(), juce::dontSendNotification);
    sectionButton.setButtonText (grid.isSelectingSection() ? "Pick 1" : "Section");
    sectionButton.setEnabled (controller.hasSong());

    // The fades are there to be held while a range is picked.
    const bool showFades = controller.playhead().hasRange() && ! grid.isSelectingRange();
    fadeInButton.setToggleState (showFades && controller.arranger().rangeFades (Arranger::Fade::in), juce::dontSendNotification);
    fadeOutButton.setToggleState (showFades && controller.arranger().rangeFades (Arranger::Fade::out), juce::dontSendNotification);
    const bool showCommit = showFades && controller.arranger().hasTakesIn (controller.playhead().range());
    copyButton.setToggleState (grid.isPickingCopy(), juce::dontSendNotification);
    curvesButton.setToggleState (drawing, juce::dontSendNotification);
    if (drawing && ! controller.playhead().hasRange())
        setDrawing (false);
    // While drawing, the editor has its own way out, and the copy is placed on the pads.
    const bool showRangeTools = showFades && ! drawing;

    // Over the pads: the range's colours and a way to let go of it, top right; the tiles
    // that add and take away bars, bottom right.
    const bool showColours = showRangeTools && ! editing;
    const bool showTiles = controller.hasSong() && ! drawing && ! editing;
    if (fadeInButton.isVisible() != showFades || clearRangeButton.isVisible() != showColours
        || commitButton.isVisible() != showCommit || copyButton.isVisible() != showRangeTools
        || curvesButton.isVisible() != showRangeTools || addTileButton.isVisible() != showTiles
        || sectionNameButton.isVisible() != (selectedSection() >= 0))
    {
        sectionNameButton.setVisible (selectedSection() >= 0);
        fadeInButton.setVisible (showFades);
        fadeOutButton.setVisible (showFades);
        commitButton.setVisible (showCommit);
        copyButton.setVisible (showRangeTools);
        curvesButton.setVisible (showRangeTools);
        clearRangeButton.setVisible (showColours);
        rangeColours.setVisible (showColours);
        addTileButton.setVisible (showTiles);
        removeTileButton.setVisible (showTiles);
        if (! showFades)
            grid.setPickingCopy (false);
        resized();
    }

    if (const int section = selectedSection(); section >= 0)
    {
        const auto name = sectionLabel (controller.song(), controller.songData(), section);
        if (sectionNameButton.getButtonText() != name)
        {
            sectionNameButton.setButtonText (name);
            resized();
        }
    }

    previousButton.setEnabled (drawing || index > 0);
    nextButton.setEnabled (drawing || (index >= 0 && index + 1 < count));
    zoomOutButton.setEnabled (grid.canZoom (-1) && ! editing && ! drawing);
    zoomInButton.setEnabled (grid.canZoom (1) && ! editing && ! drawing);
    addTileButton.setEnabled (! controller.playhead().isTakeRecording());
    removeTileButton.setEnabled (! controller.playhead().isTakeRecording() && grid.padList().size() > 1);
    editButton.setToggleState (editing, juce::dontSendNotification);
    modeSwitch.setSelected (controller.mode() == Controller::Mode::playback ? 1 : controller.mode() == Controller::Mode::live ? 2 : 0);

    recordButton.setToggleState (controller.playhead().isTakeRecording(), juce::dontSendNotification);
    recordButton.setEnabled (controller.hasSong());

    const int live = controller.tones().liveSlot();
    for (int i = 0; i < ToneRack::numSlots; ++i)
    {
        auto& button = slotButtons[(size_t) i];
        const auto* tone = controller.tones().slotTone (i);
        button.setButtonText (tone != nullptr ? juce::String (slotLetters[i]) + "  " + juce::String::fromUTF8 (tone->name.c_str())
                                              : juce::String (slotLetters[i]));
        button.setEnabled (tone != nullptr);
        button.setToggleState (i == live, juce::dontSendNotification);
    }

    shownStatus = statusLine();
    modStrip.tick();
    repaint (headerArea);
}

void PerformScreen::tick()
{
    grid.tick();
    if (drawing)
        curves.tick();
    modStrip.tick();
    if (copyButton.getToggleState() != grid.isPickingCopy())
        copyButton.setToggleState (grid.isPickingCopy(), juce::dontSendNotification);
    inputMeter.setLevel (controller.session().rack().readInputPeak());
    outputMeter.setLevel (controller.session().readOutputPeak());

    const auto status = statusLine();
    if (status != shownStatus)
    {
        shownStatus = status;
        repaint (headerArea);
    }


    // Recorded tone switches move the live tone without anyone telling the screen.
    const int live = controller.tones().liveSlot();
    for (int i = 0; i < ToneRack::numSlots; ++i)
        if (slotButtons[(size_t) i].getToggleState() != (i == live))
            slotButtons[(size_t) i].setToggleState (i == live, juce::dontSendNotification);
}

void PerformScreen::paint (juce::Graphics& g)
{
    auto header = headerArea;
    const int index = controller.songIndex();
    const auto title = juce::String::fromUTF8 (controller.song().title.c_str());

    const auto heading = juce::String::fromUTF8 (guitarrero::headedTitle (title.toStdString(), controller.programFor (index)).c_str());
    const auto tempo = juce::String (guitarrero::tempoLabel (controller.song().bpm));

    // The title, its tempo after it in smaller, dimmer type, over the status; or, on a
    // line of its own, the title and tempo with the status after them.
    // On one line, a short title leaves the status the rest of the line.
    const bool oneLine = header.getHeight() < 40;
    auto size = juce::jmin (24.0f, (float) (oneLine ? header.getHeight() : header.getHeight() * 3 / 5) * 0.8f);
    const auto headingWidth = [&] (float s)
    {
        return juce::GlyphArrangement::getStringWidth (theme::font (s, true), heading) + 10.0f
               + juce::GlyphArrangement::getStringWidth (theme::font (s * 0.6f), tempo);
    };
    const int titleWidth = (int) headingWidth (size) + 16;
    auto titleRow = oneLine ? header.removeFromLeft (juce::jmin (titleWidth, header.getWidth() * 3 / 5))
                            : header.removeFromTop (header.getHeight() * 3 / 5);

    // Short of room, the title gets smaller before it gets cut.
    while (size > 14.0f && headingWidth (size) > (float) titleRow.getWidth())
        size -= 1.0f;
    g.setColour (theme::text);
    g.setFont (theme::font (size, true));
    g.drawText (heading, titleRow, juce::Justification::centredLeft, true);

    const int tempoX = titleRow.getX() + (int) juce::GlyphArrangement::getStringWidth (theme::font (size, true), heading) + 10;
    if (tempoX < titleRow.getRight())
    {
        g.setColour (theme::dim);
        g.setFont (theme::font (size * 0.6f));
        g.drawText (tempo, titleRow.withLeft (tempoX), juce::Justification::centredLeft, true);
    }

    g.setColour (controller.playhead().isTakeRecording() ? theme::record : theme::dim);
    g.setFont (theme::font (14.0f));
    g.drawText (shownStatus, header, oneLine ? juce::Justification::centredRight : juce::Justification::centredLeft, true);
}

void PerformScreen::resized()
{
    auto area = getLocalBounds();

    // Header: previous/next, title and status, the range's buttons and the zoom, then mode and meters.
    ui::HeaderNeeds needs;
    needs.cornerWidth = ui::cornerWidth;        // the save and mute buttons' corner
    needs.controlHeight = ui::muteHeight;
    needs.section = sectionButton.isVisible();
    needs.rangeTools = copyButton.isVisible();
    needs.drawing = drawing;
    if (sectionNameButton.isVisible())
    {
        const auto text = sectionNameButton.getButtonText();
        needs.sectionNameWidth = juce::jlimit (60, 160, (int) juce::GlyphArrangement::getStringWidth (theme::font (15.0f, true), text) + 24);
    }
    const auto header = ui::layoutHeader (area, needs);
    area.removeFromTop (header.height);

    const auto place = [] (juce::Component& component, juce::Rectangle<int> bounds)
    {
        component.setVisible (! bounds.isEmpty());
        component.setBounds (bounds);
    };
    place (previousButton, header.previous);
    place (nextButton, header.next);
    place (zoomOutButton, header.zoomOut);
    place (zoomInButton, header.zoomIn);
    modeSwitch.setBounds (header.mode);
    inputMeter.setBounds (header.inputMeter);
    outputMeter.setBounds (header.outputMeter);
    rangeButton.setBounds (header.range);
    sectionButton.setBounds (header.section);
    copyButton.setBounds (header.copy);
    curvesButton.setBounds (header.curves);
    sectionNameButton.setBounds (header.sectionName);
    headerArea = header.title;

    area.removeFromTop (theme::gap);

    // Bottom: transport on the left, the song's tones in the middle, edit and mix on the right.
    auto bottom = area.removeFromBottom (48);
    area.removeFromBottom (theme::gap);

    playButton.setBounds (bottom.removeFromLeft (76));
    bottom.removeFromLeft (theme::gap);
    loopButton.setBounds (bottom.removeFromLeft (64));
    bottom.removeFromLeft (theme::gap);
    recordButton.setBounds (bottom.removeFromLeft (56));
    bottom.removeFromLeft (theme::gap * 2);

    if (fadeInButton.isVisible())
    {
        fadeInButton.setBounds (bottom.removeFromLeft (60));
        bottom.removeFromLeft (theme::gap);
        fadeOutButton.setBounds (bottom.removeFromLeft (60));
        bottom.removeFromLeft (theme::gap * 2);
    }
    if (commitButton.isVisible())
    {
        commitButton.setBounds (bottom.removeFromLeft (72));
        bottom.removeFromLeft (theme::gap * 2);
    }

    mixButton.setBounds (bottom.removeFromRight (52));
    bottom.removeFromRight (theme::gap);
    editButton.setBounds (bottom.removeFromRight (56));
    bottom.removeFromRight (theme::gap);
    bottom.removeFromRight (theme::gap);

    const int slotWidth = (bottom.getWidth() - theme::gap * (ToneRack::numSlots - 1)) / ToneRack::numSlots;
    for (auto& button : slotButtons)
    {
        button.setBounds (bottom.removeFromLeft (slotWidth));
        bottom.removeFromLeft (theme::gap);
    }

    modStrip.setBounds (area.removeFromRight (44));
    area.removeFromRight (theme::gap + 2);
    editor.setBounds (area);
    curves.setBounds (area);

    // The tiles sit under the pads at the right, a column wide as the pads are.
    auto padArea = area;
    if (addTileButton.isVisible())
    {
        int columns = 16;
        while (columns > 4 && (float) area.getWidth() / (float) columns < 34.0f)
            columns /= 2;
        const int columnWidth = area.getWidth() / columns;
        auto strip = padArea.removeFromBottom (juce::jlimit (30, 40, columnWidth * 3 / 4));
        padArea.removeFromBottom (theme::gap / 2);
        addTileButton.setBounds (strip.removeFromRight (columnWidth));
        removeTileButton.setBounds (strip.removeFromRight (columnWidth));
    }
    gridView.setBounds (padArea);
    grid.fitToView();

    // The range's colours and Clear range float top right over the pads, which make room
    // below them only when they would be covered.
    if (rangeColours.isVisible())
    {
        const auto colours = RangeColours::sizeFor (padArea.getHeight() < 320 ? 14 : 18);
        auto row = padArea.withHeight (colours.getHeight());
        clearRangeButton.setBounds (row.removeFromRight (juce::jmax (64, colours.getHeight())));
        row.removeFromRight (theme::gap);
        rangeColours.setBounds (row.removeFromRight (colours.getWidth()));
        if (grid.padsTop() < (float) (colours.getHeight() + theme::gap))
        {
            padArea.removeFromTop (colours.getHeight() + theme::gap);
            gridView.setBounds (padArea);
            grid.fitToView();
        }
    }
}
