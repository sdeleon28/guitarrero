#include "TonesScreen.h"

namespace
{
    juce::String text (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
}

TonesScreen::TonesScreen (Controller& controllerToUse) : controller (controllerToUse), editedTone (controllerToUse), editor (editedTone)
{
    addAndMakeVisible (caption);
    addAndMakeVisible (rows);
    addAndMakeVisible (editor);
    for (auto* button : { &newButton, &copyButton, &renameButton, &deleteButton })
        addAndMakeVisible (button);
    for (auto* button : { &copyButton, &renameButton, &deleteButton })
        button->getProperties().set (buttonStyle::quiet, true);

    rows.onSelect = [this] (int row)
    {
        const auto& tones = controller.library().tones();
        if (row >= 0 && row < (int) tones.size())
            select (tones[(size_t) row].id);
    };

    newButton.onClick = [this] { newTone(); };

    copyButton.onClick = [this]
    {
        const auto id = controller.library().duplicateTone (selected);
        if (! id.empty())
        {
            controller.libraryEdited();
            select (id);
        }
    };

    renameButton.onClick = [this]
    {
        if (const auto* tone = controller.library().findTone (selected))
            ui::askForText ("Rename tone", text (tone->name), [this] (juce::String name)
            {
                controller.editTone (selected, [&name] (divague::Tone& t) { t.name = name.toStdString(); });
                refresh();
            });
    };

    deleteButton.onClick = [this]
    {
        if (const auto* tone = controller.library().findTone (selected))
            ui::confirm ("Delete \"" + text (tone->name) + "\"?", "Songs that use this tone will have an empty slot in its place.", "Delete", [this]
            {
                controller.deleteTone (selected);
                selected.clear();
                refresh();
            });
    };

    controller.addChangeListener (this);
    refresh();
}

TonesScreen::~TonesScreen()
{
    controller.removeChangeListener (this);
}

void TonesScreen::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (isVisible())
        refresh();
}

void TonesScreen::visibilityChanged()
{
    if (! isVisible())
        return;

    // Start on the tone that is live in the song, so opening the library does not change the sound.
    if (controller.library().findTone (selected) == nullptr)
    {
        const auto* live = controller.slotTone (controller.liveSlot());
        selected = live != nullptr ? live->id
                 : controller.library().tones().empty() ? std::string() : controller.library().tones().front().id;
    }
    select (selected);
}

void TonesScreen::select (const std::string& toneId)
{
    selected = toneId;
    if (! selected.empty() && isVisible())
        controller.auditionTone (selected);
    editedTone.setTone (selected);
    editor.refresh();
    refresh();
}

void TonesScreen::newTone()
{
    juce::PopupMenu menu;
    menu.addSectionHeader ("Start from");
    const auto& amps = divague::ampCatalogue();
    for (int i = 0; i < (int) amps.size(); ++i)
        menu.addItem (i + 1, juce::String (amps[(size_t) i].name) + "   " + amps[(size_t) i].description);

    juce::Component::SafePointer<TonesScreen> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (newButton), [safe] (int result)
    {
        if (safe == nullptr || result <= 0)
            return;
        const auto& amp = divague::ampCatalogue()[(size_t) result - 1];
        const auto id = safe->controller.library().createTone (amp.name, amp.id);
        safe->controller.libraryEdited();
        safe->select (id);
    });
}

void TonesScreen::refresh()
{
    const auto& tones = controller.library().tones();
    std::vector<RowList::Row> items;
    int index = -1;

    for (int i = 0; i < (int) tones.size(); ++i)
    {
        const auto& tone = tones[(size_t) i];
        // What it is made of: its amp and cabinet, and how many blocks in all.
        juce::String detail;
        if (const auto* amp = tone.firstOfType ("amp"))
            if (const auto* option = divague::findBlockType ("amp")->findChoice (amp->choice))
                detail = text (option->name);
        if (const auto* cab = tone.firstOfType ("cab"))
            if (const auto* option = divague::findBlockType ("cab")->findChoice (cab->choice))
                detail += (detail.isEmpty() ? "" : "   ") + text (option->name);
        detail += (detail.isEmpty() ? "" : "   ") + juce::String ((int) tone.chain.size()) + (tone.chain.size() == 1 ? " block" : " blocks");

        // Which slots of the current song use it.
        juce::String usedBy;
        for (int slot = 0; slot < divague::ToneRack::numSlots; ++slot)
            if (const auto* inSlot = controller.slotTone (slot); inSlot != nullptr && inSlot->id == tone.id)
                usedBy += juce::String::charToString ((juce::juce_wchar) ('A' + slot));

        items.push_back ({ text (tone.name), detail, usedBy, {}, false });
        if (tone.id == selected)
            index = i;
    }
    rows.setRows (std::move (items));
    rows.setSelected (index);

    const bool any = index >= 0;
    copyButton.setEnabled (any);
    renameButton.setEnabled (any);
    deleteButton.setEnabled (any);
    editor.refresh();
}

void TonesScreen::resized()
{
    auto area = getLocalBounds();
    auto left = area.removeFromLeft (juce::jlimit (190, 260, area.getWidth() * 28 / 100));
    area.removeFromLeft (20);

    caption.setBounds (left.removeFromTop (ui::cornerHeight));
    auto buttons = left.removeFromBottom (40);
    left.removeFromBottom (theme::gap);
    const int width = (buttons.getWidth() - 3 * theme::gap) / 4;
    for (auto* button : { &newButton, &copyButton, &renameButton, &deleteButton })
    {
        button->setBounds (buttons.removeFromLeft (width));
        buttons.removeFromLeft (theme::gap);
    }
    rows.setBounds (left);

    area.removeFromTop (ui::cornerHeight);
    editor.setBounds (area);
}
