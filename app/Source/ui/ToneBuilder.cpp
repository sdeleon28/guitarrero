#include "ToneBuilder.h"

#include "BlockScope.h"
#include "guitarrero/Lfo.h"

namespace
{
    constexpr float dragThreshold = 8.0f;
    constexpr float removeDistance = 46.0f;     // how far off the chain a tile must be dragged to be removed

    juce::String text (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

    /// A block as the player knows it: "Filter", or "Filter (filter-2)" for a second one.
    juce::String blockName (const guitarrero::BlockState& block, const guitarrero::BlockType& type)
    {
        return block.id == block.type ? juce::String (type.name) : juce::String (type.name) + " (" + text (block.id) + ")";
    }

    /// A control as the player knows it: "Filter Cutoff".
    juce::String controlName (const guitarrero::Tone& tone, const std::string& key)
    {
        std::string blockId, paramId;
        const auto* block = guitarrero::splitKey (key, blockId, paramId) ? tone.findBlock (blockId) : nullptr;
        const auto* type = block != nullptr ? guitarrero::findBlockType (block->type) : nullptr;
        const int param = type != nullptr ? type->findParam (paramId) : -1;
        return param >= 0 ? blockName (*block, *type) + " " + type->params[(size_t) param].name : text (key);
    }

    /// What an LFO's tile says about it: its shape and how long a cycle takes.
    juce::String lfoDetail (const ToneHost& host, const std::string& blockId)
    {
        const auto* type = guitarrero::findBlockType ("lfo");
        const auto reading = [&] (const char* param)
        {
            return juce::String (type->params[(size_t) type->findParam (param)].text (host.value (guitarrero::makeKey (blockId, param))));
        };
        const bool free = guitarrero::stepOf (host.value (guitarrero::makeKey (blockId, "length")), guitarrero::lfo::numLengths) == 0;
        const bool drawn = host.value (guitarrero::makeKey (blockId, "drawn")) > 0.5f;
        return (drawn ? juce::String ("Drawn") : reading ("shape")) + ", " + (free ? reading ("rate") : reading ("length"));
    }

    /// The picture of an LFO: one cycle of its shape against the ranges of the controls it
    /// moves, from the start of each (along the lower line) to its end (the upper), as far
    /// along them as its size and offset take it, with a dot where it is now while the tone plays.
    class LfoView final : public juce::Component, private juce::Timer
    {
    public:
        LfoView (ToneHost& hostToUse, std::string id) : host (hostToUse), blockId (std::move (id))
        {
            startTimerHz (30);
        }

        /// Drawing on the picture makes the wave one's own: the first touch takes the
        /// shape it had, and dragging sets the points it passes over.
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (value ("drawn") <= 0.5f)
            {
                const int shape = guitarrero::stepOf (value ("shape"), guitarrero::lfo::numShapes);
                for (int i = 0; i < guitarrero::lfo::numPoints; ++i)
                    setPoint (i, guitarrero::lfo::wave (shape, (double) i / guitarrero::lfo::numPoints));
                host.setValue (guitarrero::makeKey (blockId, "drawn"), 1.0f);
                if (onDrawn)
                    onDrawn();
            }
            lastPoint = -1;
            drawAt (e.position);
        }

        void mouseDrag (const juce::MouseEvent& e) override { drawAt (e.position); }

        std::function<void()> onDrawn;

        /// Which point a place on the picture is over, and the wave there; -1 when it is
        /// off the plot or the wave does not reach across the ranges.
        static int pointAt (juce::Rectangle<float> plot, float x)
        {
            const float step = plot.getWidth() / (float) guitarrero::lfo::numPoints;
            return juce::jlimit (0, guitarrero::lfo::numPoints - 1, (int) std::floor ((x - plot.getX() + 0.5f * step) / step) % guitarrero::lfo::numPoints);
        }

        void paint (juce::Graphics& g) override
        {
            const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
            const bool drawn = value ("drawn") > 0.5f;
            float drawnPoints[guitarrero::lfo::numPoints];
            for (int i = 0; i < guitarrero::lfo::numPoints; ++i)
                drawnPoints[i] = value (pointName (i).c_str());
            const auto waveAt = [&] (int shape, double cycles) { return drawn ? guitarrero::lfo::drawnWave (drawnPoints, cycles) : guitarrero::lfo::wave (shape, cycles); };
            g.setColour (theme::surface);
            g.fillRoundedRectangle (bounds, theme::corner);

            const int shape = guitarrero::stepOf (value ("shape"), guitarrero::lfo::numShapes);
            const float size = 2.0f * value ("size"), offset = 2.0f * value ("offset") - 1.0f, depth = value ("depth");
            const bool on = value ("on") > 0.5f;
            const auto along = [size, offset] (float wave) { return offset + size * wave; };

            // Where it is in its cycles, while it is heard.
            double cycles = 0.0;
            float now = -1.0f;
            if (const auto chain = host.chain(); chain != nullptr && on)
                if (const int block = chain->findBlock (blockId); block >= 0)
                {
                    cycles = (double) chain->readout (block, 0);
                    now = chain->readout (block, 1);
                }
            const double whole = std::floor (cycles);

            // Tall enough for the ranges and for wherever the wave goes past their ends.
            const auto plot = plotArea();
            const float lowest = juce::jmin (0.0f, offset), highest = juce::jmax (1.0f, offset + size);
            const auto yFor = [&plot, lowest, highest] (float v) { return plot.getBottom() - plot.getHeight() * (v - lowest) / (highest - lowest); };

            const auto ranges = juce::Rectangle<float>::leftTopRightBottom (plot.getX(), yFor (1.0f), plot.getRight(), yFor (0.0f));
            g.setColour (theme::raised.withAlpha (0.6f));
            g.fillRect (ranges);
            g.setColour (theme::line);
            g.drawHorizontalLine ((int) ranges.getBottom(), plot.getX(), plot.getRight());
            g.drawHorizontalLine ((int) ranges.getY(), plot.getX(), plot.getRight());

            juce::Path path;
            const int points = juce::jmax (2, (int) plot.getWidth());
            for (int i = 0; i <= points; ++i)
            {
                const float x = (float) i / (float) points;
                const auto p = juce::Point<float> (plot.getX() + plot.getWidth() * x, yFor (along (waveAt (shape, whole + (double) x * 0.9999))));
                if (i == 0)
                    path.startNewSubPath (p);
                else
                    path.lineTo (p);
            }
            g.setColour (on && depth > 0.0f ? theme::text.withAlpha (0.85f) : theme::faint);
            g.strokePath (path, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            if (drawn)
            {
                g.setColour (theme::text.withAlpha (0.55f));
                for (int i = 0; i < guitarrero::lfo::numPoints; ++i)
                    g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ plot.getX() + plot.getWidth() * (float) i / guitarrero::lfo::numPoints,
                                                                                     yFor (along (drawnPoints[i])) }));
            }

