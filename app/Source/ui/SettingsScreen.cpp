#include "SettingsScreen.h"

#include "guitarrero/Block.h"

class SettingsScreen::Content final : public juce::Component
{
public:
    explicit Content (SettingsScreen& ownerToUse) : owner (ownerToUse) {}

    void paint (juce::Graphics& g) override
    {
        for (const auto& row : owner.rows)
        {
            if (row.isCaption)
            {
                g.setFont (theme::font (12.0f, true));
                g.setColour (theme::dim);
                g.drawText (row.name.toUpperCase(), row.bounds.withTrimmedTop (10), juce::Justification::centredLeft);
                continue;
            }

            if (row.name.isEmpty())
                continue;

            g.setColour (theme::surface);
            g.fillRoundedRectangle (row.bounds.toFloat(), theme::corner);

            auto textArea = row.bounds.reduced (12, 0);
            if (row.control != nullptr)
                textArea = textArea.withRight (row.control->getX() - 10);
            if (row.second != nullptr)
                textArea = textArea.withRight (row.second->getX() - 10);

            g.setColour (theme::text);
            g.setFont (theme::font (15.0f, true));
            if (row.reading.isEmpty())
            {
                g.drawText (row.name, textArea, juce::Justification::centredLeft, true);
            }
            else
            {
                const int nameWidth = juce::jmin (textArea.getWidth() / 2, juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), row.name) + 14);
                g.drawText (row.name, textArea.removeFromLeft (nameWidth), juce::Justification::centredLeft, true);
                g.setColour (theme::dim);
                g.setFont (theme::font (14.0f));
                g.drawFittedText (row.reading, textArea, juce::Justification::centredLeft, 2, 0.85f);
            }
        }
    }

    void layout (int width)
    {
        int y = 0;
        for (auto& row : owner.rows)
        {
            const int height = row.isCaption ? 34 : theme::rowHeight + 4;
            row.bounds = { 0, y, width, height };
            y += height + (row.isCaption ? 2 : 6);

            if (row.isCaption)
                continue;

            auto controls = row.bounds.reduced (6, 5);
            const int controlWidth = juce::jlimit (120, 300, width * 2 / 5);
            if (row.name.isEmpty() && row.control != nullptr)
            {
                row.control->setBounds (row.bounds);     // a value bar is its own row
            }
            else if (row.control != nullptr && row.second != nullptr)
            {
                row.control->setBounds (controls.removeFromRight (56));
                controls.removeFromRight (6);
                row.second->setBounds (controls.removeFromRight (56));
            }
            else if (row.control != nullptr)
            {
                row.control->setBounds (controls.removeFromRight (controlWidth));
            }
        }
        setSize (width, y);
    }

private:
    SettingsScreen& owner;
};

