#include "BlockScope.h"

namespace
{
    constexpr int ticksPerSecond = 30;

    float decibels (float level) { return 20.0f * std::log10 (juce::jmax (level, 1.0e-6f)); }
}

BlockScope::BlockScope (ToneHost& hostToUse, std::string blockToWatch, const guitarrero::BlockType& typeToShow)
    : host (hostToUse), blockId (std::move (blockToWatch)), type (typeToShow)
{
    history.resize ((size_t) numFrames);
    readIn.resize (4096);
    readOut.resize (4096);
    recentIn.assign ((size_t) analyser.size(), 0.0f);
    recentOut.assign ((size_t) analyser.size(), 0.0f);
    straightened.resize ((size_t) analyser.size());
    spectrumIn.fill (-120.0f);
    spectrumOut.fill (-120.0f);
    showingSpectrum = type.scope.spectrum;
    startTimerHz (ticksPerSecond);
}

BlockScope::~BlockScope()
{
    stopTimer();
    stopWatching();
}

void BlockScope::visibilityChanged()
{
    if (! isShowing())
        stopWatching();
}

void BlockScope::mouseUp (const juce::MouseEvent& e)
{
    if (e.mouseWasClicked())
    {
        showingSpectrum = ! showingSpectrum;
        if (showingSpectrum)
            analyse();
        repaint();
    }
}

void BlockScope::stopWatching()
{
    if (const auto chain = host.chain())
        if (const int index = chain->findBlock (blockId); index >= 0 && chain->watchedBlock() == index)
            chain->watch (-1);
}

void BlockScope::timerCallback()
{
    if (! isShowing())
        return;

    // The chain is made again whenever the tone's blocks change, so it is looked up every time.
    const auto chain = host.chain();
    const int index = chain != nullptr ? chain->findBlock (blockId) : -1;
    bool heard = false;
    if (index >= 0)
    {
        if (chain->watchedBlock() != index)
            chain->watch (index);
        for (int n = chain->readScope (readIn.data(), readOut.data(), (int) readIn.size()); n > 0;
             n = chain->readScope (readIn.data(), readOut.data(), (int) readIn.size()))
        {
            take (readIn.data(), readOut.data(), n, chain->sampleRate());
            heard = true;
        }
    }

    if (showingSpectrum && (heard || quietTicks < ticksPerSecond))
    {
        if (! heard)
        {
            // Nothing new: what was last seen dies away instead of standing still.
            std::fill (recentIn.begin(), recentIn.end(), 0.0f);
            std::fill (recentOut.begin(), recentOut.end(), 0.0f);
        }
        analyse();
        repaint();
    }

    // An LFO moving one of the block's controls moves its curve and threshold, heard or not.
    bool moving = false;
    for (int i = 0; index >= 0 && i < (int) type.params.size() && ! moving; ++i)
        moving = chain->isMoved (index, i);

    const bool wasQuiet = quietTicks > ticksPerSecond / 2;
    quietTicks = heard ? 0 : juce::jmin (quietTicks + 1, 1000);
    if (heard || moving || wasQuiet != (quietTicks > ticksPerSecond / 2))
        repaint();
}

void BlockScope::take (const float* in, const float* out, int numSamples, double sampleRate)
{
    sampleRateHeard = sampleRate;
    const int hop = juce::jmax (1, juce::roundToInt (sampleRate / framesPerSecond));
    for (int i = 0; i < numSamples; ++i)
    {
        recentIn[(size_t) recentAt] = in[i];
        recentOut[(size_t) recentAt] = out[i];
        recentAt = (recentAt + 1) % (int) recentIn.size();

        gathering.in = juce::jmax (gathering.in, std::abs (in[i]));
        gathering.out = juce::jmax (gathering.out, std::abs (out[i]));
        if (++gathered >= hop)
        {
            history[(size_t) oldest] = gathering;
            oldest = (oldest + 1) % numFrames;
            gathering = {};
            gathered = 0;
        }
    }
}

void BlockScope::analyse()
{
    // Each band jumps up to what is played and sinks back slowly, so that a note can be read before it is gone.
    constexpr float fall = 2.5f;        // dB a tick
    std::array<float, (size_t) numBands> fresh {};
    const int size = analyser.size();
    for (auto* side : { &recentIn, &recentOut })
    {
        for (int i = 0; i < size; ++i)
            straightened[(size_t) i] = (*side)[(size_t) ((recentAt + i) % size)];
        analyser.analyse (straightened.data(), sampleRateHeard, lowHz, highHz, fresh.data(), numBands);
        auto& shown = side == &recentIn ? spectrumIn : spectrumOut;
        for (int b = 0; b < numBands; ++b)
            shown[(size_t) b] = juce::jmax (fresh[(size_t) b], shown[(size_t) b] - fall);
    }
}

