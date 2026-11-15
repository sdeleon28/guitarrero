#include "MixScreen.h"


using divague::ToneRack;

namespace
{
    const char* const slotLetters[] = { "A", "B", "C", "D" };

    // Faders run from silence through unity in the middle to +12 dB, like the volume control.
    float faderToGain (float position) { return 4.0f * position * position; }
    float gainToFader (float gain)     { return std::sqrt (juce::jmax (0.0f, gain) / 4.0f); }

    juce::String faderText (float position)
    {
        return juce::String (divague::findBlockType ("volume")->params.front().text (position));
    }
}

MixScreen::MixScreen (Controller& controllerToUse) : controller (controllerToUse)
{
    for (auto* caption : { &tonesCaption, &backingCaption, &programCaption, &takeCaption, &recordCaption })
        addAndMakeVisible (caption);

    for (int i = 0; i < ToneRack::numSlots; ++i)
    {
        auto& button = toneButtons[(size_t) i];
        button.onClick = [this, i] { chooseTone (i); };
        addAndMakeVisible (button);

        auto& fader = toneFaders[(size_t) i];
        fader.setName ("Level");
        fader.format = faderText;
        fader.onChange = [this, i] (float v) { controller.setSlotFader (i, faderToGain (v)); };
        addAndMakeVisible (fader);
    }

    boardsButton.getProperties().set (buttonStyle::quiet, true);
    boardsButton.onClick = [this] { showBoards(); };
    addAndMakeVisible (boardsButton);

    modeSwitch.onChange = [this] (int index)
    {
        controller.setMode (index == 1 ? Controller::Mode::live : Controller::Mode::practice);
    };
    addAndMakeVisible (modeSwitch);

    for (auto* button : { &programDown, &programUp })
    {
        button->getProperties().set (buttonStyle::quiet, true);
        addAndMakeVisible (button);
    }
    const auto stepProgram = [this] (int step)
    {
        controller.editSongData ([step] (divague::SongUserData& data)
        {
            // Below 1 means "none": the song answers to its place in the setlist.
            data.programChange = juce::jlimit (0, 127, data.programChange + step);
        });
    };
    programDown.onClick = [stepProgram] { stepProgram (-1); };
    programUp.onClick = [stepProgram] { stepProgram (1); };

    takeRecord.getProperties().set (buttonStyle::danger, true);
    takeRecord.onClick = [this] { controller.setTakeRecording (! controller.isTakeRecording()); };
    takePlay.onClick = [this] { controller.setPlayingTake (! controller.isPlayingTake()); };
    takeDelete.getProperties().set (buttonStyle::quiet, true);
    takeDelete.onClick = [this]
    {
        ui::confirm ("Delete the reference take?", "The recording of your guitar for this song will be removed.", "Delete",
                     [this] { controller.deleteTake(); });
    };
    for (auto* button : { &takeRecord, &takePlay, &takeDelete })
        addAndMakeVisible (button);

    gridSwitch.onChange = [this] (int index)
    {
        const double bar = controller.song().beatsPerBar();
        controller.setRecordGrid (index == 0 ? 0.0 : index == 1 ? 0.25 : index == 2 ? 1.0 : bar);
    };
    addAndMakeVisible (gridSwitch);

    clearAutomation.getProperties().set (buttonStyle::quiet, true);
    clearAutomation.onClick = [this]
    {
        ui::confirm ("Clear recorded changes?", "Every recorded tone switch and control move of this song will be removed.", "Clear",
                     [this] { controller.clearAutomation(); });
    };
    addAndMakeVisible (clearAutomation);

    controller.addChangeListener (this);
    refresh();
}

MixScreen::~MixScreen()
{
    controller.removeChangeListener (this);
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

void MixScreen::mouseUp (const juce::MouseEvent& e)
{
    // Tapping the program number lets it be typed, which beats pressing + forty times.
    if (! programArea.contains (e.getPosition()) || ! controller.hasSong())
        return;

    const int own = controller.songData().programChange;
    ui::askForText ("Program change for this song (1 to 127, or 0 for its place in the setlist)",
                    own > 0 ? juce::String (own) : juce::String(), [this] (juce::String entered)
    {
        const int program = juce::jlimit (0, 127, entered.getIntValue());
        controller.editSongData ([program] (divague::SongUserData& data) { data.programChange = program; });
    });
}

void MixScreen::chooseTone (int slot)
{
    juce::PopupMenu menu;
    const auto& tones = controller.library().tones();
    const auto* current = controller.slotTone (slot);

    menu.addItem (1, "None", true, current == nullptr);
    menu.addSeparator();
    for (int i = 0; i < (int) tones.size(); ++i)
        menu.addItem (i + 2, juce::String::fromUTF8 (tones[(size_t) i].name.c_str()), true,
                      current != nullptr && current->id == tones[(size_t) i].id);

    juce::Component::SafePointer<MixScreen> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (toneButtons[(size_t) slot]), [safe, slot] (int result)
    {
        if (safe == nullptr || result <= 0)
            return;
        const auto& all = safe->controller.library().tones();
        safe->controller.assignTone (slot, result == 1 ? std::string() : all[(size_t) result - 2].id);
    });
}