SettingsScreen::SettingsScreen (RigSettings& rigToUse, const Library& libraryToShow, std::function<void()> reload, SyncService& syncToUse)
    : rig (rigToUse), library (libraryToShow), reloadLibrary (std::move (reload)), sync (syncToUse)
{
    content = std::make_unique<Content> (*this);

    const auto caption = [this] (const juce::String& name) { rows.push_back ({ name, {}, nullptr, nullptr, true, {} }); };
    const auto add = [this] (const juce::String& name, juce::Component* control = nullptr, juce::Component* second = nullptr)
    {
        rows.push_back ({ name, {}, control, second, false, {} });
        for (auto* c : { control, second })
            if (c != nullptr)
                content->addAndMakeVisible (c);
    };

    caption ("Guitar input");
    add ("Interface", &inputButton);
    add ("Guitar is on", &channelButton);
    add ("", &trimBar);
    add ("Buffer", &bufferButton);
    add ("Output", &outputButton);
    add ("Audio");

    caption ("Launching songs");
    add ("MIDI inputs");
    add ("Listen on", &launchChannelsButton);
    add ("Last received");
    add ("Start", &delayUp, &delayDown);
    add ("Click is on", &clickButton);
    add ("Measured", &useMeasuredButton);
    add ("To fix it");

    caption ("Expression pedal");
    add ("Pedal sends", &pedalUp, &pedalDown);
    add ("Last controller");

    caption ("Tone server");
    add ("Server", &hostButton);
    add ("Code or key", &codeButton);
    add ("Status", &syncButton);

    caption ("Library");
    add ("Folder", &reloadButton);

    inputButton.onClick = [this] { chooseInput(); };
    channelButton.onClick = [this] { chooseGuitarChannel(); };
    bufferButton.onClick = [this] { chooseBuffer(); };
    outputButton.onClick = [this] { chooseOutputMode(); };
    launchChannelsButton.onClick = [this] { chooseLaunchChannels(); };
    clickButton.onClick = [this] { chooseClickChannel(); };

    trimBar.format = [] (float v) { return juce::String (guitarrero::readings::decibels (-18.0f + 36.0f * v)); };
    trimBar.setDefaultValue (0.5f);
    trimBar.onChange = [this] (float v) { rig.setInputTrim (v); };

    for (auto* button : { &delayDown, &delayUp })
        button->getProperties().set (buttonStyle::quiet, true);
    delayDown.onClick = [this] { rig.setLaunchDelayMs (rig.launchDelayMs() - 1.0); };
    delayUp.onClick = [this] { rig.setLaunchDelayMs (rig.launchDelayMs() + 1.0); };
    delayDown.setRepeatSpeed (400, 40);
    delayUp.setRepeatSpeed (400, 40);

    for (auto* button : { &pedalDown, &pedalUp })
    {
        button->getProperties().set (buttonStyle::quiet, true);
        button->setRepeatSpeed (400, 60);
    }
    pedalDown.onClick = [this] { rig.setExpressionController (rig.expressionController() - 1); };
    pedalUp.onClick = [this] { rig.setExpressionController (rig.expressionController() + 1); };

    useMeasuredButton.onClick = [this]
    {
        // A note that arrives late is made up for by starting the song that far in.
        const auto measured = rig.audio().clickMeter().last();
        if (measured.valid)
            rig.setLaunchDelayMs (-std::round (measured.lateMs));
    };

    hostButton.onClick = [this]
    {
        ui::askForText ("Address of the Guitarrero server, e.g. studio.local, or https://203.0.113.7 on the internet",
                        sync.savedHost(), [this] (juce::String host)
        {
            rig.file()->setValue ("syncHost", host);
            refresh();
        });
    };

    codeButton.onClick = [this]
    {
        ui::askForText ("Pairing code printed by the server, or its access key", sync.savedCode(), [this] (juce::String code)
        {
            rig.file()->setValue ("syncCode", code);
            refresh();
        });
    };

    syncButton.onClick = [this] { startSync(); };

    reloadButton.getProperties().set (buttonStyle::quiet, true);
    reloadButton.onClick = [this] { reloadLibrary(); };

    viewport.setViewedComponent (content.get(), false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (8);
    addAndMakeVisible (viewport);

    rig.addChangeListener (this);
    refresh();
}

SettingsScreen::~SettingsScreen()
{
    stopTimer();
    rig.removeChangeListener (this);
}

SettingsScreen::Row& SettingsScreen::row (const juce::String& name)
{
    for (auto& r : rows)
        if (r.name == name && ! r.isCaption)
            return r;
    jassertfalse;
    return rows.front();
}

void SettingsScreen::visibilityChanged()
{
    if (isVisible())
    {
        refresh();
        startTimerHz (4);
    }
    else
    {
        stopTimer();
    }
}

void SettingsScreen::timerCallback()
{
    refresh();
}

void SettingsScreen::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (isVisible())
        refresh();
}

