#include "MixScreen.h"


using guitarrero::ToneRack;

namespace
{
    const char* const slotLetters[] = { "A", "B", "C", "D" };

    // Faders run from silence through unity in the middle to +12 dB, like the volume control.
    float faderToGain (float position) { return 4.0f * position * position; }
    float gainToFader (float gain)     { return std::sqrt (juce::jmax (0.0f, gain) / 4.0f); }

    juce::String faderText (float position)
    {
        return juce::String (guitarrero::findBlockType ("volume")->params.front().text (position));
    }

    // The colours a fader can be given. The first eight are the ones the import
    // gives stems by name (tools/guitarrero_prep/core.py).
    struct NamedColour { const char* name; std::uint32_t rgb; };
    const NamedColour palette[] = {
        { "Blue", 0x2f6fe6 }, { "Cyan", 0x00e0d6 }, { "Yellow", 0xf0d000 }, { "Light blue", 0x7ab8ff },
        { "Magenta", 0xe63cc8 }, { "White", 0xf2f2f2 }, { "Dark cyan", 0x008a96 }, { "Red", 0xe0352b },
        { "Green", 0x3aa655 }, { "Orange", 0xe6801f }, { "Purple", 0x9b4fc4 }, { "Grey", 0x7a8b99 },
    };

    constexpr std::uint32_t guitarColour = 0xe0352b;      // the tones and their group, until the player says otherwise
    constexpr std::uint32_t backingColour = 0x7a8b99;     // the backing's group, until the player says otherwise

    juce::Colour stripColour (std::uint32_t rgb)
    {
        return rgb == guitarrero::noColour ? theme::faint : theme::sectionColour (rgb);
    }

    // How far up its travel a fader sits at a level in dB, for the scale beside it.
    float positionOfDb (float db) { return gainToFader (juce::Decibels::decibelsToGain (db)); }

    constexpr int plateHeight = 36, readingHeight = 18, buttonHeight = 34, capHeight = 18;
}

// --- MixerStrip ----------------------------------------------------------------

MixerStrip::MixerStrip()
{
    button.onClick = [this] { if (onButton) onButton(); };
    addChildComponent (button);
}

void MixerStrip::setName (const juce::String& newName)
{
    if (title != newName)
    {
        title = newName;
        repaint();
    }
}

void MixerStrip::setTint (juce::Colour newColour)
{
    if (colour != newColour)
    {
        colour = newColour;
        repaint();
    }
}

void MixerStrip::setDimmed (bool shouldDim)
{
    if (dimmed != shouldDim)
    {
        dimmed = shouldDim;
        repaint();
    }
}

void MixerStrip::setValue (float newValue)
{
    newValue = juce::jlimit (0.0f, 1.0f, newValue);
    if (std::abs (newValue - value) < 1.0e-5f)
        return;
    value = newValue;
    repaint();
}

void MixerStrip::setButton (const juce::String& text, bool on)
{
    button.setButtonText (text);
    button.setToggleState (on, juce::dontSendNotification);
    button.setVisible (true);
}

juce::Rectangle<int> MixerStrip::plateArea() const
{
    return getLocalBounds().removeFromTop (plateHeight);
}

juce::Rectangle<float> MixerStrip::travel() const
{
    // Where the middle of the cap can be: between the name plate and the reading.
    return getLocalBounds().toFloat()
                           .withTrimmedTop ((float) plateHeight + 8.0f + capHeight * 0.5f)
                           .withTrimmedBottom ((float) (buttonHeight + 6 + readingHeight) + 4.0f + capHeight * 0.5f);
}

void MixerStrip::resized()
{
    button.setBounds (getLocalBounds().removeFromBottom (buttonHeight).reduced (2, 0));
}

