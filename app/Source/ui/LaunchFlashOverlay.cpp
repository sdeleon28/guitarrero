#include "LaunchFlashOverlay.h"

#include "guitarrero/LaunchFlash.h"

#include "../Controller.h"
#include "Theme.h"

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
                fits = fits && widthOf (next) <= box.getWidth();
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

    // Where the name and the count go: the name above, the count in the lower part.
    juce::Rectangle<float> contentArea (juce::Rectangle<int> bounds)
    {
        return bounds.toFloat().reduced ((float) bounds.getWidth() * 0.04f, (float) bounds.getHeight() * 0.04f);
    }

    constexpr float countShare = 0.42f;
}

LaunchFlashOverlay::LaunchFlashOverlay (Controller& controllerToUse) : controller (controllerToUse)
{
    setInterceptsMouseClicks (false, false);
    setOpaque (false);
    seenLaunches = controller.launchCount();

    // Only watching for a launch; while one shows, the display's own frames drive it.
    startTimerHz (20);
}

LaunchFlashOverlay::~LaunchFlashOverlay()
{
    vblank.reset();
    stopTimer();
}

void LaunchFlashOverlay::timerCallback()
{
    if (controller.launchCount() != seenLaunches)
    {
        seenLaunches = controller.launchCount();
        start();
    }
}

void LaunchFlashOverlay::start()
{
    const auto& current = controller.song();
    song = controller.songIndex();
    launchBeat = controller.launchBeat();
    startBeat = guitarrero::preambleEnd (current);
    beatsPerBar = current.beatsPerBar();
    bpm = juce::jmax (1.0, current.bpm);

    title = juce::String::fromUTF8 (current.title.c_str());
    titleImage = {};

    // The clock starts from the transport, which has already moved on from the launch.
    anchorBeat = shownBeat = controller.playhead().position();
    anchorMs = juce::Time::getMillisecondCounterHiRes();

    setVisible (true);
    toFront (false);
    if (vblank == nullptr)
        vblank = std::make_unique<juce::VBlankAttachment> (this, [this] { frame(); });
    frame();
}

double LaunchFlashOverlay::beatNow()
{
    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    const double transport = controller.playhead().position();
    const double running = anchorBeat + (nowMs - anchorMs) / 60000.0 * bpm;

    // A jump (a seek, a new launch) is followed at once; the steps of the transport, a block of
    // audio at a time, are smoothed out by pulling the running clock a little way each frame.
    const double drift = transport - running;
    if (std::abs (drift) > 0.25)
    {
        anchorBeat = transport;
        anchorMs = nowMs;
        return transport;
    }
    anchorBeat += drift * 0.1;
    return anchorBeat + (nowMs - anchorMs) / 60000.0 * bpm;
}

void LaunchFlashOverlay::frame()
{
    if (! isVisible() || previewBeat.has_value())
        return;

    // Gone as the band starts, or as soon as the song is stopped or another is chosen.
    shownBeat = beatNow();
    const auto flash = guitarrero::launchFlashAt (shownBeat, launchBeat, startBeat, beatsPerBar);
    if (! flash.showing || ! controller.playhead().isPlaying() || controller.songIndex() != song)
    {
        finish();
        return;
    }

    // While it covers the screen, what is behind need not be drawn.
    const bool covers = flash.backdrop >= 1.0f;
    if (covers != isOpaque())
        setOpaque (covers);
    repaint();
}

void LaunchFlashOverlay::finish()
{
    vblank.reset();
    setOpaque (false);
    setVisible (false);
}

void LaunchFlashOverlay::preview (double beat)
{
    stopTimer();
    previewBeat = beat;
    start();
    vblank.reset();
    launchBeat = 0.0;
    startBeat = juce::jmax (guitarrero::preambleEnd (controller.song()), 2.0 * beatsPerBar);
    shownBeat = beat;
    setOpaque (guitarrero::launchFlashAt (beat, launchBeat, startBeat, beatsPerBar).backdrop >= 1.0f);
}

void LaunchFlashOverlay::resized()
{
    titleImage = {};
}

void LaunchFlashOverlay::paint (juce::Graphics& g)
{
    const auto flash = guitarrero::launchFlashAt (shownBeat, launchBeat, startBeat, beatsPerBar);
    if (! flash.showing)
        return;

    g.fillAll (juce::Colours::black.withAlpha (flash.backdrop));

    auto area = contentArea (getLocalBounds());
    const bool counting = startBeat - launchBeat >= 1.0;
    auto countArea = counting ? area.removeFromBottom (area.getHeight() * countShare) : juce::Rectangle<float>();

    // The name is laid out and drawn once, at the screen's own resolution; each frame only
    // lays the picture down at its brightness.
    if (titleImage.isNull() && getWidth() > 0 && getHeight() > 0)
    {
        const float scale = juce::jmax (1.0f, (float) g.getInternalContext().getPhysicalPixelScaleFactor());
        titleImage = juce::Image (juce::Image::ARGB, juce::roundToInt ((float) getWidth() * scale),
                                  juce::roundToInt ((float) getHeight() * scale), true);
        juce::Graphics ig (titleImage);
        ig.addTransform (juce::AffineTransform::scale (scale));
        ig.setColour (juce::Colours::white);
        drawFittedTitle (ig, title, area);
    }
    if (titleImage.isValid())
    {
        g.setOpacity (flash.title);
        g.drawImage (titleImage, getLocalBounds().toFloat());
    }

    if (flash.count > 0)
    {
        g.setColour (theme::warning.withAlpha (flash.countLevel));
        g.setFont (theme::font (countArea.getHeight() * 0.95f, true));
        g.drawText (juce::String (flash.count), countArea, juce::Justification::centred, false);
    }
}