            if (now >= 0.0f)
            {
                const auto x = plot.getX() + plot.getWidth() * (float) (cycles - whole);
                g.setColour (theme::warning);
                g.fillEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre ({ x, yFor (along (now)) }));
            }

            g.setFont (theme::font (12.0f));
            g.setColour (theme::dim);
            g.drawText ("end of each range", plot.withY (ranges.getY() - 15.0f).withHeight (14.0f).toNearestInt(), juce::Justification::bottomRight);
            g.drawText ("start of each range", plot.withY (ranges.getBottom() + 1.0f).withHeight (14.0f).toNearestInt(), juce::Justification::topRight);
            g.setColour (theme::text);
            auto detail = lfoDetail (host, blockId);
            if (depth < 0.995f)
                detail += ", heard at " + juce::String (juce::roundToInt (depth * 100.0f)) + "%";
            g.drawText (detail, bounds.reduced (16.0f, 4.0f).withHeight (16.0f), juce::Justification::topLeft);
        }

    private:
        void timerCallback() override
        {
            if (isShowing())
                repaint();
        }

        float value (const char* param) const { return host.value (guitarrero::makeKey (blockId, param)); }
        static std::string pointName (int i) { return "point" + std::to_string (i + 1); }
        void setPoint (int i, float v) { host.setValue (guitarrero::makeKey (blockId, pointName (i)), juce::jlimit (0.0f, 1.0f, v)); }
        juce::Rectangle<float> plotArea() const { return getLocalBounds().toFloat().reduced (0.5f).reduced (16.0f, 22.0f); }

        /// Sets the point under a place on the picture to the wave there, and those between
        /// it and the last one dragged over, so a quick stroke leaves no gaps.
        void drawAt (juce::Point<float> at)
        {
            const auto plot = plotArea();
            const float size = 2.0f * value ("size"), offset = 2.0f * value ("offset") - 1.0f;
            if (size < 0.01f || plot.getWidth() < 1.0f)
                return;
            const float lowest = juce::jmin (0.0f, offset), highest = juce::jmax (1.0f, offset + size);
            const float along = lowest + (highest - lowest) * (plot.getBottom() - at.y) / plot.getHeight();
            const float wave = (along - offset) / size;
            const int point = pointAt (plot, at.x);
            const int from = lastPoint < 0 ? point : lastPoint;
            const float fromWave = lastPoint < 0 ? wave : lastWave;
            const int steps = std::abs (point - from);
            for (int k = 0; k <= steps; ++k)
            {
                const int i = from + (point > from ? k : -k);
                setPoint (i, steps == 0 ? wave : fromWave + (wave - fromWave) * (float) k / (float) steps);
            }
            lastPoint = point;
            lastWave = juce::jlimit (0.0f, 1.0f, wave);
            repaint();
        }

        int lastPoint = -1;
        float lastWave = 0.0f;

        ToneHost& host;
        const std::string blockId;
    };
}

// --- the selected block's controls --------------------------------------------------

class ToneBuilder::Panel final : public juce::Component
{
public:
    Panel (ToneBuilder& ownerToUse, const guitarrero::BlockState& block) : owner (ownerToUse), blockId (block.id)
    {
        type = guitarrero::findBlockType (block.type);

        onButton.onClick = [this]
        {
            const auto key = guitarrero::makeKey (blockId, "on");
            owner.host.setValue (key, owner.host.value (key) > 0.5f ? 0.0f : 1.0f);
            owner.refresh();
        };
        addAndMakeVisible (onButton);

        removeButton.setButtonText ("Remove");
        removeButton.getProperties().set (buttonStyle::quiet, true);
        removeButton.onClick = [this]
        {
            const std::string id = blockId;
            auto& builder = owner;
            builder.select ({});        // destroys this panel
            builder.host.edit ([&id] (guitarrero::Tone& tone) { guitarrero::removeBlock (tone, id); });
            builder.refresh();
        };
        addAndMakeVisible (removeButton);

        doneButton.setButtonText ("Done");
        doneButton.onClick = [this] { owner.select ({}); };
        addAndMakeVisible (doneButton);

        viewButton.getProperties().set (buttonStyle::quiet, true);
        viewButton.onClick = [this]
        {
            showingScope = ! showingScope;
            resized();
        };
        addChildComponent (viewButton);

        if (type == nullptr)
            return;

        if (type->routes > 0)
        {
            // An LFO: a picture of it in place of what it does to the guitar, which is nothing,
            // and a way to choose what it moves besides each control's own menu.
            lfoView = std::make_unique<LfoView> (owner.host, blockId);
            lfoView->onDrawn = [this] { owner.refresh(); };
            display = lfoView.get();
            moveButton.setButtonText ("Move a control...");
            moveButton.onClick = [this] { chooseTargets(); };
            addAndMakeVisible (moveButton);
        }
        else
        {
            scope = std::make_unique<BlockScope> (owner.host, blockId, *type);
            display = scope.get();
        }
        addAndMakeVisible (*display);

        if (type->choiceName != nullptr)
        {
            choiceButton.onClick = [this] { chooseVariant(); };
            addAndMakeVisible (choiceButton);
        }

        for (const auto& spec : type->params)
        {
            auto* bar = bars.add (new ValueBar (spec.name));
            const std::string key = guitarrero::makeKey (blockId, spec.id);
            const auto reading = spec.text;
            if (type->faders)
            {
                // A fader is narrow: the reading goes without its unit.
                bar->setVertical (true);
                bar->format = [reading] (float v) { return juce::String (reading (v)).upToFirstOccurrenceOf (" ", false, false); };
            }
            else
            {
                bar->format = [reading] (float v) { return juce::String (reading (v)); };
            }
            bar->setSteps (spec.steps);
            bar->setDefaultValue (spec.defaultValue);
            // The range an LFO moves a control over is set on the control, not on the LFO.
            // A drawn wave's points are drawn on the LFO's picture.
            const bool drawing = type->routes > 0 && (juce::String (spec.id) == "drawn" || juce::String (spec.id).startsWith ("point"));
            hidden.push_back (routeOf (spec.id) >= 0 || startOf (spec.id) >= 0 || drawing ? 1 : 0);
            bar->onRangeChange = [this, key] (int end, float offset) { setRangeEnd (key, end, offset); };
            const bool isShape = type->routes > 0 && juce::String (spec.id) == "shape";
            if (isShape)
                bar->format = [this, reading] (float v)
                {
                    return owner.host.value (guitarrero::makeKey (blockId, "drawn")) > 0.5f ? juce::String ("Drawn") : juce::String (reading (v));
                };
            bar->onChange = [this, key, isShape] (float v)
            {
                owner.host.setValue (key, v);
                // Picking a shape leaves a drawn wave for it.
                if (isShape)
                    owner.host.setValue (guitarrero::makeKey (blockId, "drawn"), 0.0f);
            };
            bar->onMenu = [this, key, bar] { showControlMenu (key, *bar); };
            addAndMakeVisible (bar);
        }
        refresh();
    }

    const std::string& block() const noexcept { return blockId; }

