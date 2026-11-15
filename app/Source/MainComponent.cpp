#include "MainComponent.h"

#include "ui/MixScreen.h"
#include "ui/PerformScreen.h"
#include "ui/SetlistsScreen.h"
#include "ui/SettingsScreen.h"
#include "ui/TonesScreen.h"
#include "ui/TunerScreen.h"
#include "ui/Widgets.h"

namespace
{
    const char* const screenNames[] = { "Play", "Mix", "Setlists", "Tones", "Tuner", "Settings" };
    constexpr int railWidth = 76;
}

MainComponent::MainComponent (Controller& controllerToUse, SyncService& syncToUse, const juce::String& startupError)
    : controller (controllerToUse), sync (syncToUse), notice (startupError)
{
    setLookAndFeel (&lookAndFeel);
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);

    auto performScreen = std::make_unique<PerformScreen> (controller, [this] { showScreen (mix); });
    perform = performScreen.get();
    screens[play] = std::move (performScreen);
    screens[mix] = std::make_unique<MixScreen> (controller);
    screens[setlists] = std::make_unique<SetlistsScreen> (controller, [this] { showScreen (play); });
    screens[tones] = std::make_unique<TonesScreen> (controller);
    screens[tuner] = std::make_unique<TunerScreen> (controller);
    screens[settings] = std::make_unique<SettingsScreen> (controller, sync);

    for (int i = 0; i < numScreens; ++i)
    {
        auto& button = railButtons[(size_t) i];
        button.setButtonText (screenNames[i]);
        button.getProperties().set (buttonStyle::quiet, true);
        button.onClick = [this, i] { showScreen ((Screen) i); };
        addAndMakeVisible (button);
        addChildComponent (*screens[(size_t) i]);
    }

    // With the phone's own microphone as input, monitoring through the speaker
    // would howl, so the output starts muted until the player says otherwise.
    if (notice.isEmpty() && controller.audio().isMuted())
    {
        notice = "Using the built-in microphone, so the output is muted to avoid feedback.";
        noticeButton.setButtonText ("Unmute");
        noticeButton.onClick = [this]
        {
            controller.audio().setMuted (false);
            notice.clear();
            noticeButton.setVisible (false);
            resized();
            repaint();
        };
        addAndMakeVisible (noticeButton);
    }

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
        controller.endAudition();

    // The tuner silences the guitar only while it is on screen.
    controller.setTuning (screen == tuner);

    current = screen;
    for (int i = 0; i < numScreens; ++i)
    {
        screens[(size_t) i]->setVisible (i == screen);
        railButtons[(size_t) i].setToggleState (i == screen, juce::dontSendNotification);
    }
    resized();
}

void MainComponent::timerCallback()
{
    if (current == play && perform != nullptr)
        perform->tick();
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
        g.drawFittedText (notice, noticeArea.reduced (12, 0).withTrimmedRight (noticeButton.isVisible() ? 96 : 0),
                          juce::Justification::centredLeft, 2);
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
        noticeButton.setBounds (noticeArea.removeFromRight (96).reduced (8, 6));
        noticeArea = noticeArea.getUnion (noticeButton.getBounds().expanded (8, 6));
        area.removeFromTop (theme::gap);
    }

    for (auto& screen : screens)
        if (screen != nullptr)
            screen->setBounds (area);
}