void MixScreen::showBoards()
{
    // A board is these four tones and their levels, kept for other songs.
    const auto& boards = controller.library().boards();
    juce::PopupMenu menu, remove;

    menu.addSectionHeader ("Put a board in this song");
    for (int i = 0; i < (int) boards.size(); ++i)
    {
        juce::StringArray names;
        for (const auto& slot : boards[(size_t) i].slots)
            if (const auto* tone = controller.library().findTone (slot.tone))
                names.add (juce::String::fromUTF8 (tone->name.c_str()));
        menu.addItem (100 + i, juce::String::fromUTF8 (boards[(size_t) i].name.c_str()) + "   " + names.joinIntoString (", "));
        remove.addItem (1000 + i, juce::String::fromUTF8 (boards[(size_t) i].name.c_str()));
    }
    if (boards.empty())
        menu.addItem (-1, "No boards yet", false);

    menu.addSeparator();
    menu.addItem (1, "Save these four as a board...");
    if (! boards.empty())
        menu.addSubMenu ("Delete a board", remove);

    juce::Component::SafePointer<MixScreen> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (boardsButton), [safe] (int result)
    {
        if (safe == nullptr || result <= 0)
            return;
        const auto& all = safe->controller.library().boards();

        if (result == 1)
        {
            ui::askForText ("Name for this board", {}, [safe] (juce::String name)
            {
                if (safe != nullptr)
                    safe->controller.saveBoard (name);
            });
        }
        else if (result >= 1000 && result - 1000 < (int) all.size())
        {
            const std::string id = all[(size_t) result - 1000].id;
            ui::confirm ("Delete the board \"" + juce::String::fromUTF8 (all[(size_t) result - 1000].name.c_str()) + "\"?",
                         "Its tones stay in the library, and songs that use them are not changed.", "Delete", [safe, id]
            {
                if (safe != nullptr)
                    safe->controller.deleteBoard (id);
            });
        }
        else if (result >= 100 && result - 100 < (int) all.size())
        {
            safe->controller.loadBoard (all[(size_t) result - 100].id);
        }
    });
}

void MixScreen::rebuildStems()
{
    stemFaders.clear();
    stemMutes.clear();
    const auto& stems = controller.song().stems;

    for (int i = 0; i < (int) stems.size(); ++i)
    {
        auto* fader = stemFaders.add (new ValueBar (juce::String::fromUTF8 (stems[(size_t) i].name.c_str())));
        fader->format = faderText;
        fader->onChange = [this, i] (float v)
        {
            auto mix = controller.stemMix (i);
            mix.gain = faderToGain (v);
            controller.setStemMix (i, mix);
        };
        addAndMakeVisible (fader);

        auto* mute = stemMutes.add (new juce::TextButton ("Mute"));
        mute->onClick = [this, i]
        {
            auto mix = controller.stemMix (i);
            mix.mute = ! mix.mute;
            controller.setStemMix (i, mix);
            refresh();
        };
        addAndMakeVisible (mute);
    }
    resized();
}

void MixScreen::refresh()
{
    if (shownSong != controller.song().id || stemFaders.size() != (int) controller.song().stems.size())
    {
        shownSong = controller.song().id;
        rebuildStems();
    }

    const bool hasSong = controller.hasSong();

    for (int i = 0; i < ToneRack::numSlots; ++i)
    {
        const auto* tone = controller.slotTone (i);
        toneButtons[(size_t) i].setButtonText (juce::String (slotLetters[i]) + "   "
                                               + (tone != nullptr ? juce::String::fromUTF8 (tone->name.c_str()) : juce::String ("None")));
        toneButtons[(size_t) i].setToggleState (i == controller.liveSlot() && tone != nullptr, juce::dontSendNotification);
        if (! toneFaders[(size_t) i].isBeingDragged())
            toneFaders[(size_t) i].setValue (gainToFader (controller.slotFader (i)));
        toneFaders[(size_t) i].setDimmed (tone == nullptr);
    }

    const bool live = controller.mode() == Controller::Mode::live;
    modeSwitch.setSelected (live ? 1 : 0);
    for (int i = 0; i < stemFaders.size(); ++i)
    {
        const auto mix = controller.stemMix (i);
        if (! stemFaders[i]->isBeingDragged())
            stemFaders[i]->setValue (gainToFader (mix.gain));
        stemFaders[i]->setDimmed (mix.mute || live);
        stemMutes[i]->setToggleState (mix.mute, juce::dontSendNotification);
    }

    backingNote = live ? "Live: only your guitar is sent out."
                : ! hasSong ? "No song loaded."
                : controller.song().stems.empty() ? "This song has no backing audio."
                : controller.areStemsLoading() ? "Loading backing" : juce::String();

    const int own = controller.songData().programChange;
    const int index = controller.songIndex();
    programText = ! hasSong ? juce::String ("No song loaded")
                : own > 0 ? "Program " + juce::String (own)
                : controller.programFor (index) > 0 ? "Program " + juce::String (index + 1) + " (its place in the setlist)"
                : juce::String ("None: another song uses program " + juce::String (index + 1));
    programDown.setEnabled (hasSong && own > 0);
    programUp.setEnabled (hasSong && own < 127);

    takeRecord.setEnabled (hasSong);
    takeRecord.setToggleState (controller.isTakeRecording(), juce::dontSendNotification);
    takeRecord.setButtonText (controller.isTakeRecording() ? "Recording" : "Record");
    takePlay.setEnabled (controller.hasTake());
    takePlay.setToggleState (controller.isPlayingTake(), juce::dontSendNotification);
    takePlay.setButtonText (controller.isPlayingTake() ? "Listening" : "Listen");
    takeDelete.setEnabled (controller.hasTake());

    const double grid = controller.recordGrid();
    gridSwitch.setSelected (grid <= 0.0 ? 0 : grid < 0.5 ? 1 : grid < 1.5 ? 2 : 3);
    clearAutomation.setEnabled (hasSong && (! controller.songData().switches.empty() || ! controller.songData().lanes.empty()));

    repaint();
}