    void refresh()
    {
        const bool on = owner.host.value (guitarrero::makeKey (blockId, "on")) > 0.5f;
        onButton.setToggleState (on, juce::dontSendNotification);
        onButton.setButtonText (on ? "On" : "Off");

        if (type == nullptr)
            return;

        if (const auto* tone = owner.host.tone())
            if (const auto* state = tone->findBlock (blockId))
                if (const auto* option = type->findChoice (state->choice))
                    choiceButton.setButtonText (text (option->name));

        const auto* tone = owner.host.tone();
        const auto* state = tone != nullptr ? tone->findBlock (blockId) : nullptr;
        const auto chain = owner.host.chain();
        bool reshown = false;

        for (int i = 0; i < bars.size(); ++i)
        {
            const auto& spec = type->params[(size_t) i];
            const std::string key = guitarrero::makeKey (blockId, spec.id);
            if (! bars[i]->isBeingDragged())
                bars[i]->setValue (owner.host.value (key));
            bars[i]->setDimmed (! on);
            bars[i]->setMarked (owner.host.isAutomated (key));

            // A free rate means nothing while the cycle is tied to a note length.
            if (type->routes > 0 && juce::String (spec.id) == "rate")
                bars[i]->setDimmed (! on || guitarrero::stepOf (owner.host.value (guitarrero::makeKey (blockId, "length")), guitarrero::lfo::numLengths) != 0);

            // Tags: the mod strip's control, an LFO moving it, and the macro knob the host automates it by.
            juce::String badge = tone != nullptr && tone->mod.control == key ? "MOD" : "";
            const bool moved = tone != nullptr && ! guitarrero::routesTo (*tone, key).empty();
            if (moved)
                badge += badge.isEmpty() ? "LFO" : " LFO";
            if (const int macro = owner.host.macroFor (key); macro >= 0)
                badge += (badge.isEmpty() ? "M" : " M") + juce::String (macro + 1);
            bars[i]->setBadge (badge);

            // And where the LFO has it now, while the tone plays, and the range it moves it over.
            bars[i]->setMovedTo (moved ? movedNow (key) : -1.0f);
            if (moved)
                showRange (*bars[i], *tone, key);
            else
                bars[i]->clearRange();
        }

        // An LFO names the controls it moves; each takes you to its block.
        if (type->routes > 0)
        {
            std::vector<std::string> targets;
            for (int route = 0; tone != nullptr && state != nullptr && route < type->routes; ++route)
                if (guitarrero::isRouteInUse (*tone, *state, route))
                    targets.push_back (state->targets[(size_t) route]);
            if (targets != shownTargets)
            {
                shownTargets = targets;
                targetButtons.clear();
                for (const auto& target : targets)
                {
                    auto* button = targetButtons.add (new juce::TextButton (controlName (*tone, target) + juce::String::fromUTF8 ("  \xe2\x80\xba")));
                    button->setTooltip ("Open the block to set the range the LFO moves it over");
                    std::string movedBlock, movedParam;
                    guitarrero::splitKey (target, movedBlock, movedParam);
                    button->onClick = [this, movedBlock] { owner.select (movedBlock); };
                    addAndMakeVisible (button);
                }
                reshown = true;
            }
        }

        if (reshown)
            resized();
        if (lfoView != nullptr)
            repaint();
    }

    void paint (juce::Graphics& g) override
    {
        if (type == nullptr)
        {
            g.setFont (theme::font (15.0f));
            g.setColour (theme::dim);
            g.drawText ("This block needs a newer version of Guitarrero. It is kept in the tone but not played.",
                        getLocalBounds().withTrimmedTop (48), juce::Justification::centredTop);
        }
        else if (type->routes > 0 && ! movesAnything())
        {
            g.setFont (theme::font (14.0f));
            g.setColour (theme::dim);
            g.drawFittedText ("It moves nothing yet. Tap Move a control, or hold any control of the tone and choose Move with an LFO.",
                              hintArea.reduced (8), juce::Justification::centredTop, 3);
        }
        else if (bars.isEmpty() && type->choiceName != nullptr)
        {
            g.setFont (theme::font (14.0f));
            g.setColour (theme::dim);
            g.drawText ("Choose the " + juce::String (type->choiceName).toLowerCase() + " above.",
                        getLocalBounds().withTrimmedTop (56), juce::Justification::centredTop);
        }
    }

