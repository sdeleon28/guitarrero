#pragma once

#include "../Controller.h"
#include "Widgets.h"

/// Setlists on the left, the songs of the chosen one on the right. Both can be
/// edited here: setlists created, copied, renamed and removed; songs added,
/// repeated, reordered and taken out.
class SetlistsScreen final : public juce::Component, private juce::ChangeListener
{
public:
    SetlistsScreen (Controller& controllerToUse, std::function<void()> openPlay);
    ~SetlistsScreen() override;

    void resized() override;
    void visibilityChanged() override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void refresh();
    const guitarrero::Setlist* current() const;
    void editCurrent (const std::function<void (guitarrero::Setlist&)>& edit);
    void addSong();
    void moveSong (int delta);

    Controller& controller;
    std::function<void()> showPlay;

    Caption setlistsCaption { "Setlists" }, songsCaption { "Songs" };
    RowList setlistRows, songRows;
    juce::TextButton newButton { "New" }, copyButton { "Copy" }, renameButton { "Rename" }, deleteButton { "Delete" };
    juce::TextButton addButton { "Add song" }, upButton { "Up" }, downButton { "Down" }, repeatButton { "Repeat" },
                     removeButton { "Remove" }, playButton { "Play" };
};
