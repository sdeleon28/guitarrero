#include "ToneEditor.h"

namespace
{
    juce::String text (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

    // Menus and dialogs take the look of the first editor that is open.
    int openEditors = 0;
}

ToneEditor::ToneEditor (ToneProcessor& processorToUse)
    : AudioProcessorEditor (processorToUse), processor (processorToUse), builder (processorToUse)
{
    setLookAndFeel (&lookAndFeel);
    if (openEditors++ == 0)
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);

    addAndMakeVisible (libraryCaption);
    addAndMakeVisible (rows);
    addAndMakeVisible (builder);
    for (auto* button : { &loadButton, &saveButton, &saveAsButton, &updateButton })
        addAndMakeVisible (button);
    saveAsButton.getProperties().set (buttonStyle::quiet, true);

    rows.onSelect = [this] (int row)
    {
        const auto& tones = processor.library().tones();
        chosen = row >= 0 && row < (int) tones.size() ? tones[(size_t) row].id : std::string();
        refresh();
    };
    rows.onDoubleTap = [this] (int) { loadButton.triggerClick(); };

    loadButton.onClick = [this]
    {
        if (chosen.empty())
            return;
        const auto load = [this]
        {
            processor.loadFromLibrary (chosen);
            builder.select ({});
            builder.refresh();
            refresh();
        };

        // Loading replaces this project's tone: ask first if that would lose edits.
        if (processor.link() == ToneProcessor::Link::editedHere || processor.link() == ToneProcessor::Link::none)
            ui::confirm ("Replace this project's tone?", "Its unsaved changes will be lost.", "Replace", load);
        else
            load();
    };

    saveButton.onClick = [this]
    {
        processor.saveToLibrary();
        refresh();
    };

    saveAsButton.onClick = [this]
    {
        ui::askForText ("Save to the library as", processor.toneName(), [this] (juce::String name)
        {
            processor.saveAsNew (name);
            chosen = processor.linkedTone();
            refresh();
        });
    };

    updateButton.onClick = [this]
    {
        processor.loadFromLibrary (processor.linkedTone());
        builder.select ({});
        builder.refresh();
        refresh();
    };

    chosen = processor.linkedTone();
    setResizable (true, true);
    setResizeLimits (760, 420, 1600, 1000);
    setSize (940, 500);
    refresh();
    startTimerHz (2);
}

ToneEditor::~ToneEditor()
{
    stopTimer();
    if (--openEditors == 0)
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

void ToneEditor::timerCallback()
{
    // The library may be changed at any time by the app, the tone server or another instance.
    const bool libraryChanged = processor.refreshLibrary();
    if (libraryChanged || processor.link() != shownLink)
        refresh();
}

void ToneEditor::refresh()
{
    const auto& tones = processor.library().tones();
    std::vector<RowList::Row> items;
    int index = -1;
    for (int i = 0; i < (int) tones.size(); ++i)
    {
        const auto& tone = tones[(size_t) i];
        juce::String detail;
        if (const auto* amp = tone.firstOfType ("amp"))
            if (const auto* option = guitarrero::findBlockType ("amp")->findChoice (amp->choice))
                detail = text (option->name);
        detail += (detail.isEmpty() ? "" : "   ") + juce::String ((int) tone.chain.size()) + (tone.chain.size() == 1 ? " block" : " blocks");
        items.push_back ({ text (tone.name), detail, tone.id == processor.linkedTone() ? juce::String ("In use") : juce::String(), {}, false });
        if (tone.id == chosen)
            index = i;
    }
    rows.setRows (std::move (items));
    rows.setSelected (index);

    shownLink = processor.link();
    switch (shownLink)
    {
        case ToneProcessor::Link::none:           statusText = "Only in this project. Save it as new to have it everywhere."; break;
        case ToneProcessor::Link::same:           statusText = "Same as the library"; break;
        case ToneProcessor::Link::editedHere:     statusText = "Changed in this project. Save to update the library."; break;
        case ToneProcessor::Link::newerInLibrary: statusText = "The library has a newer version. This project keeps its own until you update."; break;
        case ToneProcessor::Link::gone:           statusText = "No longer in the library. Save it as new to put it back."; break;
    }

    loadButton.setEnabled (index >= 0);
    saveButton.setEnabled (shownLink == ToneProcessor::Link::editedHere || shownLink == ToneProcessor::Link::newerInLibrary);
    updateButton.setVisible (shownLink == ToneProcessor::Link::newerInLibrary);
    resized();
    repaint();
}

void ToneEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);

    auto area = titleArea;
    g.setColour (theme::text);
    g.setFont (theme::font (20.0f, true));
    g.drawText (processor.toneName(), area.removeFromTop (26), juce::Justification::centredLeft, true);
    g.setColour (shownLink == ToneProcessor::Link::newerInLibrary ? theme::warning : theme::dim);
    g.setFont (theme::font (13.5f));
    g.drawText (statusText, area, juce::Justification::centredLeft, true);
}

void ToneEditor::resized()
{
    auto area = getLocalBounds().reduced (12, 10);

    auto left = area.removeFromLeft (juce::jlimit (190, 250, area.getWidth() * 26 / 100));
    area.removeFromLeft (18);

    libraryCaption.setBounds (left.removeFromTop (24));
    loadButton.setBounds (left.removeFromBottom (38));
    left.removeFromBottom (theme::gap);
    rows.setBounds (left);

    auto top = area.removeFromTop (46);
    saveAsButton.setBounds (top.removeFromRight (112).withHeight (36));
    top.removeFromRight (theme::gap);
    saveButton.setBounds (top.removeFromRight (70).withHeight (36));
    if (updateButton.isVisible())
    {
        top.removeFromRight (theme::gap);
        updateButton.setBounds (top.removeFromRight (168).withHeight (36));
    }
    top.removeFromRight (12);
    titleArea = top;

    area.removeFromTop (10);
    builder.setBounds (area);
}

juce::AudioProcessorEditor* ToneProcessor::createEditor()
{
    return new ToneEditor (*this);
}