void MixerStrip::paint (juce::Graphics& g)
{
    const auto shown = dimmed ? colour.interpolatedWith (theme::surface, 0.72f) : colour;

    // The name plate
    const auto plate = plateArea().toFloat().reduced (2.0f, 0.5f);
    g.setColour (shown);
    g.fillRoundedRectangle (plate, 6.0f);
    g.setColour (dimmed ? theme::dim : theme::textOn (shown));
    g.setFont (theme::font (11.5f, true));
    g.drawFittedText (title, plate.toNearestInt().reduced (3, 1), juce::Justification::centred, 2, 0.85f);

    // The slot the fader runs in, with a scale beside it and a longer mark at unity
    const auto run = travel();
    const float centre = run.getCentreX();
    const auto yFor = [&run] (float v) { return run.getBottom() - run.getHeight() * v; };

    for (const float db : { 12.0f, 6.0f, 0.0f, -6.0f, -12.0f, -24.0f, -48.0f })
    {
        const float y = yFor (positionOfDb (db));
        const float reach = db == 0.0f ? 15.0f : 10.0f;
        g.setColour (db == 0.0f ? theme::dim : theme::line);
        g.fillRect (juce::Rectangle<float> (centre - reach, y - 0.5f, reach * 2.0f, 1.0f));
    }

    const auto slot = juce::Rectangle<float> (centre - 3.0f, run.getY(), 6.0f, run.getHeight());
    g.setColour (theme::raised);
    g.fillRoundedRectangle (slot.expanded (0.0f, 3.0f), 3.0f);

    const float at = yFor (value);
    g.setColour (shown.withAlpha (dimmed ? 0.6f : 1.0f));
    g.fillRoundedRectangle (slot.withTop (at).expanded (0.0f, 3.0f).withTop (at), 3.0f);

    // The cap
    const float capWidth = juce::jlimit (20.0f, 40.0f, (float) getWidth() - 16.0f);
    const auto cap = juce::Rectangle<float> (capWidth, (float) capHeight).withCentre ({ centre, at });
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.fillRoundedRectangle (cap.translated (0.0f, 1.5f), 4.0f);
    g.setColour (dimmed ? theme::dim : (dragging ? theme::active.brighter (0.2f) : theme::active));
    g.fillRoundedRectangle (cap, 4.0f);
    g.setColour (dimmed ? theme::faint : theme::background);
    g.fillRect (juce::Rectangle<float> (cap.getX() + 4.0f, at - 0.75f, cap.getWidth() - 8.0f, 1.5f));

    // The reading
    const auto reading = getLocalBounds().withTrimmedBottom (buttonHeight + 6).removeFromBottom (readingHeight);
    g.setFont (theme::font (11.0f));
    g.setColour (dimmed ? theme::faint : theme::text.withAlpha (0.85f));
    g.drawFittedText (faderText (value), reading, juce::Justification::centred, 1, 0.7f);
}

void MixerStrip::mouseDown (const juce::MouseEvent& e)
{
    if (plateArea().contains (e.getPosition()))
        return;
    dragStartValue = value;
    dragging = true;
    repaint();
}

void MixerStrip::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;

    // Relative to where the finger went down, so a touch never makes the level jump.
    const float moved = (float) -e.getDistanceFromDragStartY() / juce::jmax (60.0f, travel().getHeight());
    const float wanted = juce::jlimit (0.0f, 1.0f, dragStartValue + moved);
    if (std::abs (wanted - value) < 1.0e-5f)
        return;
    value = wanted;
    repaint();
    if (onMove)
        onMove (value);
}

void MixerStrip::mouseUp (const juce::MouseEvent& e)
{
    if (dragging)
    {
        dragging = false;
        repaint();
    }
    else if (plateArea().contains (e.getPosition()) && plateArea().contains (e.getMouseDownPosition()) && onPlate)
    {
        onPlate();
    }
}

void MixerStrip::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (plateArea().contains (e.getPosition()))
        return;

    // Back to unity.
    value = 0.5f;
    repaint();
    if (onMove)
        onMove (value);
}

// --- MixScreen -----------------------------------------------------------------

