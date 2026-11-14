#include "MainComponent.h"

using namespace divague;

namespace
{
    const char* const cabNames[] = { "MESA OS 4x12", "V30 STUDIO MIX", "BOGREN RHYTHM", "BOGREN CLEAN" };
    constexpr int numCabs = 4;
    const int bufferSizes[] = { 32, 64, 128, 256 };
}

//==============================================================================
Knob::Knob (const juce::String& name, Param p) : param (p), title (name)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    slider.setRange (0.0, 1.0);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    slider.setMouseDragSensitivity (220);
    addAndMakeVisible (slider);
}

void Knob::resized()
{
    // Square dial with the name directly underneath, the pair centred vertically.
    const int labelHeight = juce::jmin (18, getHeight() / 4);
    const int dial = juce::jmin (getWidth(), getHeight() - labelHeight);
    const int top = (getHeight() - dial - labelHeight) / 2;
    slider.setBounds ((getWidth() - dial) / 2, top, dial, dial);
}

void Knob::paint (juce::Graphics& g)
{
    const int labelHeight = juce::jmin (18, getHeight() / 4);
    g.setFont (DivagueLookAndFeel::font (juce::jmin (12.5f, (float) labelHeight * 0.8f)));
    g.setColour (slider.isEnabled() ? palette::text.withAlpha (0.85f) : palette::dimText.withAlpha (0.5f));
    g.drawFittedText (title, 0, slider.getBottom(), getWidth(), labelHeight, juce::Justification::centred, 1, 0.7f);
}

//==============================================================================
void LevelMeter::setLevel (float linearPeak)
{
    const float db = juce::Decibels::gainToDecibels (linearPeak, -60.0f);
    const float target = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
    display = target > display ? target : display + 0.25f * (target - display);
    if (linearPeak >= 0.98f)
        clipHold = 30;
    else if (clipHold > 0)
        --clipHold;
    repaint();
}

void LevelMeter::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds();
    g.setFont (DivagueLookAndFeel::font (10.5f));
    g.setColour (palette::dimText);
    g.drawText (title, bounds.removeFromLeft (26), juce::Justification::centredLeft);

    const auto bar = bounds.toFloat().withSizeKeepingCentre ((float) bounds.getWidth(), 6.0f);
    g.setColour (palette::track);
    g.fillRoundedRectangle (bar, 3.0f);
    g.setColour (clipHold > 0 ? palette::danger : accent);
    g.fillRoundedRectangle (bar.withWidth (juce::jmax (0.0f, bar.getWidth() * display)), 3.0f);
}

//==============================================================================
MainComponent::MainComponent (AudioHost& h, AppState& s, const juce::String& startupError)
    : host (h), state (s), errorText (startupError)
{
    setLookAndFeel (&lookAndFeel);
    setOpaque (true);

    for (int m = 0; m < numModes; ++m)
    {
        auto& b = modeButtons[(size_t) m];
        b.setButtonText (modeInfo ((Mode) m).name);
        b.setColour (juce::TextButton::buttonOnColourId, palette::accentForMode (m));
        b.onClick = [this, m]
        {
            state.setMode ((Mode) m);
            refreshFromState();
        };
        addAndMakeVisible (b);
    }

    voicingButton.onClick = [this]
    {
        state.setVoicing ((state.voicing() + 1) % voicingsPerMode);
        refreshFromState();
    };
    cabButton.onClick = [this]
    {
        state.setCab ((state.cab() + 1) % numCabs);
        refreshFromState();
    };
    muteButton.onClick = [this]
    {
        host.setMuted (! host.isMuted());
        refreshFromState();
    };
    muteButton.setColour (juce::TextButton::buttonOnColourId, palette::danger);
    deviceButton.onClick = [this] { showDeviceMenu(); };
    inputButton.onClick = [this]
    {
        const int inputs = juce::jmax (1, host.getStatus().numInputs);
        state.setInputChannel ((state.inputChannel() + 1) % inputs);
        host.setInputChannel (state.inputChannel());
        refreshFromState();
    };
    bufferButton.onClick = [this]
    {
        const int current = host.getBufferSize();
        int next = bufferSizes[0];
        for (int size : bufferSizes)
            if (size > current) { next = size; break; }
        state.setBufferSize (next);
        host.setBufferSize (next);
        refreshFromState();
    };
    resetButton.setButtonText ("RESET");
    resetButton.onClick = [this]
    {
        state.resetCurrentMode();
        refreshFromState();
    };

    for (auto* b : { &voicingButton, &cabButton, &muteButton, &deviceButton, &inputButton, &bufferButton, &resetButton })
        addAndMakeVisible (*b);

    // Amp row
    addKnob ("GATE", Param::gate);
    addAndMakeVisible (styleToggle (boostToggle, Param::boostOn));
    addKnob ("DRIVE", Param::boostDrive);
    addKnob ("TONE", Param::boostTone);
    addKnob ("LEVEL", Param::boostLevel);
    addKnob ("GAIN", Param::gain);
    addKnob ("BASS", Param::bass);
    addKnob ("MID", Param::mid);
    addKnob ("TREBLE", Param::treble);
    addKnob ("PRESENCE", Param::presence);
    addKnob ("MASTER", Param::master);

    // Effects row
    addKnob ("INPUT", Param::inputTrim);
    addAndMakeVisible (styleToggle (cabToggle, Param::cabOn));
    addAndMakeVisible (styleToggle (delayToggle, Param::delayOn));
    addKnob ("TIME", Param::delayTime);
    addKnob ("REPEATS", Param::delayFeedback);
    addKnob ("MIX", Param::delayMix);
    addAndMakeVisible (styleToggle (reverbToggle, Param::reverbOn));
    addKnob ("DECAY", Param::reverbDecay);
    addKnob ("MIX", Param::reverbMix);

    addAndMakeVisible (inputMeter);
    addAndMakeVisible (outputMeter);

    statusLabel.setFont (DivagueLookAndFeel::font (11.0f, false));
    statusLabel.setColour (juce::Label::textColourId, palette::dimText);
    statusLabel.setJustificationType (juce::Justification::centredRight);
    statusLabel.setMinimumHorizontalScale (0.7f);
    addAndMakeVisible (statusLabel);

    host.setInputChannel (state.inputChannel());
    refreshFromState();
    setSize (932, 430);
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    setLookAndFeel (nullptr);
}

