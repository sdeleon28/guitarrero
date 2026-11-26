#pragma once

#include "../Controller.h"
#include "ToneBuilder.h"
#include "ToneHosts.h"
#include "Widgets.h"

/// The tone library: every saved tone on the left, the tone builder for the
/// chosen one on the right. The chosen tone is what the guitar plays through
/// while this screen is open.
class TonesScreen final : public juce::Component, private juce::ChangeListener
{
public:
    explicit TonesScreen (Controller& controllerToUse);
    ~TonesScreen() override;

    void resized() override;
    void visibilityChanged() override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void refresh();
    void select (const std::string& toneId);
    void newTone();

    Controller& controller;
    Caption caption { "Tone library" };
    RowList rows;
    LibraryToneHost editedTone;
    ToneBuilder editor;
    juce::TextButton newButton { "New" }, copyButton { "Copy" }, renameButton { "Rename" }, deleteButton { "Delete" };
    std::string selected;
    std::vector<int> order;     // the library's tones as listed: the current song's first
};
