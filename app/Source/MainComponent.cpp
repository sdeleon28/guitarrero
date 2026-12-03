#include "MainComponent.h"

#include "ui/LaunchFlashOverlay.h"
#include "ui/MixScreen.h"
#include "ui/PerformScreen.h"
#include "ui/SetlistsScreen.h"
#include "ui/SettingsScreen.h"
#include "ui/SongScreen.h"
#include "ui/TonesScreen.h"
#include "ui/TunerScreen.h"
#include "ui/Widgets.h"

namespace
{
    const char* const screenNames[] = { "Play", "Mix", "Song", "Setlists", "Tones", "Tuner", "Settings" };
    constexpr int railWidth = 76;
}

/// Covers the app while the library catches up with the server, so the player
/// starts from the latest of everything. It shows only if that takes a moment,
/// and can be skipped: the sync carries on behind.
class MainComponent::CatchUpOverlay final : public juce::Component
{
public:
    explicit CatchUpOverlay (SyncService& syncToUse) : sync (syncToUse)
    {
        skipButton.onClick = [this] { sync.skipCatchUp(); };
        addAndMakeVisible (skipButton);
        setWantsKeyboardFocus (true);
    }

    void update()
    {
        const auto line = sync.catchUpProgress();
        if (line != progress)
        {
            progress = line;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::background.withAlpha (0.92f));
        g.setColour (theme::surface);
        g.fillRoundedRectangle (card.toFloat(), theme::corner);

        auto text = card.reduced (20, 18);
        g.setColour (theme::text);
        g.setFont (theme::font (18.0f, true));
        g.drawText ("Syncing with the server", text.removeFromTop (26), juce::Justification::centredLeft);
        g.setColour (theme::dim);
        g.setFont (theme::font (14.0f));
        g.drawFittedText (progress, text.removeFromTop (40), juce::Justification::centredLeft, 2);
    }

    void resized() override
    {
        card = getLocalBounds().withSizeKeepingCentre (juce::jmin (420, getWidth() - 40), 150);
        skipButton.setBounds (card.reduced (20, 18).removeFromBottom (36).removeFromRight (96));
    }

    // Nothing reaches the app underneath, the space bar's play included.
    bool keyPressed (const juce::KeyPress&) override { return true; }

private:
    SyncService& sync;
    juce::TextButton skipButton { "Skip" };
    juce::Rectangle<int> card;
    juce::String progress;
};

MainComponent::MainComponent (Controller& controllerToUse, SyncService& syncToUse, const juce::String& startupError)
    : controller (controllerToUse), sync (syncToUse), notice (startupError)
{
    setLookAndFeel (&lookAndFeel);
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);

    auto performScreen = std::make_unique<PerformScreen> (controller, [this] { showScreen (mix); });
    perform = performScreen.get();
    screens[play] = std::move (performScreen);
    screens[mix] = std::make_unique<MixScreen> (controller);
    screens[song] = std::make_unique<SongScreen> (controller);
    screens[setlists] = std::make_unique<SetlistsScreen> (controller, [this] { showScreen (play); });
    screens[tones] = std::make_unique<TonesScreen> (controller);
    screens[tuner] = std::make_unique<TunerScreen> (controller.rigSettings());
    screens[settings] = std::make_unique<SettingsScreen> (controller.rigSettings(), controller.library(),
                                                          [this] { controller.reloadLibrary(); }, sync);

    for (int i = 0; i < numScreens; ++i)
    {
        auto& button = railButtons[(size_t) i];
        button.setButtonText (screenNames[i]);
        button.getProperties().set (buttonStyle::quiet, true);
        button.onClick = [this, i] { showScreen ((Screen) i); };
        addAndMakeVisible (button);
        addChildComponent (*screens[(size_t) i]);
    }

    // The kill switch for feedback: it silences the guitar and leaves the backing playing.
    // The app starts muted whatever the input is.
    muteButton.getProperties().set (buttonStyle::danger, true);
    muteButton.onClick = [this]
    {
        controller.audio().setMuted (! controller.audio().isMuted());
        showMuteState();
    };
    addAndMakeVisible (muteButton);
    showMuteState();

    // Edits are kept until saved, here or with Cmd-S.
    saveButton.onClick = [this]
    {
        controller.save();
        showSaveState();
    };
    addAndMakeVisible (saveButton);
    showSaveState();

    launchFlash = std::make_unique<LaunchFlashOverlay> (controller);
    addChildComponent (*launchFlash);

    catchUpOverlay = std::make_unique<CatchUpOverlay> (sync);
    addChildComponent (*catchUpOverlay);

    setSize (980, 452);
    showScreen (play);
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    stopTimer();
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