MixScreen::MixScreen (Controller& controllerToUse) : controller (controllerToUse)
{
    addAndMakeVisible (backingCaption);
    addAndMakeVisible (guitarsCaption);

    for (int i = 0; i < ToneRack::numSlots; ++i)
    {
        auto& strip = toneStrips[(size_t) i];
        strip.onMove = [this, i] (float v) { controller.mixer().setSlotFader (i, faderToGain (v)); };
        strip.onButton = [this, i] { controller.tones().selectSlot (i); };      // to hear the tone being levelled
        strip.onPlate = [this, i]
        {
            if (i >= (int) controller.songData().slots.size())
                return;
            chooseColour (toneStrips[(size_t) i], controller.songData().slots[(size_t) i].colour, [this, i] (std::uint32_t chosen)
            {
                controller.document().edit ([i, chosen] (guitarrero::SongUserData& data)
                {
                    if (i < (int) data.slots.size())
                        data.slots[(size_t) i].colour = chosen;
                });
            });
        };
        addAndMakeVisible (strip);
    }

    // The metronome stands first among the backing: no file to import, it follows the song's tempo.
    clickStrip.setName ("Click");
    clickStrip.onMove = [this] (float v)
    {
        auto mix = controller.mixer().clickMix();
        mix.gain = faderToGain (v);
        controller.mixer().setClickMix (mix);
    };
    clickStrip.onButton = [this]
    {
        auto mix = controller.mixer().clickMix();
        mix.mute = ! mix.mute;
        controller.mixer().setClickMix (mix);
        refresh();
    };
    clickStrip.onPlate = [this]
    {
        chooseColour (clickStrip, controller.mixer().clickMix().colour, [this] (std::uint32_t chosen)
        {
            auto mix = controller.mixer().clickMix();
            mix.colour = chosen;
            controller.mixer().setClickMix (mix);
            refresh();
        });
    };
    addAndMakeVisible (clickStrip);

    groupStrip.setName ("Guitars");
    groupStrip.onMove = [this] (float v) { controller.mixer().setGuitarFader (faderToGain (v)); };
    groupStrip.onPlate = [this]
    {
        chooseColour (groupStrip, controller.songData().guitarColour, [this] (std::uint32_t chosen)
        {
            controller.document().edit ([chosen] (guitarrero::SongUserData& data) { data.guitarColour = chosen; });
        });
    };
    addAndMakeVisible (groupStrip);

    backingStrip.setName ("Backing");
    backingStrip.onMove = [this] (float v) { controller.mixer().setBackingFader (faderToGain (v)); };
    backingStrip.onPlate = [this]
    {
        chooseColour (backingStrip, controller.songData().backingColour, [this] (std::uint32_t chosen)
        {
            controller.document().edit ([chosen] (guitarrero::SongUserData& data) { data.backingColour = chosen; });
        });
    };
    addChildComponent (backingStrip);

    // Unity in the middle is the output as it was; the rest of its travel turns all of it down or up.
    masterStrip.setName ("Master");
    masterStrip.setTint (theme::text);
    masterStrip.onMove = [this] (float v) { controller.mixer().setMasterFader (faderToGain (v)); };
    addAndMakeVisible (masterStrip);

    bounceButton.onClick = [this] { bounceClicked(); };
    addAndMakeVisible (bounceButton);

    controller.addChangeListener (this);
    refresh();
}

MixScreen::~MixScreen()
{
    controller.removeChangeListener (this);
}

void MixScreen::bounceClicked()
{
    if (controller.isBouncing())
    {
        controller.cancelBounce();
        return;
    }

    using Kind = Controller::BounceKind;
    juce::PopupMenu menu;
    menu.addSectionHeader ("Bounce the song");
    menu.addItem (1, "Full mix", controller.hasSong() && (controller.arranger().hasTake() || ! controller.song().stems.empty()));
    menu.addItem (2, "Guitar only", controller.hasSong() && controller.arranger().hasTake());
    juce::Component::SafePointer<MixScreen> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (bounceButton), [safe] (int result)
    {
        if (safe == nullptr || result == 0)
            return;
        const auto error = safe->controller.bounce (result == 1 ? Kind::fullMix : Kind::guitarOnly);
        safe->bounceNote = error;
        safe->showBounce();
        safe->refresh();
    });
}

void MixScreen::showBounce()
{
    const bool running = controller.isBouncing();
    if (running)
    {
        bounceButton.setButtonText ("Stop " + juce::String (juce::roundToInt (controller.bounceProgress() * 100.0f)) + "%");
        if (! isTimerRunning())
            startTimerHz (10);
    }
    else
    {
        bounceButton.setButtonText ("Bounce");
        stopTimer();
    }
    bounceButton.setToggleState (running, juce::dontSendNotification);

    // A bounce that just ended says where it went; on a computer, the file is shown too.
    if (wasBouncing && ! running)
    {
        const auto file = controller.lastBounce();
        if (file != juce::File())
        {
            bounceNote = "Bounced to " + file.getRelativePathFrom (controller.library().root());
           #if ! (JUCE_IOS || JUCE_ANDROID)
            file.revealToUser();
           #endif
        }
        else
        {
            bounceNote = controller.lastBounceError();
        }
    }
    wasBouncing = running;
}

void MixScreen::timerCallback()
{
    showBounce();
    if (! controller.isBouncing())
        refresh();
}

void MixScreen::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (isVisible())
        refresh();
}

void MixScreen::visibilityChanged()
{
    if (isVisible())
        refresh();
}