void SettingsScreen::refresh()
{
    auto& audio = rig.audio();
    const auto status = audio.getStatus();

    inputButton.setButtonText (audio.getInputDeviceName());
    channelButton.setButtonText ("Input " + juce::String (audio.getInputChannel() + 1));
    bufferButton.setButtonText (juce::String (status.bufferSize) + " samples");
    outputButton.setButtonText (rig.monoOutput() ? "Mono, on the left" : "Stereo");
    if (! trimBar.isBeingDragged())
        trimBar.setValue (rig.inputTrim());

    row ("Audio").reading = status.running
        ? juce::String (status.sampleRate / 1000.0, 1) + " kHz   " + juce::String (status.latencyMs, 1) + " ms round trip   "
              + juce::String (juce::roundToInt (status.cpu * 100.0)) + "% CPU"
              + (status.xruns > 0 ? "   " + juce::String (status.xruns) + " dropouts" : juce::String())
        : juce::String ("Not running");

    const auto midi = audio.getMidiInputNames();
    row ("MIDI inputs").reading = midi.isEmpty() ? juce::String ("None connected") : midi.joinIntoString (", ");

    const auto mask = rig.launchChannels();
    juce::StringArray channels;
    for (int channel = 1; channel <= 16; ++channel)
        if ((mask & (1u << (channel - 1))) != 0)
            channels.add (juce::String (channel));
    launchChannelsButton.setButtonText (channels.isEmpty() ? juce::String ("Every channel") : "Channel " + channels.joinIntoString (", "));
    row ("Last received").reading = rig.lastLaunchReceived();

    const int firstBeat = juce::roundToInt (rig.launchDelayMs());
    row ("Start").reading = firstBeat > 0 ? "after " + juce::String (firstBeat) + " ms"
                          : firstBeat < 0 ? juce::String (-firstBeat) + " ms into the song"
                          : juce::String ("at once");

    const int click = audio.getClickChannel();
    clickButton.setButtonText (click < 0 ? juce::String ("Not connected") : "Input " + juce::String (click + 1));

    auto& meter = audio.clickMeter();
    const auto measured = meter.last();
    const int late = juce::roundToInt (measured.lateMs);
    const auto tempo = ", " + juce::String (juce::roundToInt (measured.bpm)) + " bpm";
    juce::String reading, advice;
    if (click < 0)
    {
        reading = "No click input";
        advice = "Connect the click to a spare input and choose it above";
    }
    else if (meter.isWaiting())
    {
        reading = "Listening, " + juce::String (meter.clicksSoFar()) + (meter.clicksSoFar() == 1 ? " click" : " clicks");
        advice = "Keep the click running";
    }
    else if (meter.attemptCount() == 0)
    {
        reading = "Nothing yet";
        advice = "Send a song's note with its first click";
    }
    else if (! measured.valid)
    {
        reading = "No click heard";
        advice = "Check that the click reaches the input chosen above";
    }
    else if (late == 0)
    {
        reading = "On the click" + tempo;
        advice = "Nothing: the note arrives with the first click";
    }
    else
    {
        reading = juce::String (std::abs (late)) + (late > 0 ? " ms late" : " ms early") + tempo;
        advice = "Send the note " + juce::String (std::abs (late)) + (late > 0 ? " ms earlier" : " ms later") + ", or press Use it";
    }
    row ("Measured").reading = reading;
    row ("To fix it").reading = advice;
    useMeasuredButton.setEnabled (click >= 0 && ! meter.isWaiting() && measured.valid);

    row ("Pedal sends").reading = "controller " + juce::String (rig.expressionController()) + ", which moves the live tone's mod control";
    row ("Last controller").reading = rig.lastControllerReceived();

    hostButton.setButtonText (sync.savedHost().isEmpty() ? juce::String ("Set address") : sync.savedHost());
    // An access key is a password: show only enough of it to tell which one it is.
    const auto code = sync.savedCode();
    codeButton.setButtonText (code.isEmpty() ? juce::String ("Set code")
                              : guitarrero::isPairingCode (code.toStdString()) ? code
                              : "Access key ending " + code.getLastCharacters (5));
    syncButton.setEnabled (! sync.isSyncing() && ! sync.isHeld() && sync.savedHost().isNotEmpty() && sync.savedCode().isNotEmpty());
    syncButton.setButtonText (sync.isHeld() ? "Held in live mode" : sync.isSyncing() ? "Syncing" : "Sync now");
    row ("Status").reading = sync.isSyncing() && syncStatus.isNotEmpty() ? syncStatus
                           : sync.savedHost().isEmpty() ? juce::String ("Enter the address and the code or key the server prints")
                           : sync.lastOutcome().isNotEmpty() ? sync.lastOutcome() + ". Syncs by itself while nothing is playing"
                           : juce::String ("Syncs by itself while nothing is playing");

    row ("Folder").reading = library.root().getFullPathName();

    content->repaint();
}

void askHowToStartSyncing (const SyncService::Outcome& outcome, std::function<void (guitarrero::SyncStart)> chosen)
{
    const auto count = [] (int n) { return juce::String (n) + (n == 1 ? " file" : " files"); };
    const auto& difference = outcome.difference;
    juce::StringArray differs;
    if (difference.onlyHere > 0)    differs.add (count (difference.onlyHere) + " only on this device");
    if (difference.onlyOnHost > 0)  differs.add (count (difference.onlyOnHost) + " only on the server");
    if (difference.different > 0)   differs.add (count (difference.different) + " different on each");

    const auto message = "This device and the server each have a library, and they differ: " + differs.joinIntoString (", ") + ".\n\n"
                         "Send this library: the server becomes a copy of this device.\n"
                         "Take the server's: this device becomes a copy of the server.\n"
                         "Keep both: the two are put together; where a file differs, the newer edit wins.\n\n"
                         "Nothing is lost: removed files wait in the trash and replaced ones under .guitarrero/conflicts. "
                         "You are asked only this once for this server.";

    const auto options = juce::MessageBoxOptions()
                             .withIconType (juce::MessageBoxIconType::NoIcon)
                             .withTitle ("First sync with this server")
                             .withMessage (message)
                             .withButton ("Send this library", 1)
                             .withButton ("Take the server's", 2)
                             .withButton ("Keep both", 3)
                             .withButton ("Cancel", 0);

    juce::AlertWindow::showAsync (options, [chosen = std::move (chosen)] (int result)
    {
        if (! chosen || result == 0)
            return;
        chosen (result == 1 ? guitarrero::SyncStart::sendThisLibrary
              : result == 2 ? guitarrero::SyncStart::takeServers
                            : guitarrero::SyncStart::merge);
    });
}

