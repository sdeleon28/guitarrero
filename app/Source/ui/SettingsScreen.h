#pragma once

#include "../Library.h"
#include "../RigSettings.h"
#include "../SyncService.h"
#include "Widgets.h"

/// Asks how the first sync with a server starts, after a sync ended with
/// needsStartChoice: send this library, take the server's, or keep both.
/// chosen is not called when the player cancels.
void askHowToStartSyncing (const SyncService::Outcome& outcome, std::function<void (guitarrero::SyncStart)> chosen);

/// Device settings: the audio input, the notes that launch songs, sync and the library.
class SettingsScreen final : public juce::Component, private juce::Timer, private juce::ChangeListener
{
public:
    /// reload reads the library from disk again.
    SettingsScreen (RigSettings& rigToUse, const Library& libraryToShow, std::function<void()> reload, SyncService& syncToUse);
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
    void chooseOutputMode();
    void chooseLaunchChannels();
    void chooseClickChannel();
    void startSync (std::optional<guitarrero::SyncStart> start = std::nullopt);
    Row& row (const juce::String& name);

    RigSettings& rig;
    const Library& library;
    std::function<void()> reloadLibrary;
    SyncService& sync;

    juce::Viewport viewport;
    std::unique_ptr<Content> content;
    std::vector<Row> rows;

    juce::TextButton inputButton, channelButton, bufferButton, outputButton, launchChannelsButton, clickButton,
                     useMeasuredButton { "Use it" }, delayDown { "-" }, delayUp { "+" },
                     pedalDown { "-" }, pedalUp { "+" },
                     hostButton, codeButton, syncButton { "Sync now" }, reloadButton { "Reload" };
    ValueBar trimBar { "Input level" };
    juce::String syncStatus;
};