void BlockScope::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (theme::surface);
    g.fillRoundedRectangle (bounds, theme::corner);

    juce::Graphics::ScopedSaveState state (g);
    juce::Path frame;
    frame.addRoundedRectangle (bounds, theme::corner);
    g.reduceClipRegion (frame);

    const auto plot = bounds.reduced (8.0f, 6.0f);
    if (showingSpectrum)
        paintSpectrum (g, plot);
    else
        paintLevels (g, plot);
    paintSwitch (g, plot);

    if (quietTicks > ticksPerSecond / 2)
    {
        g.setFont (theme::font (12.0f));
        g.setColour (theme::dim);
        g.drawText (host.chain() != nullptr ? "Nothing is playing through this tone" : "This tone is not being played",
                    getLocalBounds(), juce::Justification::centred);
    }
}

void BlockScope::paintLevels (juce::Graphics& g, juce::Rectangle<float> plot)
{
    constexpr float top = 6.0f, bottom = -66.0f;        // dBFS; an amp can come out above full scale
    constexpr float widest = 24.0f;                     // dB of change the strip along the top has room for
    constexpr float silence = 1.0e-4f;                  // below this there is no level to compare

    // A block that rings on is not compared with what goes in: its echoes would read as gain.
    const bool compare = ! type.scope.rings && plot.getHeight() >= 70.0f;
    auto strip = compare ? plot.removeFromTop (juce::jmax (20.0f, plot.getHeight() * 0.27f)) : juce::Rectangle<float>();
    if (compare)
        plot.removeFromTop (5.0f);

    const auto yFor = [&plot] (float db)
    {
        return plot.getY() + plot.getHeight() * juce::jlimit (0.0f, 1.0f, (top - db) / (top - bottom));
    };

    g.setFont (theme::font (9.5f));
    for (float db : { 0.0f, -24.0f, -48.0f })
    {
        g.setColour (theme::line);
        g.fillRect (juce::Rectangle<float> (plot.getX(), yFor (db), plot.getWidth(), 1.0f));
        g.setColour (theme::faint);
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (plot.getX() + 2.0f, yFor (db) + 1.0f, 30.0f, 11.0f).toNearestInt(),
                    juce::Justification::topLeft);
    }

    // One point every two pixels, each the loudest of the frames that fall on it; the newest at the right.
    const int columns = juce::jmax (2, (int) plot.getWidth() / 2);
    const float floorY = plot.getBottom(), middle = strip.getCentreY();
    juce::Path in, out, change;
    in.startNewSubPath (plot.getX(), floorY);
    for (int c = 0; c < columns; ++c)
    {
        const int from = c * numFrames / columns, to = juce::jmax (from + 1, (c + 1) * numFrames / columns);
        Frame loudest;
        for (int f = from; f < to; ++f)
        {
            const auto& one = history[(size_t) ((oldest + f) % numFrames)];
            loudest.in = juce::jmax (loudest.in, one.in);
            loudest.out = juce::jmax (loudest.out, one.out);
        }

        const float x = plot.getX() + plot.getWidth() * (float) c / (float) (columns - 1);
        in.lineTo (x, yFor (decibels (loudest.in)));
        const float y = yFor (decibels (loudest.out));
        if (c == 0) out.startNewSubPath (x, y);
        else        out.lineTo (x, y);

        if (compare)
        {
            const float moved = loudest.in > silence ? juce::jlimit (-widest, widest, decibels (loudest.out) - decibels (loudest.in)) : 0.0f;
            const float at = middle - moved / widest * strip.getHeight() * 0.5f;
            if (c == 0) change.startNewSubPath (x, at);
            else        change.lineTo (x, at);
        }
    }
    in.lineTo (plot.getRight(), floorY);
    in.closeSubPath();

    // What goes in as a grey shape, what comes out as a bright line over it.
    g.setColour (theme::faint.withAlpha (0.55f));
    g.fillPath (in);
    juce::Path under (out);
    under.lineTo (plot.getRight(), floorY);
    under.lineTo (plot.getX(), floorY);
    under.closeSubPath();
    g.setColour (theme::text.withAlpha (0.1f));
    g.fillPath (under);
    g.setColour (theme::text);
    g.strokePath (out, juce::PathStrokeType (1.4f));

    // The level a gate or a compressor acts from.
    if (type.scope.threshold != nullptr)
    {
        const auto params = controlsNow();
        const float y = yFor (type.scope.threshold (params.data()));
        const float dashes[] = { 5.0f, 4.0f };
        g.setColour (theme::warning.withAlpha (0.9f));
        g.drawDashedLine ({ plot.getX(), y, plot.getRight(), y }, dashes, 2, 1.0f);
        g.setFont (theme::font (9.5f, true));
        g.drawText ("THRESHOLD", juce::Rectangle<float> (plot.getRight() - 90.0f, y - 12.0f, 88.0f, 11.0f).toNearestInt(), juce::Justification::topRight);

        // And, for a gate, the lower level it lets go at: a note may fade this far.
        if (type.scope.letsGo != nullptr)
        {
            const float closeY = yFor (type.scope.letsGo (params.data()));
            const float dots[] = { 2.0f, 3.0f };
            g.setColour (theme::warning.withAlpha (0.55f));
            g.drawDashedLine ({ plot.getX(), closeY, plot.getRight(), closeY }, dots, 2, 1.0f);
            if (closeY - y > 13.0f)
                g.drawText ("CLOSE", juce::Rectangle<float> (plot.getRight() - 90.0f, closeY - 12.0f, 88.0f, 11.0f).toNearestInt(), juce::Justification::topRight);
        }
    }

    g.setFont (theme::font (9.5f, true));
    g.setColour (theme::dim);
    g.drawText ("IN", juce::Rectangle<float> (plot.getRight() - 62.0f, plot.getBottom() - 13.0f, 24.0f, 11.0f).toNearestInt(), juce::Justification::topRight);
    g.setColour (theme::text);
    g.drawText ("OUT", juce::Rectangle<float> (plot.getRight() - 34.0f, plot.getBottom() - 13.0f, 32.0f, 11.0f).toNearestInt(), juce::Justification::topRight);

    // Along the top, how far the block has moved the level: up for louder, down for quieter.
    if (compare)
    {
        g.setColour (theme::line);
        g.fillRect (juce::Rectangle<float> (strip.getX(), middle, strip.getWidth(), 1.0f));

        juce::Path moved (change);
        moved.lineTo (strip.getRight(), middle);
        moved.lineTo (strip.getX(), middle);
        moved.closeSubPath();
        {
            juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (strip.toNearestInt());
            g.setColour (theme::warning.withAlpha (0.3f));
            g.fillPath (moved);
            g.setColour (theme::warning);
            g.strokePath (change, juce::PathStrokeType (1.2f));
        }

        g.setFont (theme::font (9.5f));
        g.setColour (theme::faint);
        g.drawText ("+" + juce::String ((int) widest) + " dB", juce::Rectangle<float> (strip.getX() + 2.0f, strip.getY(), 50.0f, 11.0f).toNearestInt(), juce::Justification::topLeft);
        g.drawText ("-" + juce::String ((int) widest), juce::Rectangle<float> (strip.getX() + 2.0f, strip.getBottom() - 11.0f, 50.0f, 11.0f).toNearestInt(), juce::Justification::topLeft);
        g.setFont (theme::font (9.5f, true));
        g.setColour (theme::warning);
        g.drawText ("CHANGE", juce::Rectangle<float> (strip.getRight() - 62.0f, strip.getY(), 60.0f, 11.0f).toNearestInt(), juce::Justification::topRight);
    }
}