    void resized() override
    {
        auto area = getLocalBounds();
        auto header = area.removeFromTop (38);
        area.removeFromTop (theme::gap + 2);

        // An LFO's row of the controls it moves.
        if (! targetButtons.isEmpty())
        {
            auto row = area.removeFromTop (34);
            area.removeFromTop (theme::gap);
            const int count = targetButtons.size();
            const int width = juce::jmin (240, (row.getWidth() - theme::gap * (count - 1)) / count);
            for (auto* button : targetButtons)
            {
                button->setBounds (row.removeFromLeft (width));
                row.removeFromLeft (theme::gap);
            }
        }
        juce::Array<ValueBar*> shown;
        for (int i = 0; i < bars.size(); ++i)
        {
            if (hidden[(size_t) i])
                bars[i]->setVisible (false);
            else
                shown.add (bars[i]);
        }
        const int count = shown.size();
        const int columns = count > 3 ? 2 : 1;
        const int rows = (count + columns - 1) / columns;

        // The picture of what the block is doing goes above the controls when they can spare the
        // height, beside them when the screen is low and wide, and otherwise takes their place
        // at the press of a button.
        bool above = false, beside = false, instead = false;
        int spare = 0;
        if (display != nullptr)
        {
            const int controls = count == 0 ? 0 : (type->faders ? juce::jmin (220, area.getHeight() * 3 / 5)
                                                                : rows * 42 + theme::gap * (rows - 1));
            spare = area.getHeight() - controls - (count == 0 ? 0 : theme::gap);
            above = spare >= 96;
            beside = ! above && area.getWidth() >= (type->faders ? 700 : 520) && area.getHeight() >= 60;
            instead = ! above && ! beside && area.getHeight() >= 60;
        }
        viewButton.setVisible (instead);
        viewButton.setButtonText (showingScope ? "Controls" : "Display");

        onButton.setBounds (header.removeFromLeft (64));
        header.removeFromLeft (theme::gap);
        doneButton.setBounds (header.removeFromRight (70));
        header.removeFromRight (theme::gap);
        removeButton.setBounds (header.removeFromRight (84));
        header.removeFromRight (theme::gap);
        if (instead)
        {
            viewButton.setBounds (header.removeFromLeft (juce::jmin (84, header.getWidth() / 2)));
            header.removeFromLeft (theme::gap);
        }
        if (choiceButton.isVisible())
            choiceButton.setBounds (header.withWidth (juce::jmin (header.getWidth(), 280)));
        if (moveButton.isVisible())
            moveButton.setBounds (header.withWidth (juce::jmin (header.getWidth(), 200)));

        const bool replaced = instead && showingScope;
        for (auto* bar : shown)
            bar->setVisible (! replaced);
        if (display != nullptr)
        {
            display->setVisible (above || beside || replaced);
            if (above)
            {
                display->setBounds (area.removeFromTop (juce::jmin (spare, 230)).withSizeKeepingCentre (juce::jmin (area.getWidth(), 760), juce::jmin (spare, 230)));
                area.removeFromTop (theme::gap);
            }
            else if (beside)
            {
                display->setBounds (area.removeFromLeft (area.getWidth() * 2 / 5));
                area.removeFromLeft (theme::gap);
            }
            else if (replaced)
            {
                display->setBounds (area);
                return;
            }
        }
        hintArea = area;
        if (count == 0)
            return;

        if (type->faders)
        {
            // Side by side like the faders of a graphic EQ, as tall as there is room for.
            const int gap = count > 6 ? 4 : theme::gap;
            const int width = juce::jmin (58, (area.getWidth() - gap * (count - 1)) / count);
            const int height = juce::jmin (area.getHeight(), 340);
            int x = area.getCentreX() - (width * count + gap * (count - 1)) / 2;
            for (auto* bar : shown)
            {
                bar->setBounds (x, area.getY(), width, height);
                x += width + gap;
            }
            return;
        }

        const int rowHeight = juce::jlimit (30, 48, (area.getHeight() - theme::gap * (rows - 1)) / rows);
        const int columnWidth = (area.getWidth() - theme::gap * (columns - 1)) / columns;
        for (int i = 0; i < count; ++i)
        {
            auto cell = juce::Rectangle<int> (area.getX() + (i % columns) * (columnWidth + theme::gap),
                                              area.getY() + (i / columns) * (rowHeight + theme::gap), columnWidth, rowHeight);
            if (columns == 1)
                cell = cell.withSizeKeepingCentre (juce::jmin (columnWidth, 560), rowHeight);
            shown[i]->setBounds (cell);
        }
        hintArea = area.withTrimmedTop (rows * (rowHeight + theme::gap));
    }

private:
    void chooseVariant()
    {
        juce::PopupMenu menu;
        const auto* tone = owner.host.tone();
        const auto* state = tone != nullptr ? tone->findBlock (blockId) : nullptr;
        juce::String group;
        for (int i = 0; i < (int) type->choices.size(); ++i)
        {
            const auto& option = type->choices[(size_t) i];
            if (! option.group.empty() && group != text (option.group))
            {
                group = text (option.group);
                menu.addSectionHeader (group);
            }
            menu.addItem (i + 1, text (option.name) + (option.description.empty() ? juce::String() : "   " + text (option.description)),
                          true, state != nullptr && state->choice == option.id);
        }

        juce::Component::SafePointer<Panel> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (choiceButton), [safe] (int result)
        {
            if (safe == nullptr || result <= 0)
                return;
            const std::string id = safe->blockId, choice = safe->type->choices[(size_t) result - 1].id;
            auto& builder = safe->owner;
            builder.host.edit ([&id, &choice] (guitarrero::Tone& tone)
            {
                if (auto* block = tone.findBlock (id))
                    block->choice = choice;
            });
            builder.refresh();
        });
    }

    void showControlMenu (const std::string& key, ValueBar& bar)
    {
        const auto* tone = owner.host.tone();
        if (tone == nullptr)
            return;
        const int macros = owner.host.numMacros();
        const bool mod = owner.host.supportsMod();

        // An LFO cannot move its own controls.
        const bool own = type != nullptr && type->routes > 0;
        const bool moved = ! guitarrero::routesTo (*tone, key).empty();

        juce::PopupMenu menu;
        const bool isMod = tone->mod.control == key;
        if (mod)
        {
            menu.addSectionHeader ("Mod strip and expression pedal");
            menu.addItem (1000, "Move this control", true, isMod);
        }
        menu.addSectionHeader ("LFO");
        menu.addItem (2001, "Move with an LFO", ! own, moved);
        if (moved)
        {
            menu.addItem (2002, "Swing both ways around the setting");
            menu.addItem (2003, "Turn the range round");
        }
        if (owner.host.canDrawInSong())
        {
            menu.addSectionHeader ("This song");
            menu.addItem (3001, "Draw in this song", true, owner.host.isAutomated (key));
        }
        if (macros > 0)
        {
            const int current = owner.host.macroFor (key);
            menu.addSectionHeader ("Macro knob for the host to automate");
            menu.addItem (1, "None", true, current < 0);
            for (int i = 0; i < macros; ++i)
                menu.addItem (i + 2, "Macro " + juce::String (i + 1), true, current == i);
        }

        juce::Component::SafePointer<Panel> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (bar), [safe, key, isMod, moved] (int result)
        {
            if (safe == nullptr || result <= 0)
                return;
            auto& builder = safe->owner;
            if (result == 1000)
                builder.host.setMod (isMod ? guitarrero::ModControl() : guitarrero::ModControl { key, 0.0f, 1.0f });
            else if (result == 2002 || result == 2003)
                builder.host.edit ([&key, result] (guitarrero::Tone& t)
                {
                    const auto routes = guitarrero::routesTo (t, key);
                    if (routes.empty())
                        return;
                    const auto ref = routes.front();
                    const auto* block = t.findBlock (ref.block);
                    if (block == nullptr)
                        return;
                    const auto end = [block] (const std::string& id)
                    {
                        const auto found = block->params.find (id);
                        return 2.0f * (found != block->params.end() ? found->second : 0.5f) - 1.0f;
                    };
                    const float from = end (guitarrero::routeStartId (ref.route)), to = end (guitarrero::routeAmountId (ref.route));
                    // Both ways: as far below the setting as above it, as far as the range reaches now.
                    const float reach = juce::jmax (std::abs (from), std::abs (to));
                    if (result == 2002)
                        guitarrero::setRouteRange (t, ref, to < from ? reach : -reach, to < from ? -reach : reach);
                    else
                        guitarrero::setRouteRange (t, ref, to, from);
                });
            else if (result == 3001)
            {
                builder.host.drawInSong (key);
                return;
            }
            else if (result == 2001)
                builder.host.edit ([&key, moved] (guitarrero::Tone& t)
                {
                    if (moved)
                        guitarrero::stopMoving (t, key);
                    else
                        guitarrero::moveWithLfo (t, key);
                });
            else
                builder.host.assignMacro (key, result - 2);
            builder.refresh();
        });
    }

    /// The route of an LFO that one of its controls sets the end of the range of, or -1.
    int routeOf (const std::string& paramId) const
    {
        for (int route = 0; type != nullptr && route < type->routes; ++route)
            if (paramId == guitarrero::routeAmountId (route))
                return route;
        return -1;
    }

    /// The route of an LFO that one of its controls sets the start of the range of, or -1.
    int startOf (const std::string& paramId) const
    {
        for (int route = 0; type != nullptr && route < type->routes; ++route)
            if (paramId == guitarrero::routeStartId (route))
                return route;
        return -1;
    }

    /// Where the chain has a control right now, LFOs and all; -1 when it is not being moved.
    float movedNow (const std::string& key) const
    {
        const auto chain = owner.host.chain();
        int block = 0, param = 0;
        if (chain == nullptr || ! chain->resolve (key, block, param) || ! chain->isMoved (block, param))
            return -1.0f;
        return juce::jlimit (0.0f, 1.0f, chain->getParam (block, param) + chain->offset (block, param));
    }

    /// The route a moved control's range belongs to: the first that moves it.
    guitarrero::RouteRef rangeRoute (const std::string& key) const
    {
        const auto* tone = owner.host.tone();
        if (tone == nullptr)
            return {};
        const auto routes = guitarrero::routesTo (*tone, key);
        return routes.empty() ? guitarrero::RouteRef() : routes.front();
    }

    /// Shows on a moved control's bar the range the LFO moves it over, in its own units while it is set.
    void showRange (ValueBar& bar, const guitarrero::Tone& tone, const std::string& key)
    {
        const auto route = rangeRoute (key);
        std::string movedBlock, movedParam;
        const auto* moved = guitarrero::splitKey (key, movedBlock, movedParam) ? tone.findBlock (movedBlock) : nullptr;
        const auto* movedType = moved != nullptr ? guitarrero::findBlockType (moved->type) : nullptr;
        const int param = movedType != nullptr ? movedType->findParam (movedParam) : -1;
        if (! route.isSet() || param < 0)
        {
            bar.clearRange();
            return;
        }
        const auto reading = movedType->params[(size_t) param].text;
        bar.rangeFormat = [reading] (float from, float to)
        {
            const auto at = [&reading] (float v) { return juce::String (reading (juce::jlimit (0.0f, 1.0f, v))); };
            return at (from) + juce::String::fromUTF8 (" \xe2\x86\x92 ") + at (to);
        };
        const auto end = [this, &route] (const std::string& id) { return 2.0f * owner.host.value (guitarrero::makeKey (route.block, id)) - 1.0f; };
        bar.setRange ({ end (guitarrero::routeStartId (route.route)), end (guitarrero::routeAmountId (route.route)) });
    }

    /// Moves one end of the range an LFO moves a control over.
    void setRangeEnd (const std::string& key, int end, float offset)
    {
        const auto route = rangeRoute (key);
        if (! route.isSet())
            return;
        const auto id = end == 0 ? guitarrero::routeStartId (route.route) : guitarrero::routeAmountId (route.route);
        owner.host.setValue (guitarrero::makeKey (route.block, id), juce::jlimit (0.0f, 1.0f, 0.5f + 0.5f * offset));
    }

    bool movesAnything() const
    {
        const auto* tone = owner.host.tone();
        const auto* state = tone != nullptr ? tone->findBlock (blockId) : nullptr;
        for (int route = 0; state != nullptr && route < type->routes; ++route)
            if (guitarrero::isRouteInUse (*tone, *state, route))
                return true;
        return false;
    }

    /// Every control of the other blocks, by block, those this LFO moves ticked: choosing one
    /// starts or stops it moving.
    void chooseTargets()
    {
        const auto* tone = owner.host.tone();
        const auto* state = tone != nullptr ? tone->findBlock (blockId) : nullptr;
        if (state == nullptr)
            return;

        std::vector<int> movedRoute;
        std::vector<std::string> keys;
        int free = 0;
        for (int route = 0; route < type->routes; ++route)
            free += guitarrero::isRouteInUse (*tone, *state, route) ? 0 : 1;

        juce::PopupMenu menu;
        if (free == 0)
            menu.addSectionHeader ("All " + juce::String (type->routes) + " are in use: untick one, or add another LFO");
        for (const auto& block : tone->chain)
        {
            const auto* blockType = guitarrero::findBlockType (block.type);
            if (blockType == nullptr || blockType->params.empty() || block.id == blockId)
                continue;
            juce::PopupMenu controls;
            for (const auto& spec : blockType->params)
            {
                keys.push_back (guitarrero::makeKey (block.id, spec.id));
                int route = -1;
                for (int r = 0; r < (int) state->targets.size(); ++r)
                    if (state->targets[(size_t) r] == keys.back() && guitarrero::isRouteInUse (*tone, *state, r))
                        route = r;
                movedRoute.push_back (route);
                controls.addItem ((int) keys.size(), spec.name, route >= 0 || free > 0, route >= 0);
            }
            menu.addSubMenu (blockName (block, *blockType), controls);
        }

        juce::Component::SafePointer<Panel> safe (this);
        const std::string mover = blockId;
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (moveButton), [safe, keys, movedRoute, mover] (int result)
        {
            if (safe == nullptr || result <= 0)
                return;
            const std::string key = keys[(size_t) result - 1];
            const int route = movedRoute[(size_t) result - 1];
            safe->owner.host.edit ([&] (guitarrero::Tone& t)
            {
                if (route >= 0)
                    guitarrero::clearRoute (t, { mover, route });
                else
                    guitarrero::addRoute (t, mover, key);
            });
            safe->owner.refresh();
        });
    }

    ToneBuilder& owner;
    const std::string blockId;
    const guitarrero::BlockType* type = nullptr;
    juce::TextButton onButton, choiceButton, removeButton, doneButton, viewButton, moveButton;
    bool showingScope = false;      // where there is room for the controls or the display but not both
    juce::OwnedArray<ValueBar> bars;
    std::vector<char> hidden;       // per bar: an LFO's ends of its ranges, set on the controls they move
    juce::OwnedArray<juce::TextButton> targetButtons;     // an LFO's: the controls it moves
    std::vector<std::string> shownTargets;
    std::unique_ptr<BlockScope> scope;
    std::unique_ptr<LfoView> lfoView;
    juce::Component* display = nullptr;     // whichever of the two the block has
    juce::Rectangle<int> hintArea;
};