Knob& MainComponent::addKnob (const juce::String& name, Param p)
{
    auto* knob = knobs.add (new Knob (name, p));
    knob->slider.onValueChange = [this, knob] { state.set (knob->param, (float) knob->slider.getValue()); };
    addAndMakeVisible (knob);
    return *knob;
}

juce::TextButton& MainComponent::styleToggle (juce::TextButton& b, Param p)
{
    b.setClickingTogglesState (true);
    b.onClick = [this, &b, p]
    {
        state.set (p, b.getToggleState() ? 1.0f : 0.0f);
        updateEnablement();
    };
    return b;
}

void MainComponent::refreshFromState()
{
    const int mode = (int) state.mode();
    lookAndFeel.setAccent (palette::accentForMode (mode));
    inputMeter.setAccent (lookAndFeel.getAccent());
    outputMeter.setAccent (lookAndFeel.getAccent());

    for (int m = 0; m < numModes; ++m)
        modeButtons[(size_t) m].setToggleState (m == mode, juce::dontSendNotification);

    for (auto* knob : knobs)
    {
        knob->slider.setValue (state.get (knob->param), juce::dontSendNotification);
        knob->slider.setDoubleClickReturnValue (true, state.defaultFor (knob->param));
    }

    boostToggle.setToggleState (state.get (Param::boostOn) > 0.5f, juce::dontSendNotification);
    cabToggle.setToggleState (state.get (Param::cabOn) > 0.5f, juce::dontSendNotification);
    delayToggle.setToggleState (state.get (Param::delayOn) > 0.5f, juce::dontSendNotification);
    reverbToggle.setToggleState (state.get (Param::reverbOn) > 0.5f, juce::dontSendNotification);

    voicingButton.setButtonText (modeInfo (state.mode()).voicingNames[state.voicing()]);
    cabButton.setButtonText (cabNames[juce::jlimit (0, numCabs - 1, state.cab())]);
    muteButton.setButtonText (host.isMuted() ? "MUTED" : "MUTE");
    muteButton.setToggleState (host.isMuted(), juce::dontSendNotification);
    deviceButton.setButtonText (host.getInputDeviceName());
    inputButton.setButtonText ("IN " + juce::String (host.getInputChannel() + 1));
    bufferButton.setButtonText (juce::String (host.getBufferSize()) + " SMP");

    updateEnablement();
    repaint();
}

