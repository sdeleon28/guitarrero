#include "TunerScreen.h"

namespace
{
    constexpr double inTuneCents = 3.0;
}

TunerScreen::TunerScreen (Controller& controllerToUse) : controller (controllerToUse)
{
    for (auto* button : { &referenceDown, &referenceUp })
    {
        button->getProperties().set (buttonStyle::quiet, true);
        button->setRepeatSpeed (400, 80);
        addAndMakeVisible (button);
    }

    const auto step = [this] (double hz)
    {
        auto& tuner = controller.audio().tuner();
        const double reference = juce::jlimit (415.0, 466.0, tuner.getReference() + hz);
        tuner.setReference (reference);
        if (auto* settings = controller.settings())
            settings->setValue ("tunerReference", reference);
        repaint();
    };
    referenceDown.onClick = [step] { step (-1.0); };
    referenceUp.onClick = [step] { step (1.0); };

    if (auto* settings = controller.settings())
        controller.audio().tuner().setReference (settings->getDoubleValue ("tunerReference", 440.0));
}

void TunerScreen::visibilityChanged()
{
    if (isVisible())
        startTimerHz (20);
    else
        stopTimer();
}

void TunerScreen::timerCallback()
{
    const auto reading = controller.audio().tuner().read();

    if (reading.valid)
    {
        // Glide the needle rather than letting it jitter; jump when the note changes.
        smoothedCents = shown.valid && shown.midiNote == reading.midiNote ? smoothedCents + 0.35 * (reading.cents - smoothedCents)
                                                                         : reading.cents;
        shown = reading;
        quietTicks = 0;
    }
    else if (++quietTicks > 12)
    {
        // Hold the last note for a moment after the string dies away.
        shown = {};
    }
    repaint();
}

void TunerScreen::paint (juce::Graphics& g)
{
    auto area = getLocalBounds();
    area.removeFromBottom (48);

    const bool inTune = shown.valid && std::abs (smoothedCents) <= inTuneCents;
    const auto colour = ! shown.valid ? theme::faint : (inTune ? theme::good : theme::text);

    // The note.
    auto noteArea = area.removeFromTop (area.getHeight() * 58 / 100);
    const float noteHeight = juce::jmin (170.0f, (float) noteArea.getHeight() * 0.9f);
    g.setColour (colour);
    g.setFont (theme::font (noteHeight, true));
    const juce::String note = shown.valid ? juce::String (shown.name) : juce::String();
    g.drawText (note, noteArea, juce::Justification::centred);

    if (shown.valid)
    {
        g.setFont (theme::font (noteHeight * 0.22f));
        g.setColour (theme::dim);
        const int noteWidth = juce::GlyphArrangement::getStringWidthInt (theme::font (noteHeight, true), note);
        g.drawText (juce::String (shown.octave), noteArea.withLeft (noteArea.getCentreX() + noteWidth / 2 + 6).withTrimmedTop (noteArea.getHeight() / 2),
                    juce::Justification::topLeft);
    }

    // The scale: 50 cents either side, with the in-tune zone marked.
    auto scale = area.removeFromTop (44).reduced (juce::jmax (20, area.getWidth() / 8), 0);
    const auto track = scale.withSizeKeepingCentre (scale.getWidth(), 10).toFloat();
    g.setColour (theme::raised);
    g.fillRoundedRectangle (track, 5.0f);

    const float centre = track.getCentreX();
    const float perCent = track.getWidth() / 100.0f;
    g.setColour (theme::line);
    g.fillRoundedRectangle (juce::Rectangle<float> ((float) (2.0 * inTuneCents) * perCent, track.getHeight()).withCentre (track.getCentre()), 5.0f);

    if (shown.valid)
    {
        const float x = centre + (float) juce::jlimit (-50.0, 50.0, smoothedCents) * perCent;
        g.setColour (colour);
        g.fillRoundedRectangle (juce::Rectangle<float> (8.0f, 34.0f).withCentre ({ x, track.getCentreY() }), 4.0f);
    }

    // What to do about it, in words.
    g.setFont (theme::font (16.0f));
    g.setColour (theme::dim);
    juce::String advice = "Play a string";
    if (shown.valid)
        advice = inTune ? juce::String ("In tune")
                        : juce::String (std::abs (juce::roundToInt (smoothedCents))) + " cents " + (smoothedCents < 0.0 ? "flat: tune up" : "sharp: tune down");
    g.drawText (advice, area.removeFromTop (34), juce::Justification::centred);

    g.setFont (theme::font (14.0f));
    g.setColour (theme::faint);
    g.drawText ("The guitar is silent while tuning", area.removeFromTop (24), juce::Justification::centred);

    g.setColour (theme::dim);
    g.drawText ("A = " + juce::String (juce::roundToInt (controller.audio().tuner().getReference())) + " Hz", referenceArea, juce::Justification::centred);
}

void TunerScreen::resized()
{
    auto row = getLocalBounds().removeFromBottom (40).withSizeKeepingCentre (220, 40);
    referenceDown.setBounds (row.removeFromLeft (44));
    referenceUp.setBounds (row.removeFromRight (44));
    referenceArea = row;
}