// --- the builder ----------------------------------------------------------------------

ToneBuilder::ToneBuilder (ToneHost& hostToUse) : host (hostToUse)
{
    for (const auto* type : guitarrero::blockCatalogue())
        if (! type->retired)
            chips.push_back ({ type, {} });

    modButton.getProperties().set (buttonStyle::quiet, true);
    modButton.onClick = [this] { chooseMod(); };
    addChildComponent (modButton);
    refresh();
    startTimerHz (30);
}

ToneBuilder::~ToneBuilder()
{
    stopTimer();
}

void ToneBuilder::timerCallback()
{
    if (! isShowing() || dragging)
        return;

    // The tone may have been swapped or edited from outside; automation moves the controls.
    const auto* tone = host.tone();
    juce::String shape;
    if (tone != nullptr)
        shape = shapeOf (*tone);
    if (shape != shownShape)
        refresh();
    else if (panel != nullptr)
        panel->refresh();
}

void ToneBuilder::refresh()
{
    const auto* tone = host.tone();
    tiles.clear();
    shownShape.clear();

    if (tone != nullptr)
    {
        for (const auto& block : tone->chain)
        {
            Tile tile;
            tile.blockId = block.id;
            tile.on = host.value (guitarrero::makeKey (block.id, "on")) > 0.5f;
            if (const auto* type = guitarrero::findBlockType (block.type))
            {
                tile.name = type->name;
                if (const auto* option = type->findChoice (block.choice))
                    tile.detail = text (option->name);
            }
            else
            {
                tile.name = "?";
                tile.detail = text (block.type);
            }
            if (const auto* type = guitarrero::findBlockType (block.type); type != nullptr && type->routes > 0)
                tile.detail = lfoDetail (host, block.id);
            tiles.push_back (std::move (tile));
        }
        shownShape = shapeOf (*tone);
    }

    // The selected block may be gone, or be another block with the same id.
    const auto* state = tone != nullptr && ! selected.empty() ? tone->findBlock (selected) : nullptr;
    if (state == nullptr)
    {
        selected.clear();
        panel.reset();
    }
    else if (panel == nullptr || panel->block() != selected)
    {
        panel = std::make_unique<Panel> (*this, *state);
        addAndMakeVisible (*panel);
    }
    else
    {
        panel->refresh();
    }

    modButton.setButtonText (describeMod());
    layout();
    repaint();
}