void MainComponent::updateEnablement()
{
    const auto enable = [this] (Param p, bool on)
    {
        for (auto* knob : knobs)
            if (knob->param == p)
            {
                knob->slider.setEnabled (on);
                knob->repaint();
            }
    };

    const bool boostOn = state.get (Param::boostOn) > 0.5f;
    for (auto p : { Param::boostDrive, Param::boostTone, Param::boostLevel })
        enable (p, boostOn);
    const bool delayOn = state.get (Param::delayOn) > 0.5f;
    for (auto p : { Param::delayTime, Param::delayFeedback, Param::delayMix })
        enable (p, delayOn);
    const bool reverbOn = state.get (Param::reverbOn) > 0.5f;
    for (auto p : { Param::reverbDecay, Param::reverbMix })
        enable (p, reverbOn);
    cabButton.setEnabled (state.get (Param::cabOn) > 0.5f);
}

void MainComponent::timerCallback()
{
    inputMeter.setLevel (host.engine().readInputPeak());
    outputMeter.setLevel (host.engine().readOutputPeak());

    if (++statusCounter % 10 != 0)
        return;

    if (errorText.isNotEmpty())
    {
        statusLabel.setColour (juce::Label::textColourId, palette::danger);
        statusLabel.setText (errorText, juce::dontSendNotification);
        return;
    }

    const auto status = host.getStatus();
    juce::String text;
    auto colour = palette::dimText;

    if (! status.running)
    {
        text = "No audio device";
        colour = palette::danger;
    }
    else
    {
        text << status.deviceName << "  |  " << juce::String (status.sampleRate / 1000.0, 1) << " kHz  |  "
             << juce::String (status.latencyMs + 2000.0 * status.bufferSize / status.sampleRate, 1) << " ms  |  CPU "
             << juce::String (juce::roundToInt (status.cpu * 100.0)) << "%";

        if (std::abs (status.sampleRate - 48000.0) > 1.0)
        {
            text = "Set the interface to 48 kHz for accurate tone  |  " + text;
            colour = palette::warning;
        }
        else if (host.isMuted() && host.isUsingBuiltInMic())
        {
            text = "Built-in mic: plug in your interface, then unmute  |  " + text;
            colour = palette::warning;
        }
    }

    statusLabel.setColour (juce::Label::textColourId, colour);
    statusLabel.setText (text, juce::dontSendNotification);

    const auto bufferText = juce::String (host.getBufferSize()) + " SMP";
    if (bufferButton.getButtonText() != bufferText || deviceButton.getButtonText() != host.getInputDeviceName())
        refreshFromState();
}

void MainComponent::showDeviceMenu()
{
    const auto devices = host.getInputDevices();
    juce::PopupMenu menu;
    menu.setLookAndFeel (&lookAndFeel);
    menu.addSectionHeader ("AUDIO INPUT");

    for (size_t i = 0; i < devices.size(); ++i)
    {
        auto text = devices[i].name;
        if (devices[i].channels > 0)
            text << "  (" << devices[i].channels << " in)";
        menu.addItem ((int) i + 1, text, true, devices[i].selected);
    }

    if (devices.size() < 2)
        menu.addItem (1000, "No other inputs found - check the cable and interface power", false, false);

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (deviceButton).withParentComponent (this)
                            .withStandardItemHeight (40).withMinimumWidth (240),
                        [safe = juce::Component::SafePointer<MainComponent> (this), devices] (int result)
    {
        if (safe == nullptr || result < 1 || result > (int) devices.size())
            return;

        const auto& chosen = devices[(size_t) result - 1];
        const auto error = safe->host.selectInputDevice (chosen.id);
        if (error.isEmpty())
        {
            safe->state.setInputDevice (chosen.id);
            if (safe->errorText.startsWith ("Could not switch"))
                safe->errorText.clear();
        }
        else
            safe->errorText = "Could not switch input: " + error;
        safe->refreshFromState();
    });
}

juce::Rectangle<int> MainComponent::safeBounds() const
{
    auto bounds = getLocalBounds();
    if (auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds()))
        bounds = display->safeAreaInsets.subtractedFrom (bounds);
    return bounds.reduced (10, 8);
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (palette::background);

    for (const auto& panel : { ampPanel, fxPanel })
    {
        g.setColour (palette::panel);
        g.fillRoundedRectangle (panel.toFloat(), 14.0f);
        g.setColour (palette::panelEdge);
        g.drawRoundedRectangle (panel.toFloat().reduced (0.5f), 14.0f, 1.0f);
    }

    // Accent line along the top of the amp panel
    g.setColour (lookAndFeel.getAccent());
    g.fillRoundedRectangle (ampPanel.toFloat().removeFromTop (3.0f).reduced (18.0f, 0.0f), 1.5f);

    auto header = safeBounds().removeFromTop (40);
    g.setFont (DivagueLookAndFeel::font (22.0f));
    g.setColour (palette::text);
    g.drawText ("DIVAGUE", header.removeFromLeft (120), juce::Justification::centredLeft);
}

