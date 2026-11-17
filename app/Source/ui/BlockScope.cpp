#include "BlockScope.h"

namespace
{
    constexpr int ticksPerSecond = 30;

    float decibels (float level) { return 20.0f * std::log10 (juce::jmax (level, 1.0e-6f)); }
}

BlockScope::BlockScope (ToneHost& hostToUse, std::string blockToWatch, const divague::BlockType& typeToShow)
    : host (hostToUse), blockId (std::move (blockToWatch)), type (typeToShow)
{
    history.resize ((size_t) numFrames);
    readIn.resize (4096);
    readOut.resize (4096);
    setInterceptsMouseClicks (false, false);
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

    const bool wasQuiet = quietTicks > ticksPerSecond / 2;
    quietTicks = heard ? 0 : juce::jmin (quietTicks + 1, 1000);
    if (heard || wasQuiet != (quietTicks > ticksPerSecond / 2))
        repaint();
}

void BlockScope::take (const float* in, const float* out, int numSamples, double sampleRate)
{
    const int hop = juce::jmax (1, juce::roundToInt (sampleRate / framesPerSecond));
    for (int i = 0; i < numSamples; ++i)
    {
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

void BlockScope::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (theme::surface);
    g.fillRoundedRectangle (bounds, theme::corner);

    juce::Graphics::ScopedSaveState state (g);
    juce::Path frame;
    frame.addRoundedRectangle (bounds, theme::corner);
    g.reduceClipRegion (frame);

    paintLevels (g, bounds.reduced (8.0f, 6.0f));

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
        std::array<float, (size_t) divague::maxBlockParams> params {};
        for (int i = 0; i < (int) type.params.size() && i < divague::maxBlockParams; ++i)
            params[(size_t) i] = host.value (divague::makeKey (blockId, type.params[(size_t) i].id));
        const float y = yFor (type.scope.threshold (params.data()));
        const float dashes[] = { 5.0f, 4.0f };
        g.setColour (theme::warning.withAlpha (0.9f));
        g.drawDashedLine ({ plot.getX(), y, plot.getRight(), y }, dashes, 2, 1.0f);
        g.setFont (theme::font (9.5f, true));
        g.drawText ("THRESHOLD", juce::Rectangle<float> (plot.getRight() - 90.0f, y - 12.0f, 88.0f, 11.0f).toNearestInt(), juce::Justification::topRight);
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