juce::String ToneBuilder::shapeOf (const guitarrero::Tone& tone) const
{
    // What the tiles show: the blocks, whether each is on, and what each LFO is and moves.
    juce::String shape = text (tone.id) + "/";
    for (const auto& block : tone.chain)
    {
        shape += text (block.id + ":" + block.type + ":" + block.choice + (host.value (guitarrero::makeKey (block.id, "on")) > 0.5f ? "+" : "-"));
        if (const auto* type = guitarrero::findBlockType (block.type); type != nullptr && type->routes > 0)
        {
            shape += lfoDetail (host, block.id);
            for (const auto& target : block.targets)
                shape += ">" + text (target);
        }
        shape += "|";
    }
    return shape;
}

juce::String ToneBuilder::describeMod() const
{
    const auto* tone = host.tone();
    if (tone == nullptr || ! tone->mod.isSet())
        return "Mod strip: nothing yet";

    std::string blockId, paramId;
    const auto* block = guitarrero::splitKey (tone->mod.control, blockId, paramId) ? tone->findBlock (blockId) : nullptr;
    const auto* type = block != nullptr ? guitarrero::findBlockType (block->type) : nullptr;
    const int param = type != nullptr ? type->findParam (paramId) : -1;
    if (param < 0)
        return "Mod strip: its control is gone";

    const auto& spec = type->params[(size_t) param];
    return "Mod strip: " + juce::String (type->name) + " " + spec.name + ", " + juce::String (spec.text (tone->mod.from))
           + " to " + juce::String (spec.text (tone->mod.to));
}

void ToneBuilder::chooseMod()
{
    const auto* tone = host.tone();
    if (tone == nullptr)
        return;

    // Every control of every block, by block; then how far the strip moves the chosen one.
    juce::PopupMenu menu;
    std::vector<std::string> keys;
    menu.addItem (1, "Nothing", true, ! tone->mod.isSet());
    menu.addSeparator();
    for (const auto& block : tone->chain)
    {
        const auto* type = guitarrero::findBlockType (block.type);
        if (type == nullptr || type->params.empty())
            continue;
        juce::PopupMenu controls;
        for (const auto& spec : type->params)
        {
            keys.push_back (guitarrero::makeKey (block.id, spec.id));
            controls.addItem (100 + (int) keys.size() - 1, spec.name, true, tone->mod.control == keys.back());
        }
        menu.addSubMenu (block.id == block.type ? juce::String (type->name) : juce::String (type->name) + " (" + text (block.id) + ")", controls);
    }
    if (tone->mod.isSet())
    {
        menu.addSeparator();
        menu.addSectionHeader ("How far the strip moves it");
        menu.addItem (2, "The whole range");
        menu.addItem (3, "Bottom of the strip: where the control is now");
        menu.addItem (4, "Top of the strip: where the control is now");
        menu.addItem (5, "Swap top and bottom");
    }

    juce::Component::SafePointer<ToneBuilder> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (modButton), [safe, keys] (int result)
    {
        if (safe == nullptr || result <= 0 || safe->host.tone() == nullptr)
            return;
        guitarrero::ModControl mod = safe->host.tone()->mod;
        const float now = safe->host.value (mod.control);
        if (result == 1)        mod = {};
        else if (result == 2)   { mod.from = 0.0f; mod.to = 1.0f; }
        else if (result == 3)   mod.from = now;
        else if (result == 4)   mod.to = now;
        else if (result == 5)   std::swap (mod.from, mod.to);
        else if (result >= 100) mod = { keys[(size_t) result - 100], 0.0f, 1.0f };
        safe->host.setMod (mod);
        safe->refresh();
    });
}

void ToneBuilder::select (const std::string& blockId)
{
    selected = blockId;
    panel.reset();
    refresh();
}

void ToneBuilder::layout()
{
    auto area = getLocalBounds().toFloat();
    if (area.isEmpty())
        return;

    const bool editing = panel != nullptr;

    // With a block selected the chain is a strip along the top; otherwise it has the room to itself.
    if (editing)
    {
        chainArea = area.removeFromTop (juce::jmin (64.0f, area.getHeight() * 0.3f));
        area.removeFromTop (10.0f);
        paletteArea = {};
        panel->setBounds (area.toNearestInt());
    }
    else
    {
        const float paletteHeight = juce::jmin (104.0f, area.getHeight() * 0.38f);
        paletteArea = area.removeFromBottom (paletteHeight);
        area.removeFromBottom (8.0f);
        chainArea = area;
    }

    // Tiles along the signal path, as large as fits. A long chain seen from
    // above folds onto a second row rather than shrinking its tiles to nothing.
    const int count = (int) tiles.size();
    const float gap = editing ? 6.0f : 14.0f;
    const float inset = 18.0f;      // room for the input and output marks
    numRows = 1;
    if (count > 0)
    {
        const float available = chainArea.getWidth() - 2.0f * inset;
        const float widest = editing ? 92.0f : 120.0f;
        if (! editing && (available - gap * (float) (count - 1)) / (float) count < 70.0f && chainArea.getHeight() >= 150.0f)
            numRows = 2;

        const int perRow = (count + numRows - 1) / numRows;
        const float rowGap = 18.0f;
        const float width = juce::jmin (widest, (available - gap * (float) (perRow - 1)) / (float) perRow);
        const float rowHeight = (chainArea.getHeight() - rowGap * (float) (numRows - 1)) / (float) numRows;
        const float height = juce::jmin (rowHeight, editing ? 64.0f : juce::jmin (110.0f, width * 1.05f));
        const float totalHeight = height * (float) numRows + rowGap * (float) (numRows - 1);
        const float top = chainArea.getCentreY() - totalHeight * 0.5f;

        for (int i = 0; i < count; ++i)
        {
            const int row = i / perRow;
            const int inRow = juce::jmin (perRow, count - row * perRow);
            const float total = width * (float) inRow + gap * (float) (inRow - 1);
            const float x = chainArea.getCentreX() - total * 0.5f + (float) (i - row * perRow) * (width + gap);
            tiles[(size_t) i].row = row;
            tiles[(size_t) i].bounds = { x, top + (float) row * (height + rowGap), width, height };
        }
    }

    // The palette: every kind of block, in rows.
    if (! paletteArea.isEmpty())
    {
        auto palette = paletteArea.withTrimmedTop (32.0f);
        const int perRow = palette.getWidth() < 620.0f ? (int) std::ceil ((float) chips.size() / 2.0f) : (int) chips.size();
        const int rows = ((int) chips.size() + perRow - 1) / perRow;
        const float chipGap = 6.0f;
        const float chipHeight = juce::jmin (36.0f, (palette.getHeight() - chipGap * (float) (rows - 1)) / (float) rows);
        const float chipWidth = (palette.getWidth() - chipGap * (float) (perRow - 1)) / (float) perRow;
        for (int i = 0; i < (int) chips.size(); ++i)
            chips[(size_t) i].bounds = { palette.getX() + (float) (i % perRow) * (chipWidth + chipGap),
                                         palette.getY() + (float) (i / perRow) * (chipHeight + chipGap), chipWidth, chipHeight };
    }
    else
    {
        for (auto& chip : chips)
            chip.bounds = {};
    }

    // What the mod strip moves, shown and set beside the palette's caption.
    const bool showMod = ! paletteArea.isEmpty() && host.supportsMod() && host.tone() != nullptr;
    modButton.setVisible (showMod);
    if (showMod)
        modButton.setBounds (paletteArea.withHeight (28.0f).removeFromRight (juce::jmin (330.0f, paletteArea.getWidth() * 0.62f)).toNearestInt());
}

