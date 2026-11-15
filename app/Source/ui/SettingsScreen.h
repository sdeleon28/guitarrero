#pragma once

#include "../Controller.h"
#include "../SyncService.h"
#include "Widgets.h"

/// Device settings: the audio input, program changes, sync and the library.
class SettingsScreen final : public juce::Component, private juce::Timer, private juce::ChangeListener
{
public:
    SettingsScreen (Controller& controllerToUse, SyncService& syncToUse);
    ~SettingsScreen() override;

    void resized() override;
    void visibilityChanged() override;

private:
    /// One line of the list: a name, an optional reading, and a control on the right.
    struct Row
    {
        juce::String name, reading;
        juce::Component* control = nullptr;
        juce::Component* second = nullptr;
        bool isCaption = false;
        juce::Rectangle<int> bounds;
    };

    class Content;

    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void refresh();
    void chooseInput();
    void chooseGuitarChannel();
    void chooseBuffer();
    void chooseProgramChannels();
    void chooseClickChannel();
    void startSync();
    Row& row (const juce::String& name);

    Controller& controller;
    SyncService& sync;

    juce::Viewport viewport;
    std::unique_ptr<Content> content;
    std::vector<Row> rows;

    juce::TextButton inputButton, channelButton, bufferButton, programChannelsButton, clickButton,
                     useMeasuredButton { "Use it" }, delayDown { "-" }, delayUp { "+" },
                     pedalDown { "-" }, pedalUp { "+" },
                     hostButton, codeButton, syncButton { "Sync now" }, reloadButton { "Reload" };
    ValueBar trimBar { "Input level" };
    juce::String syncStatus;
};