MainComponent::Screen MainComponent::screenNamed (const juce::String& name)
{
    for (int i = 0; i < numScreens; ++i)
        if (name.equalsIgnoreCase (screenNames[i]))
            return (Screen) i;
    return play;
}

void MainComponent::showScreen (Screen screen)
{
    // Leaving the tone library gives the borrowed slot back to the song.
    if (current == tones && screen != tones)
        controller.tones().endAudition();

    // The tuner silences the guitar only while it is on screen.
    controller.tones().setTuning (screen == tuner);

    current = screen;
    for (int i = 0; i < numScreens; ++i)
    {
        screens[(size_t) i]->setVisible (i == screen);
        railButtons[(size_t) i].setToggleState (i == screen, juce::dontSendNotification);
    }
    resized();
}

void MainComponent::previewLaunchFlash (double beat)
{
    launchFlash->preview (beat);
}

void MainComponent::timerCallback()
{
    if (current == play && perform != nullptr)
        perform->tick();

    // The app mutes itself when the input changes.
    if (muteButton.getToggleState() != controller.audio().isMuted())
        showMuteState();
    if (saveButton.getToggleState() != controller.hasUnsavedChanges())
        showSaveState();
    showCatchUp();
}

void MainComponent::showCatchUp()
{
    // A quick look at the server that finds nothing to do does not flash past.
    const bool show = sync.isCatchingUp() && sync.catchUpSeconds() > 0.4;
    if (show != catchUpOverlay->isVisible())
    {
        catchUpOverlay->setVisible (show);
        if (show)
        {
            catchUpOverlay->toFront (true);
            catchUpOverlay->grabKeyboardFocus();
        }
    }
    if (show)
        catchUpOverlay->update();

    // The first time with a server whose library differs, ask how to start.
    if (const auto outcome = sync.takeCatchUpOutcome(); outcome.has_value() && outcome->needsStartChoice)
    {
        juce::Component::SafePointer<MainComponent> safe (this);
        askHowToStartSyncing (*outcome, [safe] (guitarrero::SyncStart start)
        {
            if (safe != nullptr)
                safe->sync.catchUp (start);
        });
    }
}

void MainComponent::showSaveState()
{
    const bool unsaved = controller.hasUnsavedChanges();
    saveButton.setToggleState (unsaved, juce::dontSendNotification);
    saveButton.setButtonText (unsaved ? "Save" : "Saved");
    saveButton.getProperties().set (buttonStyle::quiet, ! unsaved);
    saveButton.getProperties().set (buttonStyle::dimmed, ! unsaved);
    saveButton.repaint();
}

void MainComponent::showMuteState()
{
    const bool muted = controller.audio().isMuted();
    muteButton.setToggleState (muted, juce::dontSendNotification);
    muteButton.setButtonText (muted ? "Muted" : "Mute");
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);

    if (notice.isNotEmpty())
    {
        g.setColour (theme::surface);
        g.fillRoundedRectangle (noticeArea.toFloat(), theme::corner);
        g.setColour (theme::warning);
        g.setFont (theme::font (14.0f));
        g.drawFittedText (notice, noticeArea.reduced (12, 0), juce::Justification::centredLeft, 2);
    }
}

void MainComponent::resized()
{
    auto area = ui::safeArea (*this).reduced (10, 8);

    auto rail = area.removeFromLeft (railWidth);
    area.removeFromLeft (12);
    const int buttonHeight = juce::jmin (44, (rail.getHeight() - theme::gap * (numScreens - 1)) / numScreens);
    for (auto& button : railButtons)
    {
        button.setBounds (rail.removeFromTop (buttonHeight));
        rail.removeFromTop (theme::gap);
    }

    if (notice.isNotEmpty())
    {
        noticeArea = area.removeFromTop (40);
        area.removeFromTop (theme::gap);
    }

    muteButton.setBounds (area.getRight() - ui::muteWidth, area.getY(), ui::muteWidth, ui::muteHeight);
    muteButton.toFront (false);
    saveButton.setBounds (muteButton.getX() - 6 - ui::saveWidth, area.getY(), ui::saveWidth, ui::muteHeight);
    saveButton.toFront (false);

    for (auto& screen : screens)
        if (screen != nullptr)
            screen->setBounds (area);

    if (launchFlash != nullptr)
        launchFlash->setBounds (getLocalBounds());
    if (catchUpOverlay != nullptr)
        catchUpOverlay->setBounds (getLocalBounds());
}

bool MainComponent::keyPressed (const juce::KeyPress& key)
{
    // Keys nobody focused took reach the window, which hands them to the Play screen.
    return current == play && perform != nullptr && perform->keyPressed (key);
}
