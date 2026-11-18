#pragma once

#include "ToneProcessor.h"

/// The plugin's window: the tone library on the left, the tone builder beside
/// it, and along the top how this project's tone stands against the library's.
class ToneEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit ToneEditor (ToneProcessor& processorToUse);
    ~ToneEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void refresh();

    ToneProcessor& processor;
    GuitarreroLookAndFeel lookAndFeel;

    Caption libraryCaption { "Tone library" };
    RowList rows;
    juce::TextButton loadButton { "Load" }, saveButton { "Save" }, saveAsButton { "Save as new" }, updateButton { "Update from library" };
    ToneBuilder builder;
    juce::String statusText;
    juce::Rectangle<int> titleArea;
    std::string chosen;
    ToneProcessor::Link shownLink = ToneProcessor::Link::none;
};