void MixScreen::chooseColour (MixerStrip& strip, std::uint32_t current, std::function<void (std::uint32_t)> apply)
{
    const auto swatch = [] (juce::Colour fill)
    {
        juce::Path shape;
        shape.addRoundedRectangle (0.0f, 0.0f, 16.0f, 16.0f, 4.0f);
        auto drawable = std::make_unique<juce::DrawablePath>();
        drawable->setPath (shape);
        drawable->setFill (fill);
        return drawable;
    };

    juce::PopupMenu menu;
    menu.addItem (1, "Automatic", true, current == guitarrero::noColour);
    menu.addSeparator();
    const int count = (int) std::size (palette);
    for (int i = 0; i < count; ++i)
        menu.addItem (i + 2, palette[i].name, true, current == palette[i].rgb, swatch (stripColour (palette[i].rgb)));

    const auto target = strip.localAreaToGlobal (strip.plateArea());
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (target), [apply = std::move (apply), count] (int result)
    {
        if (result == 1)
            apply (guitarrero::noColour);
        else if (result >= 2 && result - 2 < count)
            apply (palette[result - 2].rgb);
    });
}

void MixScreen::rebuildStems()
{
    stemStrips.clear();
    const int count = (int) controller.song().stems.size();

    for (int i = 0; i < count; ++i)
    {
        auto* strip = stemStrips.add (new MixerStrip());
        strip->onMove = [this, i] (float v)
        {
            auto mix = controller.mixer().stemMix (i);
            mix.gain = faderToGain (v);
            controller.mixer().setStemMix (i, mix);
        };
        strip->onButton = [this, i]
        {
            auto mix = controller.mixer().stemMix (i);
            mix.mute = ! mix.mute;
            controller.mixer().setStemMix (i, mix);
            refresh();
        };
        strip->onPlate = [this, i]
        {
            if (i >= stemStrips.size())
                return;
            chooseColour (*stemStrips[i], controller.mixer().stemMix (i).colour, [this, i] (std::uint32_t chosen)
            {
                auto mix = controller.mixer().stemMix (i);
                mix.colour = chosen;
                controller.mixer().setStemMix (i, mix);
                refresh();
            });
        };
        addAndMakeVisible (strip);
    }
    resized();
}

void MixScreen::refresh()
{
    const auto& song = controller.song();
    if (shownSong != song.id || stemStrips.size() != (int) song.stems.size())
    {
        shownSong = song.id;
        bounceNote.clear();          // it was about the song before
        rebuildStems();
    }

    const bool live = controller.mode() == Controller::Mode::live;
    for (int i = 0; i < stemStrips.size(); ++i)
    {
        const auto mix = controller.mixer().stemMix (i);
        auto& strip = *stemStrips[i];
        strip.setName (juce::String::fromUTF8 (song.stems[(size_t) i].name.c_str()));
        strip.setTint (stripColour (controller.mixer().stemColour (i)));
        if (! strip.isBeingDragged())
            strip.setValue (gainToFader (mix.gain));
        strip.setDimmed (mix.mute || live);
        strip.setButton ("Mute", mix.mute);
    }

    const auto click = controller.mixer().clickMix();
    clickStrip.setTint (stripColour (click.colour != guitarrero::noColour ? click.colour : backingColour));
    if (! clickStrip.isBeingDragged())
        clickStrip.setValue (gainToFader (click.gain));
    clickStrip.setDimmed (click.mute || live);
    clickStrip.setButton ("Mute", click.mute);

    const auto& data = controller.songData();
    for (int i = 0; i < ToneRack::numSlots; ++i)
    {
        const auto* tone = controller.tones().slotTone (i);
        const auto chosen = i < (int) data.slots.size() ? data.slots[(size_t) i].colour : guitarrero::noColour;
        auto& strip = toneStrips[(size_t) i];
        strip.setName (tone != nullptr ? juce::String::fromUTF8 (tone->name.c_str()) : juce::String ("None"));
        strip.setTint (stripColour (chosen != guitarrero::noColour ? chosen : guitarColour));
        if (! strip.isBeingDragged())
            strip.setValue (gainToFader (controller.mixer().slotFader (i)));
        strip.setDimmed (tone == nullptr);
        strip.setButton (slotLetters[i], tone != nullptr && i == controller.tones().liveSlot());
    }

    groupStrip.setTint (stripColour (data.guitarColour != guitarrero::noColour ? data.guitarColour : guitarColour));
    if (! groupStrip.isBeingDragged())
        groupStrip.setValue (gainToFader (controller.mixer().guitarFader()));

    backingStrip.setTint (stripColour (data.backingColour != guitarrero::noColour ? data.backingColour : backingColour));
    if (! backingStrip.isBeingDragged())
        backingStrip.setValue (gainToFader (controller.mixer().backingFader()));
    backingStrip.setDimmed (live);

    if (! masterStrip.isBeingDragged())
        masterStrip.setValue (gainToFader (controller.mixer().masterFader()));

    showBounce();
    const auto before = note;
    note = bounceNote.isNotEmpty() ? bounceNote
         : live ? "Live: only your guitar is sent out."
         : ! controller.hasSong() ? "No song loaded."
         : song.stems.empty() ? "This song has no backing audio."
         : controller.areStemsLoading() ? "Loading backing" : juce::String();
    if (note != before)
        repaint();
}