void MainComponent::resized()
{
    auto area = safeBounds();

    // Header: logo, modes, voicing, meters, mute
    auto header = area.removeFromTop (40);
    header.removeFromLeft (120);
    muteButton.setBounds (header.removeFromRight (76).reduced (0, 4));
    header.removeFromRight (10);
    auto meters = header.removeFromRight (juce::jmin (150, header.getWidth() / 5));
    inputMeter.setBounds (meters.removeFromTop (meters.getHeight() / 2));
    outputMeter.setBounds (meters);
    header.removeFromRight (12);
    voicingButton.setBounds (header.removeFromRight (84).reduced (0, 4));
    header.removeFromRight (12);
    const int modeWidth = juce::jmin (130, header.getWidth() / 3);
    for (auto& b : modeButtons)
        b.setBounds (header.removeFromLeft (modeWidth).reduced (3, 4));

    // Footer: status and device controls
    auto footer = area.removeFromBottom (30);
    resetButton.setBounds (footer.removeFromLeft (70).reduced (0, 3));
    footer.removeFromLeft (8);
    deviceButton.setBounds (footer.removeFromLeft (150).reduced (0, 3));
    footer.removeFromLeft (8);
    inputButton.setBounds (footer.removeFromLeft (58).reduced (0, 3));
    footer.removeFromLeft (8);
    bufferButton.setBounds (footer.removeFromLeft (78).reduced (0, 3));
    statusLabel.setBounds (footer);

    area.removeFromTop (6);
    area.removeFromBottom (6);
    const int gap = 8;
    ampPanel = area.removeFromTop ((area.getHeight() - gap) * 56 / 100);
    area.removeFromTop (gap);
    fxPanel = area;

    const auto knobFor = [this] (Param p, int occurrence = 0) -> Knob*
    {
        for (auto* k : knobs)
            if (k->param == p && occurrence-- == 0)
                return k;
        return nullptr;
    };

    // Amp row: gate | boost toggle + 3 knobs | 6 amp knobs
    {
        auto row = ampPanel.reduced (12, 10);
        row.removeFromTop (4);
        const int unit = row.getWidth() / 11;
        knobFor (Param::gate)->setBounds (row.removeFromLeft (unit).reduced (4, 0));
        boostToggle.setBounds (row.removeFromLeft (unit).withSizeKeepingCentre (unit - 12, 34));
        for (auto p : { Param::boostDrive, Param::boostTone, Param::boostLevel })
            knobFor (p)->setBounds (row.removeFromLeft (unit).reduced (7, 8));
        const int ampUnit = row.getWidth() / 6;
        for (auto p : { Param::gain, Param::bass, Param::mid, Param::treble, Param::presence, Param::master })
            knobFor (p)->setBounds (row.removeFromLeft (ampUnit).reduced (2, 0));
    }

    // Effects row: input | cab | delay | reverb
    {
        auto row = fxPanel.reduced (12, 8);
        const int unit = row.getWidth() / 10;
        knobFor (Param::inputTrim)->setBounds (row.removeFromLeft (unit).reduced (4, 0));

        auto cabArea = row.removeFromLeft (unit * 2).reduced (8, 0);
        const int buttonHeight = juce::jmin (32, cabArea.getHeight() / 2 - 3);
        auto cabStack = cabArea.withSizeKeepingCentre (cabArea.getWidth(), buttonHeight * 2 + 6);
        cabToggle.setBounds (cabStack.removeFromTop (buttonHeight));
        cabStack.removeFromTop (6);
        cabButton.setBounds (cabStack);

        delayToggle.setBounds (row.removeFromLeft (unit).withSizeKeepingCentre (unit - 10, buttonHeight));
        for (auto p : { Param::delayTime, Param::delayFeedback, Param::delayMix })
            knobFor (p)->setBounds (row.removeFromLeft (unit).reduced (4, 0));

        reverbToggle.setBounds (row.removeFromLeft (unit).withSizeKeepingCentre (unit - 10, buttonHeight));
        for (auto p : { Param::reverbDecay, Param::reverbMix })
            knobFor (p)->setBounds (row.removeFromLeft (unit).reduced (4, 0));
    }
}
