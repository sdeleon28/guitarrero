#include "LaunchFlashOverlay.h"

#include "guitarrero/LaunchFlash.h"

#include "../Controller.h"
#include "Theme.h"

LaunchFlashOverlay::LaunchFlashOverlay (Controller& controllerToUse) : controller (controllerToUse)
{
    setInterceptsMouseClicks (false, false);
    setOpaque (false);
    seenLaunches = controller.launchCount();
    startTimerHz (60);
}

void LaunchFlashOverlay::preview (double beat)
{
    stopTimer();
    launchBeat = -2.0 * controller.song().beatsPerBar();
    title = juce::String::fromUTF8 (controller.song().title.c_str());
    previewBeat = beat;
    setVisible (true);
    toFront (false);
}

void LaunchFlashOverlay::timerCallback()
{
    if (controller.launchCount() != seenLaunches)
    {
        seenLaunches = controller.launchCount();
        launchBeat = controller.launchBeat();
        song = controller.songIndex();
        title = juce::String::fromUTF8 (controller.song().title.c_str());
        setVisible (true);
        toFront (false);
    }
    if (! isVisible())
        return;

    // Gone with the count-in, or as soon as the song is stopped or another is chosen.
    const auto flash = guitarrero::launchFlashAt (controller.playhead().position(), launchBeat, controller.song().beatsPerBar());
    if (! flash.showing || ! controller.playhead().isPlaying() || controller.songIndex() != song)
        setVisible (false);
    else
        repaint();
}

namespace
{
    // The name in the largest bold type that fits the box, broken into lines at its spaces and
    // after its hyphens, never inside a word, and centred in it.
    void drawFittedTitle (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> box)
    {
        juce::StringArray words;
        juce::String word;
        for (auto c : text)
        {
            if (c == ' ')
            {
                words.add (word);
                word.clear();
                continue;
            }
            word << juce::String::charToString (c);
            if (c == '-')
            {
                words.add (word);
                word.clear();
            }
        }
        words.add (word);
        words.removeEmptyStrings();

        for (float size = box.getHeight(); ; size *= 0.95f)
        {
            const auto font = theme::font (size, true);
            const auto widthOf = [&font] (const juce::String& s) { return juce::GlyphArrangement::getStringWidth (font, s); };

            juce::StringArray lines;
            bool fits = true;
            for (const auto& next : words)
            {
                fits = fits && widthOf (next.trimEnd()) <= box.getWidth();
                const auto joined = lines.isEmpty() ? juce::String()
                                                    : lines[lines.size() - 1] + (lines[lines.size() - 1].endsWith ("-") ? "" : " ") + next;
                if (! lines.isEmpty() && widthOf (joined) <= box.getWidth())
                    lines.set (lines.size() - 1, joined);
                else
                    lines.add (next);
            }

            const float lineHeight = size * 1.05f;
            if ((fits && lineHeight * (float) lines.size() <= box.getHeight()) || size < 12.0f)
            {
                g.setFont (font);
                auto row = box.withSizeKeepingCentre (box.getWidth(), lineHeight * (float) lines.size());
                for (const auto& line : lines)
                    g.drawText (line, row.removeFromTop (lineHeight), juce::Justification::centred, false);
                return;
            }
        }
    }
}

void LaunchFlashOverlay::paint (juce::Graphics& g)
{
    const auto flash = guitarrero::launchFlashAt (previewBeat.value_or (controller.playhead().position()), launchBeat,
                                                  controller.song().beatsPerBar());
    if (! flash.showing)
        return;

    g.fillAll (juce::Colours::black.withAlpha (flash.backdrop));

    auto area = getLocalBounds().toFloat().reduced (getWidth() * 0.04f, getHeight() * 0.04f);
    const bool counting = launchBeat <= -1.0;
    auto countArea = counting ? area.removeFromBottom (area.getHeight() * 0.42f) : juce::Rectangle<float>();

    g.setColour (juce::Colours::white.withAlpha (flash.title));
    drawFittedTitle (g, title, area);

    if (flash.count > 0)
    {
        const auto count = juce::String (flash.count);
        g.setColour (theme::warning.withAlpha (flash.countLevel));
        g.setFont (theme::font (countArea.getHeight() * 0.95f, true));
        g.drawText (count, countArea, juce::Justification::centred, false);
    }
}