void SettingsScreen::startSync (std::optional<guitarrero::SyncStart> start)
{
    syncStatus = "Connecting";
    juce::Component::SafePointer<SettingsScreen> safe (this);
    sync.syncWith (sync.savedHost(), sync.savedCode(),
                   [safe] (const juce::String& line)
                   {
                       if (safe != nullptr)
                       {
                           safe->syncStatus = line;
                           safe->refresh();
                       }
                   },
                   [safe] (SyncService::Outcome outcome)
                   {
                       if (safe == nullptr)
                           return;
                       safe->syncStatus = outcome.message;
                       safe->refresh();
                       if (outcome.needsStartChoice)
                           askHowToStartSyncing (outcome, [safe] (guitarrero::SyncStart chosen)
                           {
                               if (safe != nullptr)
                                   safe->startSync (chosen);
                           });
                   },
                   start);
    refresh();
}

void SettingsScreen::chooseInput()
{
    juce::PopupMenu menu;
    const auto devices = rig.audio().getInputDevices();
    for (int i = 0; i < (int) devices.size(); ++i)
        menu.addItem (i + 1, devices[(size_t) i].name, true, devices[(size_t) i].selected);
    if (devices.empty())
        menu.addItem (-1, "No inputs found: check the cable and the interface's power", false);

    juce::Component::SafePointer<SettingsScreen> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (inputButton), [safe, devices] (int result)
    {
        if (safe != nullptr && result > 0)
            safe->rig.setInputDevice (devices[(size_t) result - 1].id);
    });
}

void SettingsScreen::chooseGuitarChannel()
{
    juce::PopupMenu menu;
    const int count = juce::jmax (1, rig.audio().getStatus().numInputs);
    for (int i = 0; i < count; ++i)
        menu.addItem (i + 1, "Input " + juce::String (i + 1), true, i == rig.audio().getInputChannel());

    juce::Component::SafePointer<SettingsScreen> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (channelButton), [safe] (int result)
    {
        if (safe != nullptr && result > 0)
            safe->rig.setGuitarChannel (result - 1);
    });
}

void SettingsScreen::chooseBuffer()
{
    juce::PopupMenu menu;
    for (int size : { 32, 64, 128, 256, 512 })
        menu.addItem (size, juce::String (size) + " samples", true, size == rig.audio().getBufferSize());

    juce::Component::SafePointer<SettingsScreen> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (bufferButton), [safe] (int result)
    {
        if (safe != nullptr && result > 0)
            safe->rig.setBufferSize (result);
    });
}

void SettingsScreen::chooseOutputMode()
{
    juce::PopupMenu menu;
    menu.addItem (1, "Stereo", true, ! rig.monoOutput());
    menu.addItem (2, "Mono, on the left", true, rig.monoOutput());

    juce::Component::SafePointer<SettingsScreen> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (outputButton), [safe] (int result)
    {
        if (safe != nullptr && result > 0)
            safe->rig.setMonoOutput (result == 2);
    });
}

void SettingsScreen::chooseLaunchChannels()
{
    juce::PopupMenu menu;
    const auto mask = rig.launchChannels();
    menu.addItem (100, "Every channel", true, mask == 0);
    menu.addSeparator();
    for (int channel = 1; channel <= 16; ++channel)
        menu.addItem (channel, "Channel " + juce::String (channel), true, (mask & (1u << (channel - 1))) != 0);

    juce::Component::SafePointer<SettingsScreen> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (launchChannelsButton), [safe] (int result)
    {
        if (safe == nullptr || result <= 0)
            return;
        // Picking a channel adds it to, or takes it out of, the ones listened to.
        const auto current = safe->rig.launchChannels();
        safe->rig.setLaunchChannels (result == 100 ? 0u : current ^ (1u << (result - 1)));
    });
}

void SettingsScreen::chooseClickChannel()
{
    juce::PopupMenu menu;
    const int current = rig.audio().getClickChannel();
    const int count = juce::jmax (1, rig.audio().getStatus().numInputs);
    menu.addItem (1, "Not connected", true, current < 0);
    for (int i = 0; i < count; ++i)
        menu.addItem (i + 2, "Input " + juce::String (i + 1), i != rig.audio().getInputChannel(), i == current);

    juce::Component::SafePointer<SettingsScreen> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (clickButton), [safe] (int result)
    {
        if (safe != nullptr && result > 0)
            safe->rig.setClickChannel (result - 2);
    });
}

void SettingsScreen::resized()
{
    viewport.setBounds (getLocalBounds().withTrimmedTop (ui::cornerHeight));
    content->layout (juce::jmax (200, getWidth() - 12));
}