void BlockScope::paintSpectrum (juce::Graphics& g, juce::Rectangle<float> plot)
{
    constexpr float top = 6.0f, bottom = -96.0f;        // dBFS
    constexpr float widest = 24.0f;                     // dB up and down that a filter's curve has room for

    const auto xFor = [&plot] (double hz)
    {
        return plot.getX() + plot.getWidth() * (float) (std::log (hz / lowHz) / std::log (highHz / lowHz));
    };
    const auto yFor = [&plot] (float db)
    {
        return plot.getY() + plot.getHeight() * juce::jlimit (0.0f, 1.0f, (top - db) / (top - bottom));
    };

    g.setFont (theme::font (9.5f));
    for (float db : { 0.0f, -24.0f, -48.0f, -72.0f })
    {
        g.setColour (theme::line);
        g.fillRect (juce::Rectangle<float> (plot.getX(), yFor (db), plot.getWidth(), 1.0f));
        g.setColour (theme::faint);
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (plot.getX() + 2.0f, yFor (db) + 1.0f, 30.0f, 11.0f).toNearestInt(),
                    juce::Justification::topLeft);
    }
    for (const auto& mark : { std::pair<double, const char*> { 100.0, "100" }, { 1000.0, "1k" }, { 10000.0, "10k" } })
    {
        g.setColour (theme::line);
        g.fillRect (juce::Rectangle<float> (xFor (mark.first), plot.getY(), 1.0f, plot.getHeight()));
        g.setColour (theme::faint);
        g.drawText (mark.second, juce::Rectangle<float> (xFor (mark.first) + 3.0f, plot.getY(), 30.0f, 11.0f).toNearestInt(), juce::Justification::topLeft);
    }

    const float floorY = plot.getBottom();
    juce::Path in, out;
    in.startNewSubPath (plot.getX(), floorY);
    for (int b = 0; b < numBands; ++b)
    {
        const float x = plot.getX() + plot.getWidth() * (float) b / (float) (numBands - 1);
        in.lineTo (x, yFor (spectrumIn[(size_t) b]));
        const float y = yFor (spectrumOut[(size_t) b]);
        if (b == 0) out.startNewSubPath (x, y);
        else        out.lineTo (x, y);
    }
    in.lineTo (plot.getRight(), floorY);
    in.closeSubPath();

    g.setColour (theme::faint.withAlpha (0.55f));
    g.fillPath (in);
    juce::Path under (out);
    under.lineTo (plot.getRight(), floorY);
    under.lineTo (plot.getX(), floorY);
    under.closeSubPath();
    g.setColour (theme::text.withAlpha (0.1f));
    g.fillPath (under);
    g.setColour (theme::text);
    g.strokePath (out, juce::PathStrokeType (1.4f));

    // A filter's own curve, around a line of its own through the middle: above it the filter adds, below it takes.
    if (type.scope.response != nullptr)
    {
        const auto params = controlsNow();
        std::array<float, (size_t) guitarrero::maxBlockReadouts> readouts {};
        if (const auto chain = host.chain())
            if (const int index = chain->findBlock (blockId); index >= 0)
                for (int i = 0; i < guitarrero::maxBlockReadouts; ++i)
                    readouts[(size_t) i] = chain->readout (index, i);

        const float middle = plot.getCentreY();
        juce::Path curve;
        const int points = juce::jmax (2, (int) plot.getWidth() / 3);
        for (int i = 0; i < points; ++i)
        {
            const double hz = lowHz * std::pow (highHz / lowHz, (double) i / (double) (points - 1));
            const float db = juce::jlimit (-widest, widest, type.scope.response (params.data(), readouts.data(), hz));
            const float x = plot.getX() + plot.getWidth() * (float) i / (float) (points - 1);
            const float y = middle - db / widest * plot.getHeight() * 0.5f;
            if (i == 0) curve.startNewSubPath (x, y);
            else        curve.lineTo (x, y);
        }
        const float dashes[] = { 5.0f, 4.0f };
        g.setColour (theme::warning.withAlpha (0.45f));
        g.drawDashedLine ({ plot.getX(), middle, plot.getRight(), middle }, dashes, 2, 1.0f);
        g.setColour (theme::warning);
        g.strokePath (curve, juce::PathStrokeType (1.6f));
        g.setFont (theme::font (9.5f, true));
        g.drawText ("CURVE, +/-" + juce::String ((int) widest) + " dB", juce::Rectangle<float> (plot.getRight() - 122.0f, plot.getY() + 13.0f, 120.0f, 11.0f).toNearestInt(),
                    juce::Justification::topRight);
    }

    g.setFont (theme::font (9.5f, true));
    g.setColour (theme::dim);
    g.drawText ("IN", juce::Rectangle<float> (plot.getRight() - 62.0f, plot.getBottom() - 13.0f, 24.0f, 11.0f).toNearestInt(), juce::Justification::topRight);
    g.setColour (theme::text);
    g.drawText ("OUT", juce::Rectangle<float> (plot.getRight() - 34.0f, plot.getBottom() - 13.0f, 32.0f, 11.0f).toNearestInt(), juce::Justification::topRight);
}