void MixScreen::paint (juce::Graphics& g)
{
    g.setFont (theme::font (14.0f));
    g.setColour (theme::dim);
    if (backingNote.isNotEmpty())
        g.drawFittedText (backingNote, backingNoteArea, juce::Justification::centredLeft, 2);

    g.setColour (theme::text);
    g.setFont (theme::font (15.0f, true));
    g.drawFittedText (programText, programArea, juce::Justification::centredLeft, 2);
}

void MixScreen::resized()
{
    auto area = getLocalBounds();
    const int columnGap = 20;
    const int columnWidth = (area.getWidth() - 2 * columnGap) / 3;
    const int caption = ui::cornerHeight;      // tall enough to clear the mute button's corner

    // --- tones
    auto column = area.removeFromLeft (columnWidth);
    area.removeFromLeft (columnGap);
    auto tonesHeader = column.removeFromTop (caption);
    boardsButton.setBounds (tonesHeader.removeFromRight (92).withHeight (ui::muteHeight));
    tonesCaption.setBounds (tonesHeader);
    const int slotHeight = juce::jlimit (60, 92, (column.getHeight() - theme::gap * 3) / ToneRack::numSlots);
    for (int i = 0; i < ToneRack::numSlots; ++i)
    {
        auto slot = column.removeFromTop (slotHeight);
        column.removeFromTop (theme::gap);
        const int half = (slot.getHeight() - 4) / 2;
        toneButtons[(size_t) i].setBounds (slot.removeFromTop (half));
        slot.removeFromTop (4);
        toneFaders[(size_t) i].setBounds (slot.removeFromTop (half));
    }

    // --- backing
    column = area.removeFromLeft (columnWidth);
    area.removeFromLeft (columnGap);
    backingCaption.setBounds (column.removeFromTop (caption));
    modeSwitch.setBounds (column.removeFromTop (38));
    column.removeFromTop (theme::gap);
    backingNoteArea = column.removeFromTop (backingNote.isNotEmpty() ? 36 : 0);

    const int count = stemFaders.size();
    if (count > 0)
    {
        const int rowHeight = juce::jlimit (26, 44, (column.getHeight() - theme::gap * (count - 1)) / count);
        for (int i = 0; i < count; ++i)
        {
            auto row = column.removeFromTop (rowHeight);
            column.removeFromTop (juce::jmin (theme::gap, 6));
            stemMutes[i]->setBounds (row.removeFromRight (58));
            row.removeFromRight (6);
            stemFaders[i]->setBounds (row);
        }
    }

    // --- the song itself
    column = area;
    programCaption.setBounds (column.removeFromTop (caption));
    auto programRow = column.removeFromTop (40);
    programUp.setBounds (programRow.removeFromRight (40));
    programRow.removeFromRight (6);
    programDown.setBounds (programRow.removeFromRight (40));
    programRow.removeFromRight (8);
    programArea = programRow;
    column.removeFromTop (theme::gap * 2);

    takeCaption.setBounds (column.removeFromTop (22));
    auto takeRow = column.removeFromTop (40);
    const int third = (takeRow.getWidth() - 2 * theme::gap) / 3;
    takeRecord.setBounds (takeRow.removeFromLeft (third));
    takeRow.removeFromLeft (theme::gap);
    takePlay.setBounds (takeRow.removeFromLeft (third));
    takeRow.removeFromLeft (theme::gap);
    takeDelete.setBounds (takeRow);
    column.removeFromTop (theme::gap * 2);

    recordCaption.setBounds (column.removeFromTop (22));
    gridSwitch.setBounds (column.removeFromTop (38));
    column.removeFromTop (theme::gap);
    clearAutomation.setBounds (column.removeFromTop (38));
}