void ToneBuilder::resized()
{
    layout();
}

int ToneBuilder::tileAt (juce::Point<float> point) const
{
    for (int i = 0; i < (int) tiles.size(); ++i)
        if (tiles[(size_t) i].bounds.expanded (3.0f).contains (point))
            return i;
    return -1;
}

int ToneBuilder::chipAt (juce::Point<float> point) const
{
    for (int i = 0; i < (int) chips.size(); ++i)
        if (chips[(size_t) i].bounds.contains (point))
            return i;
    return -1;
}

int ToneBuilder::rowAt (float y) const
{
    int best = 0;
    float nearest = 1.0e9f;
    for (const auto& tile : tiles)
    {
        const float distance = std::abs (tile.bounds.getCentreY() - y);
        if (distance < nearest)
        {
            nearest = distance;
            best = tile.row;
        }
    }
    return best;
}

int ToneBuilder::insertionIndexAt (juce::Point<float> point) const
{
    // Counted among the tiles that stay put, so the result is where the block lands once the dragged one is lifted out.
    const int row = rowAt (point.y);
    int index = 0;
    for (int i = 0; i < (int) tiles.size(); ++i)
    {
        if (i == draggedTile)
            continue;
        const auto& tile = tiles[(size_t) i];
        if (tile.row < row || (tile.row == row && tile.bounds.getCentreX() < point.x))
            ++index;
    }
    return index;
}

bool ToneBuilder::isOffChain (juce::Point<float> point) const
{
    if (tiles.empty())
        return ! chainArea.contains (point);
    const auto band = tiles.front().bounds.getUnion (tiles.back().bounds).withX (chainArea.getX()).withWidth (chainArea.getWidth());
    return point.y < band.getY() - removeDistance || point.y > band.getBottom() + removeDistance;
}

void ToneBuilder::mouseDown (const juce::MouseEvent& e)
{
    if (host.tone() == nullptr)
        return;
    dragging = false;
    dragPosition = e.position;
    draggedTile = tileAt (e.position);
    const int chip = draggedTile < 0 ? chipAt (e.position) : -1;
    draggedType = chip >= 0 ? chips[(size_t) chip].type : nullptr;
}

void ToneBuilder::mouseDrag (const juce::MouseEvent& e)
{
    if (draggedTile < 0 && draggedType == nullptr)
        return;
    if (! dragging && e.getDistanceFromDragStart() < (int) dragThreshold)
        return;
    dragging = true;
    dragPosition = e.position;
    repaint();
}

void ToneBuilder::mouseUp (const juce::MouseEvent& e)
{
    const int tile = draggedTile;
    const auto* type = draggedType;
    const bool wasDragging = dragging;
    const int target = insertionIndexAt (e.position);
    const bool offChain = isOffChain (e.position);
    draggedTile = -1;
    draggedType = nullptr;
    dragging = false;

    if (tile >= 0 && tile < (int) tiles.size())
    {
        const std::string id = tiles[(size_t) tile].blockId;
        if (! wasDragging)
        {
            select (selected == id ? std::string() : id);       // a tap opens the block, or closes it again
            return;
        }

        if (offChain)
        {
            if (selected == id)
                select ({});
            host.edit ([&id] (guitarrero::Tone& tone) { guitarrero::removeBlock (tone, id); });
        }
        else if (target != tile)
        {
            host.edit ([&id, target] (guitarrero::Tone& tone)
            {
                const auto from = std::find_if (tone.chain.begin(), tone.chain.end(), [&id] (const guitarrero::BlockState& b) { return b.id == id; });
                if (from == tone.chain.end())
                    return;
                const guitarrero::BlockState moved = *from;
                tone.chain.erase (from);
                tone.chain.insert (tone.chain.begin() + juce::jlimit (0, (int) tone.chain.size(), target), moved);
            });
        }
        refresh();
        return;
    }

    if (type != nullptr)
    {
        // Dropped on the chain it lands where it was dropped; a tap puts it at the end.
        if (wasDragging && offChain)
        {
            repaint();
            return;
        }
        const int index = wasDragging ? target : (int) tiles.size();
        host.edit ([type, index] (guitarrero::Tone& tone)
        {
            tone.chain.insert (tone.chain.begin() + juce::jlimit (0, (int) tone.chain.size(), index), guitarrero::makeBlock (*type, tone));
        });
        refresh();
        return;
    }

    if (! selected.empty() && panel != nullptr && ! panel->getBounds().contains (e.getPosition()))
        select ({});
}

