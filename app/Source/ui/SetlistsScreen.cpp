#include "SetlistsScreen.h"

namespace
{
    juce::String text (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
}

SetlistsScreen::SetlistsScreen (Controller& controllerToUse, std::function<void()> openPlay)
    : controller (controllerToUse), showPlay (std::move (openPlay))
{
    addAndMakeVisible (setlistsCaption);
    addAndMakeVisible (songsCaption);
    addAndMakeVisible (setlistRows);
    addAndMakeVisible (songRows);

    for (auto* button : { &newButton, &copyButton, &renameButton, &deleteButton,
                          &addButton, &upButton, &downButton, &repeatButton, &removeButton, &playButton })
        addAndMakeVisible (button);
    for (auto* button : { &copyButton, &renameButton, &deleteButton, &upButton, &downButton, &repeatButton, &removeButton })
        button->getProperties().set (buttonStyle::quiet, true);

    // Row 0 is "All songs"; the setlists follow.
    setlistRows.onSelect = [this] (int row)
    {
        const auto& setlists = controller.library().setlists();
        controller.selectSetlist (row >= 1 && row <= (int) setlists.size() ? setlists[(size_t) row - 1].id : std::string());
    };

    songRows.onSelect = [this] (int row) { controller.selectSong (row); };
    songRows.onDoubleTap = [this] (int row)
    {
        controller.selectSong (row);
        if (showPlay)
            showPlay();
    };

    newButton.onClick = [this]
    {
        ui::askForText ("New setlist", {}, [this] (juce::String name)
        {
            controller.selectSetlist (controller.library().createSetlist (name.toStdString()));
        });
    };

    copyButton.onClick = [this]
    {
        if (const auto* setlist = current())
            controller.selectSetlist (controller.library().duplicateSetlist (setlist->id));
    };

    renameButton.onClick = [this]
    {
        if (const auto* setlist = current())
            ui::askForText ("Rename setlist", text (setlist->name), [this] (juce::String name)
            {
                editCurrent ([&name] (guitarrero::Setlist& s) { s.name = name.toStdString(); });
            });
    };

    deleteButton.onClick = [this]
    {
        if (const auto* setlist = current())
        {
            const std::string id = setlist->id;
            ui::confirm ("Delete \"" + text (setlist->name) + "\"?", "The songs themselves stay in the library.", "Delete", [this, id]
            {
                controller.library().deleteSetlist (id);
                controller.selectSetlist ({});
            });
        }
    };

    addButton.onClick = [this] { addSong(); };
    upButton.onClick = [this] { moveSong (-1); };
    downButton.onClick = [this] { moveSong (1); };

    repeatButton.onClick = [this]
    {
        const int index = controller.songIndex();
        editCurrent ([index] (guitarrero::Setlist& s)
        {
            if (index >= 0 && index < (int) s.songs.size())
                s.songs.insert (s.songs.begin() + index + 1, s.songs[(size_t) index]);
        });
    };

    removeButton.onClick = [this]
    {
        const int index = controller.songIndex();
        if (index < 0)
            return;

        if (current() != nullptr)
        {
            editCurrent ([index] (guitarrero::Setlist& s)
            {
                if (index < (int) s.songs.size())
                    s.songs.erase (s.songs.begin() + index);
            });
            return;
        }

        // In "All songs" removing a song deletes it from the library.
        const std::string id = controller.song().id;
        ui::confirm ("Delete \"" + text (controller.song().title) + "\"?",
                     "The song, its backing audio, its recorded tone changes and its take will be removed from every device at the next sync.",
                     "Delete", [this, id]
        {
            controller.library().deleteSong (id);
            controller.reloadLibrary();
        });
    };

    playButton.onClick = [this] { if (showPlay) showPlay(); };

    controller.addChangeListener (this);
    refresh();
}

SetlistsScreen::~SetlistsScreen()
{
    controller.removeChangeListener (this);
}

void SetlistsScreen::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (isVisible())
        refresh();
}

void SetlistsScreen::visibilityChanged()
{
    if (isVisible())
        refresh();
}

const guitarrero::Setlist* SetlistsScreen::current() const
{
    return controller.library().findSetlist (controller.currentSetlistId());
}

void SetlistsScreen::editCurrent (const std::function<void (guitarrero::Setlist&)>& edit)
{
    const auto* setlist = current();
    if (setlist == nullptr)
        return;
    guitarrero::Setlist edited = *setlist;
    edit (edited);
    controller.library().saveSetlist (edited);
    controller.libraryEdited();
}