void MixScreen::paint (juce::Graphics& g)
{
    // The backing and the guitars are groups: a panel each holds its channels and the fader that moves them all.
    g.setColour (theme::surface);
    g.fillRoundedRectangle (groupArea.toFloat(), theme::corner);
    if (! backingArea.isEmpty())
        g.fillRoundedRectangle (backingArea.toFloat(), theme::corner);
    g.fillRoundedRectangle (masterArea.toFloat(), theme::corner);

    if (note.isNotEmpty())
    {
        g.setFont (theme::font (13.0f));
        g.setColour (theme::dim);
        g.drawFittedText (note, noteArea, juce::Justification::centredLeft, 1, 0.8f);
    }
}

void MixScreen::resized()
{
    auto area = getLocalBounds();
    const int stemCount = stemStrips.size();
    const int groupCount = ToneRack::numSlots + 1;
    const int stripGap = 6, sectionGap = 18, padding = 8, masterGap = 10;

    // Every strip is as wide as the others, and as wide as there is room for.
    // The backing always has the click first, then its stems, then its group fader.
    // The master stands alone at the right, in a panel of its own.
    const int backingCount = stemCount + 2;
    const int backingFixed = 2 * padding + masterGap + stripGap * stemCount;
    const int masterFixed = sectionGap + 2 * padding;
    const int fixed = sectionGap + 2 * padding + masterGap + stripGap * (ToneRack::numSlots - 1) + backingFixed + masterFixed;
    const int stripWidth = juce::jlimit (30, 84, (area.getWidth() - fixed) / (backingCount + groupCount + 1));
    const int groupWidth = 2 * padding + groupCount * stripWidth + stripGap * (ToneRack::numSlots - 1) + masterGap;
    const int backingWidth = backingFixed + backingCount * stripWidth;
    const int masterWidth = 2 * padding + stripWidth;

    // The first row is the captions', and clears the mute button's corner.
    auto header = area.removeFromTop (ui::cornerHeight);
    masterArea = area.removeFromRight (masterWidth);
    area.removeFromRight (sectionGap);
    auto group = area.removeFromRight (groupWidth);
    area.removeFromRight (sectionGap);
    const auto guitarsHeader = header.removeFromRight (masterWidth + sectionGap + groupWidth)
                                     .withLeft (group.getX() + padding);
    guitarsCaption.setBounds (guitarsHeader.withRight (juce::jmin (group.getRight(), getWidth() - ui::cornerWidth)));
    header.removeFromRight (sectionGap);
    backingCaption.setBounds (header.removeFromLeft (70 + padding).withTrimmedLeft (padding));
    bounceButton.setBounds (header.removeFromRight (92).withSizeKeepingCentre (92, ui::muteHeight));
    header.removeFromRight (8);
    noteArea = header;

    backingStrip.setVisible (true);
    backingArea = area.removeFromLeft (backingWidth);
    auto backing = backingArea.reduced (padding);
    clickStrip.setBounds (backing.removeFromLeft (stripWidth));
    backing.removeFromLeft (stripGap);
    for (int i = 0; i < stemCount; ++i)
    {
        stemStrips[i]->setBounds (backing.removeFromLeft (stripWidth));
        backing.removeFromLeft (stripGap);
    }
    backingStrip.setBounds (backing.removeFromRight (stripWidth));

    groupArea = group;
    group = group.reduced (padding);
    for (auto& strip : toneStrips)
    {
        strip.setBounds (group.removeFromLeft (stripWidth));
        group.removeFromLeft (stripGap);
    }
    groupStrip.setBounds (group.removeFromRight (stripWidth));

    masterStrip.setBounds (masterArea.reduced (padding));
}