void ToneBuilder::drawTile (juce::Graphics& g, juce::Rectangle<float> bounds, const juce::String& name, const juce::String& detail,
                            bool on, bool isSelected, float alpha) const
{
    const float radius = juce::jmin (theme::corner + 2.0f, bounds.getHeight() * 0.25f);
    const auto fill = isSelected ? theme::active : (on ? theme::raised : theme::background);
    g.setColour (fill.withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (bounds, radius);
    if (! isSelected)
    {
        g.setColour ((on ? theme::faint : theme::line).withMultipliedAlpha (alpha));
        g.drawRoundedRectangle (bounds.reduced (0.5f), radius, 1.0f);
    }

    const auto ink = (isSelected ? theme::textOn (theme::active) : (on ? theme::text : theme::faint)).withMultipliedAlpha (alpha);
    const auto inner = bounds.reduced (5.0f, 4.0f);
    const bool roomForDetail = detail.isNotEmpty() && bounds.getHeight() >= 44.0f && bounds.getWidth() >= 52.0f;
    const float nameHeight = juce::jlimit (11.0f, 17.0f, bounds.getWidth() * 0.19f);

    g.setColour (ink);
    g.setFont (theme::font (nameHeight, true));
    if (roomForDetail)
    {
        g.drawFittedText (name, inner.withTrimmedBottom (inner.getHeight() * 0.48f).toNearestInt(), juce::Justification::centredBottom, 1, 0.75f);
        g.setColour (ink.withMultipliedAlpha (0.7f));
        g.setFont (theme::font (juce::jmax (9.5f, nameHeight * 0.72f)));
        g.drawFittedText (detail, inner.withTrimmedTop (inner.getHeight() * 0.54f).toNearestInt(), juce::Justification::centredTop, 2, 0.75f);
    }
    else
    {
        g.drawFittedText (name, inner.toNearestInt(), juce::Justification::centred, 1, 0.7f);
    }
}

void ToneBuilder::paint (juce::Graphics& g)
{
    if (host.tone() == nullptr)
    {
        g.setFont (theme::font (15.0f));
        g.setColour (theme::dim);
        g.drawText ("No tone here yet. Choose one for this slot in Mix.", getLocalBounds(), juce::Justification::centred);
        return;
    }

    const bool removing = dragging && draggedTile >= 0 && isOffChain (dragPosition);
    const bool inserting = dragging && ! isOffChain (dragPosition);

    // The signal path, from the guitar at the left of the first row to the output at the right of the last.
    const float left = chainArea.getX() + 4.0f, right = chainArea.getRight() - 4.0f;
    for (int row = 0; row < numRows; ++row)
    {
        float y = chainArea.getCentreY();
        for (const auto& tile : tiles)
            if (tile.row == row)
                y = tile.bounds.getCentreY();

        g.setColour (theme::line);
        g.fillRect (juce::Rectangle<float> (left, y - 1.0f, right - left, 2.0f));
        g.setColour (theme::dim);
        if (row == 0)
            g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ left, y }));
        if (row == numRows - 1)
            g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ right, y }));

        // A row that carries on below ends in an arrow, and the next one starts with one.
        g.setFont (theme::font (13.0f, true));
        if (row < numRows - 1)
            g.drawText (">", juce::Rectangle<float> (16.0f, 16.0f).withCentre ({ right - 2.0f, y - 12.0f }).toNearestInt(), juce::Justification::centred);
        if (row > 0)
            g.drawText (">", juce::Rectangle<float> (16.0f, 16.0f).withCentre ({ left + 2.0f, y - 12.0f }).toNearestInt(), juce::Justification::centred);
    }

    for (int i = 0; i < (int) tiles.size(); ++i)
    {
        const auto& tile = tiles[(size_t) i];
        const bool lifted = dragging && i == draggedTile;
        // Cover the path behind the tile so that an "off" tile reads as a gap in the line.
        g.setColour (theme::background);
        g.fillRoundedRectangle (tile.bounds, juce::jmin (theme::corner + 2.0f, tile.bounds.getHeight() * 0.25f));
        drawTile (g, tile.bounds, tile.name, tile.detail, tile.on, tile.blockId == selected, lifted ? 0.25f : 1.0f);
    }

    if (tiles.empty() && ! dragging)
    {
        g.setFont (theme::font (15.0f));
        g.setColour (theme::dim);
        g.drawText ("An empty chain: the guitar goes straight through.", chainArea.toNearestInt(), juce::Justification::centred);
    }

    // Where a dragged block would land.
    if (inserting)
    {
        // The tiles of the row under the finger, without the one being dragged.
        const int row = rowAt (dragPosition.y);
        std::vector<const Tile*> staying;
        for (int i = 0; i < (int) tiles.size(); ++i)
            if (i != draggedTile && tiles[(size_t) i].row == row)
                staying.push_back (&tiles[(size_t) i]);

        float x = chainArea.getCentreX();
        float top = chainArea.getCentreY() - 30.0f, bottom = chainArea.getCentreY() + 30.0f;
        if (! staying.empty())
        {
            top = staying.front()->bounds.getY();
            bottom = staying.front()->bounds.getBottom();
            int before = 0;
            for (const auto* tile : staying)
                if (tile->bounds.getCentreX() < dragPosition.x)
                    ++before;
            if (before <= 0)
                x = staying.front()->bounds.getX() - 6.0f;
            else if (before >= (int) staying.size())
                x = staying.back()->bounds.getRight() + 6.0f;
            else
                x = 0.5f * (staying[(size_t) before - 1]->bounds.getRight() + staying[(size_t) before]->bounds.getX());
        }
        g.setColour (theme::active);
        g.fillRoundedRectangle (juce::Rectangle<float> (x - 2.0f, top, 4.0f, bottom - top), 2.0f);
    }

    // The palette.
    if (! paletteArea.isEmpty())
    {
        g.setFont (theme::font (12.0f, true));
        g.setColour (theme::dim);
        g.drawText (modButton.isVisible() ? "DRAG A BLOCK UP TO ADD IT" : "DRAG A BLOCK UP TO ADD IT, DRAG ONE OFF THE CHAIN TO REMOVE IT",
                    paletteArea.withHeight (28.0f).toNearestInt(), juce::Justification::centredLeft);
        for (const auto& chip : chips)
        {
            g.setColour (theme::surface);
            g.fillRoundedRectangle (chip.bounds, theme::corner);
            g.setColour (theme::text);
            g.setFont (theme::font (juce::jlimit (11.0f, 14.0f, chip.bounds.getWidth() * 0.17f), true));
            g.drawFittedText (chip.type->name, chip.bounds.reduced (4.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.75f);
        }
    }

    // The block under the finger.
    if (dragging)
    {
        juce::String name, detail;
        juce::Rectangle<float> size (84.0f, 60.0f);
        if (draggedTile >= 0 && draggedTile < (int) tiles.size())
        {
            name = tiles[(size_t) draggedTile].name;
            detail = tiles[(size_t) draggedTile].detail;
            size = tiles[(size_t) draggedTile].bounds;
        }
        else if (draggedType != nullptr)
        {
            name = draggedType->name;
        }
        const auto bounds = size.withCentre (dragPosition);
        drawTile (g, bounds, name, detail, true, true, removing ? 0.5f : 0.92f);

        if (removing)
        {
            g.setColour (theme::record);
            g.drawRoundedRectangle (bounds.reduced (0.5f), theme::corner + 2.0f, 2.0f);
            g.setFont (theme::font (13.0f, true));
            g.drawText ("Release to remove", bounds.translated (0.0f, bounds.getHeight() * 0.5f + 12.0f).withHeight (18.0f).expanded (60.0f, 0.0f).toNearestInt(),
                        juce::Justification::centred);
        }
    }
}