void SetlistsScreen::addSong()
{
    if (current() == nullptr)
        return;

    juce::PopupMenu menu;
    const auto& songs = controller.library().songs();
    for (int i = 0; i < (int) songs.size(); ++i)
        menu.addItem (i + 1, text (songs[(size_t) i].title));
    if (songs.empty())
        menu.addItem (-1, "No songs in the library yet", false);

    juce::Component::SafePointer<SetlistsScreen> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (addButton), [safe] (int result)
    {
        if (safe == nullptr || result <= 0)
            return;
        const std::string id = safe->controller.library().songs()[(size_t) result - 1].id;
        safe->editCurrent ([&id] (guitarrero::Setlist& s) { s.songs.push_back (id); });
    });
}

void SetlistsScreen::moveSong (int delta)
{
    const int from = controller.songIndex();
    const int to = from + delta;
    const auto* setlist = current();
    if (setlist == nullptr || from < 0 || to < 0 || to >= (int) setlist->songs.size())
        return;

    guitarrero::Setlist edited = *setlist;
    std::swap (edited.songs[(size_t) from], edited.songs[(size_t) to]);
    controller.library().saveSetlist (edited);
    controller.libraryEdited();
    controller.selectSong (to);
}

void SetlistsScreen::refresh()
{
    const auto& setlists = controller.library().setlists();
    std::vector<RowList::Row> rows;
    rows.push_back ({ "All songs", juce::String ((int) controller.library().songs().size()) + " in the library", {}, {}, false });
    int selected = 0;
    for (int i = 0; i < (int) setlists.size(); ++i)
    {
        const int count = (int) setlists[(size_t) i].songs.size();
        rows.push_back ({ text (setlists[(size_t) i].name), juce::String (count) + (count == 1 ? " song" : " songs"), {}, {}, false });
        if (setlists[(size_t) i].id == controller.currentSetlistId())
            selected = i + 1;
    }
    setlistRows.setRows (std::move (rows));
    setlistRows.setSelected (selected);

    const auto songs = controller.songList();
    std::vector<RowList::Row> songItems;
    for (int i = 0; i < (int) songs.size(); ++i)
    {
        const auto& song = *songs[(size_t) i];
        juce::String detail = juce::String (song.bpm, song.bpm == std::floor (song.bpm) ? 0 : 1) + " bpm   "
                              + juce::String (song.numBars()) + " bars";
        if (! song.stems.empty())
            detail += "   " + juce::String ((int) song.stems.size()) + " stems";
        const int program = controller.programFor (i);
        songItems.push_back ({ text (song.title), detail, program > 0 ? juce::String (program) : juce::String(),
                               theme::sectionColour (song.sections.front().colour), false });
    }
    songRows.setRows (std::move (songItems));
    songRows.setSelected (controller.songIndex());
    songsCaption.setText (controller.currentSetlistName());

    const bool inSetlist = current() != nullptr;
    const int index = controller.songIndex();
    copyButton.setEnabled (inSetlist);
    renameButton.setEnabled (inSetlist);
    deleteButton.setEnabled (inSetlist);
    addButton.setEnabled (inSetlist);
    upButton.setEnabled (inSetlist && index > 0);
    downButton.setEnabled (inSetlist && index >= 0 && index + 1 < (int) songs.size());
    repeatButton.setEnabled (inSetlist && index >= 0);
    removeButton.setEnabled (index >= 0);
    removeButton.setButtonText (inSetlist ? "Remove" : "Delete");
    playButton.setEnabled (index >= 0);
}

void SetlistsScreen::resized()
{
    auto area = getLocalBounds();
    const int buttonHeight = 40;

    auto left = area.removeFromLeft (juce::jlimit (220, 320, area.getWidth() * 34 / 100));
    area.removeFromLeft (20);

    setlistsCaption.setBounds (left.removeFromTop (ui::cornerHeight));
    auto leftButtons = left.removeFromBottom (buttonHeight);
    left.removeFromBottom (theme::gap);
    const int leftWidth = (leftButtons.getWidth() - 3 * theme::gap) / 4;
    for (auto* button : { &newButton, &copyButton, &renameButton, &deleteButton })
    {
        button->setBounds (leftButtons.removeFromLeft (leftWidth));
        leftButtons.removeFromLeft (theme::gap);
    }
    setlistRows.setBounds (left);

    songsCaption.setBounds (area.removeFromTop (ui::cornerHeight));
    auto rightButtons = area.removeFromBottom (buttonHeight);
    area.removeFromBottom (theme::gap);
    playButton.setBounds (rightButtons.removeFromRight (84));
    rightButtons.removeFromRight (theme::gap * 2);
    const int rightWidth = (rightButtons.getWidth() - 4 * theme::gap) / 5;
    for (auto* button : { &addButton, &upButton, &downButton, &repeatButton, &removeButton })
    {
        button->setBounds (rightButtons.removeFromLeft (rightWidth));
        rightButtons.removeFromLeft (theme::gap);
    }
    songRows.setBounds (area);
}