std::array<float, (size_t) guitarrero::maxBlockParams> BlockScope::controlsNow() const
{
    std::array<float, (size_t) guitarrero::maxBlockParams> params {};
    const auto chain = host.chain();
    const int index = chain != nullptr ? chain->findBlock (blockId) : -1;
    for (int i = 0; i < (int) type.params.size() && i < guitarrero::maxBlockParams; ++i)
        params[(size_t) i] = juce::jlimit (0.0f, 1.0f, host.value (guitarrero::makeKey (blockId, type.params[(size_t) i].id))
                                                          + (index >= 0 ? chain->offset (index, i) : 0.0f));
    return params;
}

void BlockScope::paintSwitch (juce::Graphics& g, juce::Rectangle<float> plot)
{
    // Which view this is and the other one a tap away, in the bottom corner.
    const auto tag = juce::Rectangle<float> (plot.getX(), plot.getBottom() - 17.0f, 118.0f, 17.0f);
    g.setColour (theme::background.withAlpha (0.7f));
    g.fillRoundedRectangle (tag, 5.0f);
    g.setFont (theme::font (9.5f, true));
    g.setColour (showingSpectrum ? theme::dim : theme::text);
    g.drawText ("LEVELS", tag.withWidth (50.0f).toNearestInt(), juce::Justification::centred);
    g.setColour (showingSpectrum ? theme::text : theme::dim);
    g.drawText ("SPECTRUM", tag.withTrimmedLeft (50.0f).toNearestInt(), juce::Justification::centred);
}
