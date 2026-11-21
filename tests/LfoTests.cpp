#include "TestFramework.h"
#include "TestHelpers.h"

#include <algorithm>
#include <chrono>
#include <cstdio>

#include "guitarrero/Lfo.h"
#include "guitarrero/Tone.h"

using namespace guitarrero;
using namespace helpers;

namespace
{
    constexpr double sr = 48000.0;
    constexpr double beatsPerSample = 120.0 / 60.0 / sr;      // 120 bpm

    double db (double linear) { return 20.0 * std::log10 (linear + 1.0e-12); }

    Tone toneOf (std::initializer_list<const char*> types)
    {
        Tone tone;
        tone.id = "test";
        for (const char* type : types)
            tone.chain.push_back (makeBlock (*findBlockType (type), tone));
        return tone;
    }

    /// Where a stepped control of a kind sits for the choice with a name.
    float choice (const char* type, const char* param, const std::string& name)
    {
        const auto* t = findBlockType (type);
        const auto& spec = t->params[(size_t) t->findParam (param)];
        for (int i = 0; i < spec.steps; ++i)
            if (spec.text (stepValue (i, spec.steps)) == name)
                return stepValue (i, spec.steps);
        throw std::runtime_error ("no such choice: " + name);
    }

    /// An LFO tied to a bar that pulls the volume down to silence halfway through it.
    Tone tremoloOverABar()
    {
        Tone tone = toneOf ({ "volume" });
        moveWithLfo (tone, "volume.level", -0.5f);
        tone.set ("lfo.length", choice ("lfo", "length", "1 bar"));
        return tone;
    }

    /// Level in dB of the left output over a stretch of beats, for a steady sine played through from beat 0.
    double levelAround (const std::vector<float>& left, double fromBeat, double toBeat)
    {
        const auto from = (int) (fromBeat / beatsPerSample), to = (int) (toBeat / beatsPerSample);
        return db (rms (left.data() + from, to - from));
    }
}

// --- the shapes ------------------------------------------------------------------------

TEST_CASE ("LFO: every shape stays within 0..1, and all but Ramp down start their cycle at rest")
{
    for (int shape = 0; shape < lfo::numShapes; ++shape)
    {
        CHECK (std::string (lfo::shapeName (shape)).size() > 0);
        for (double c = -3.0; c < 5.0; c += 0.013)
        {
            const float v = lfo::wave (shape, c);
            CHECK (v >= 0.0f && v <= 1.0f);
        }
    }

    for (int shape : { lfo::sine, lfo::triangle, lfo::square, lfo::rampUp })
        CHECK_NEAR (lfo::wave (shape, 7.0), 0.0, 1e-6);
    CHECK_NEAR (lfo::wave (lfo::rampDown, 7.0), 1.0, 1e-6);

    CHECK_NEAR (lfo::wave (lfo::sine, 0.5), 1.0, 1e-6);
    CHECK_NEAR (lfo::wave (lfo::triangle, 0.25), 0.5, 1e-6);
    CHECK_NEAR (lfo::wave (lfo::square, 0.49), 0.0, 1e-6);
    CHECK_NEAR (lfo::wave (lfo::square, 0.51), 1.0, 1e-6);
    CHECK_NEAR (lfo::wave (lfo::rampUp, 0.75), 0.75, 1e-6);
}

TEST_CASE ("LFO: Random holds a place for a cycle, the same place every time that cycle comes round, and Drift glides to it")
{
    // Held through a cycle, and different from one cycle to the next.
    int changes = 0;
    for (int cycle = 0; cycle < 32; ++cycle)
    {
        CHECK (lfo::wave (lfo::random, cycle + 0.1) == lfo::wave (lfo::random, cycle + 0.9));
        if (std::fabs (lfo::wave (lfo::random, cycle + 0.5) - lfo::wave (lfo::random, cycle + 1.5)) > 0.01f)
            ++changes;
    }
    CHECK (changes > 25);
    CHECK (lfo::wave (lfo::random, 12.3) == lfo::wave (lfo::random, 12.3));

    // Drift arrives at the place Random holds, and gets there without a jump.
    for (int cycle = 0; cycle < 8; ++cycle)
        CHECK_NEAR (lfo::wave (lfo::drift, cycle + 0.9999), lfo::wave (lfo::random, cycle), 1e-3);
    float biggestStep = 0.0f;
    for (double c = 0.0; c < 8.0; c += 0.001)
        biggestStep = std::max (biggestStep, std::fabs (lfo::wave (lfo::drift, c + 0.001) - lfo::wave (lfo::drift, c)));
    CHECK (biggestStep < 0.01f);
}

TEST_CASE ("LFO: its cycle is tied to a note length, from Free to 1/32")
{
    CHECK (std::string (lfo::lengthName (0)) == "Free");
    CHECK (lfo::lengthBeats (0) == 0.0);
    for (int i = 1; i < lfo::numLengths; ++i)
        CHECK (lfo::lengthBeats (i) < lfo::lengthBeats (i - 1) || i == 1);
    CHECK_NEAR (lfo::lengthBeats ((int) std::lround (choice ("lfo", "length", "1 bar") * (lfo::numLengths - 1))), 4.0, 1e-9);
    CHECK_NEAR (lfo::rateHz (0.0f), 0.05, 1e-6);
    CHECK_NEAR (lfo::rateHz (1.0f), 20.0, 1e-3);
}

// --- routes in the tone -----------------------------------------------------------------

TEST_CASE ("LFO: moving a control adds an LFO at the start of the chain, and further controls share it")
{
    Tone tone = toneOf ({ "amp", "filter", "volume" });
    const auto first = moveWithLfo (tone, "filter.cutoff", 0.5f);
    REQUIRE (first.isSet());
    CHECK (tone.chain.front().type == "lfo");
    CHECK (first.block == tone.chain.front().id);
    CHECK (first.route == 0);
    CHECK_NEAR (tone.get (makeKey (first.block, "amount1")), 0.75, 1e-6);

    const auto second = moveWithLfo (tone, "volume.level", -0.25f);
    CHECK (second.block == first.block);
    CHECK (second.route == 1);
    CHECK_NEAR (tone.get (makeKey (first.block, "amount2")), 0.375, 1e-6);

    // Asked again for a control already moving, the route it has.
    const auto again = moveWithLfo (tone, "filter.cutoff");
    CHECK (again.block == first.block);
    CHECK (again.route == 0);

    // Once the LFO's routes are taken, the next control gets an LFO of its own.
    moveWithLfo (tone, "filter.resonance");
    moveWithLfo (tone, "filter.mix");
    const auto fifth = moveWithLfo (tone, "amp.gain");
    CHECK (fifth.isSet());
    CHECK (fifth.block != first.block);
    CHECK (tone.findBlock (fifth.block)->type == "lfo");

    // A switch, a control the tone does not have, or nonsense cannot be moved.
    CHECK (! moveWithLfo (tone, "filter.on").isSet());
    CHECK (! moveWithLfo (tone, "reverb.mix").isSet());
    CHECK (! moveWithLfo (tone, "filter.nothing").isSet());
    CHECK (! moveWithLfo (tone, "nodot").isSet());

    CHECK (routesTo (tone, "filter.cutoff").size() == 1);
    CHECK (routesTo (tone, "amp.master").empty());

    // A particular LFO can be given a control, while it has a route free.
    CHECK (! addRoute (tone, first.block, "amp.master").isSet());           // its four are taken
    const auto onSecond = addRoute (tone, fifth.block, "amp.master", -1.0f);
    CHECK (onSecond.block == fifth.block);
    CHECK (onSecond.route == 1);
    CHECK_NEAR (tone.get (makeKey (fifth.block, "amount2")), 0.0, 1e-6);
    CHECK (! addRoute (tone, fifth.block, makeKey (fifth.block, "depth")).isSet());     // not its own
    CHECK (addRoute (tone, first.block, makeKey (fifth.block, "depth")).isSet() == false);  // full, still
    CHECK (! addRoute (tone, "amp", "filter.mix").isSet());                // not a block that moves
}

TEST_CASE ("LFO: a control stops moving when it is let go of or its block taken out")
{
    Tone tone = toneOf ({ "filter", "volume" });
    const auto cutoff = moveWithLfo (tone, "filter.cutoff", 0.5f);
    moveWithLfo (tone, "volume.level", -0.5f);

    stopMoving (tone, "filter.cutoff");
    CHECK (routesTo (tone, "filter.cutoff").empty());
    CHECK_NEAR (tone.get (makeKey (cutoff.block, "amount1")), 0.5, 1e-6);       // back at nothing
    CHECK (routesTo (tone, "volume.level").size() == 1);

    // Its route is free for the next control.
    CHECK (moveWithLfo (tone, "filter.mix").route == 0);

    removeBlock (tone, "volume");
    CHECK (tone.findBlock ("volume") == nullptr);
    const auto* lfoState = tone.findBlock (cutoff.block);
    REQUIRE (lfoState != nullptr);
    CHECK (lfoState->targets.size() == 1);          // the empty route at the end is let go
    CHECK (lfoState->targets[0] == "filter.mix");
}

TEST_CASE ("LFO: what it moves is saved with the tone, and a tone without one saves as before")
{
    Tone tone = toneOf ({ "filter", "volume" });
    tone.id = "swept";
    moveWithLfo (tone, "filter.cutoff", 0.4f);
    moveWithLfo (tone, "volume.level", -0.6f);
    stopMoving (tone, "filter.cutoff");             // leaves a gap before a route in use

    Tone again;
    REQUIRE (parseTone (toJson (tone), again));
    REQUIRE (again.findBlock ("lfo") != nullptr);
    CHECK (again.findBlock ("lfo")->targets == tone.findBlock ("lfo")->targets);
    CHECK (again.findBlock ("lfo")->targets.size() == 2);
    CHECK (again.findBlock ("lfo")->targets[0].empty());
    CHECK (routesTo (again, "volume.level").size() == 1);
    CHECK (toJson (again) == toJson (tone));

    CHECK (toJson (toneOf ({ "filter" })).find ("targets") == std::string::npos);

    // Junk among the targets is read as a free route, and there are never more than an LFO has.
    REQUIRE (parseTone (R"({ "id": "x", "chain": [ { "id": "lfo", "type": "lfo",
        "targets": [ 3, "lfo.depth", "a.b", "c.d", "e.f", "g.h" ] } ] })", again));
    CHECK (again.chain[0].targets.size() == (size_t) maxRoutes);
    CHECK (again.chain[0].targets[0].empty());
    CHECK (! isRouteInUse (again, again.chain[0], 1));           // its own control
    CHECK (! isRouteInUse (again, again.chain[0], 2));           // not in the tone
}

// --- the sound ------------------------------------------------------------------------------

TEST_CASE ("LFO: tied to a bar, it moves a control from where it is set and back, in time with the song")
{
    const Tone tone = tremoloOverABar();
    const auto chain = buildChain (tone);
    std::vector<float> l, r;
    runChain (*chain, sine (220.0, sr, (int) (8.0 / beatsPerSample), 0.1f), l, r, beatsPerSample);

    // At rest on the bar line, at the bottom halfway through it, back up at the next.
    const double full = db (0.1 / std::sqrt (2.0));
    CHECK_NEAR (levelAround (l, 0.0, 0.1), full, 0.5);
    CHECK (levelAround (l, 1.95, 2.05) < full - 40.0);
    // Between, the level the volume block gives where the LFO has it: a quarter of the way through the
    // bar, a sine has come half way, pulling the level from 0.5 to 0.25 and so a quarter of the gain.
    CHECK_NEAR (levelAround (l, 1.0, 1.1), full + 20.0 * std::log10 (0.25 * std::pow (1.0 + std::cos (3.14159265 * 1.05 / 2.0), 2.0)), 1.0);
    CHECK_NEAR (levelAround (l, 3.98, 4.02), full, 0.5);
    CHECK_NEAR (levelAround (l, 5.95, 6.05), levelAround (l, 1.95, 2.05), 1.0);

    // The control itself stays where it was set; what moves it is told apart.
    CHECK_NEAR (chain->get ("volume.level"), 0.5, 1e-6);
    int block = 0, param = 0;
    REQUIRE (chain->resolve ("volume.level", block, param));
    CHECK (chain->isMoved (block, param));
    CHECK (! chain->isMoved (block, Chain::switchIndex));
}

TEST_CASE ("LFO: a drawn wave joins its points round the cycle, starts as a sine, and moves the control as drawn")
{
    // Joined by straight lines, and from the last back to the first.
    float points[lfo::numPoints] = {};
    points[4] = 1.0f;
    CHECK_NEAR (lfo::drawnWave (points, 4.0 / lfo::numPoints), 1.0, 1e-6);
    CHECK_NEAR (lfo::drawnWave (points, 3.5 / lfo::numPoints), 0.5, 1e-6);
    CHECK_NEAR (lfo::drawnWave (points, 7.0 + 4.0 / lfo::numPoints), 1.0, 1e-5);
    points[15] = 1.0f;
    CHECK_NEAR (lfo::drawnWave (points, 15.5 / lfo::numPoints), 0.5, 1e-6);

    // Before anything is drawn, the points are a sine, and the LFO plays its shape.
    for (int i = 0; i < lfo::numPoints; ++i)
    {
        float defaults[lfo::numPoints];
        for (int k = 0; k < lfo::numPoints; ++k)
            defaults[k] = lfo::defaultPoint (k);
        CHECK_NEAR (lfo::drawnWave (defaults, (double) i / lfo::numPoints), lfo::wave (lfo::sine, (double) i / lfo::numPoints), 1e-5);
    }
    Tone tone = tremoloOverABar();
    CHECK (tone.get ("lfo.drawn") < 0.5f);

    // Drawn high for the first half of the bar and low for the second: silent first, then full.
    for (int i = 0; i < lfo::numPoints; ++i)
        tone.set ("lfo.point" + std::to_string (i + 1), i >= 1 && i <= 7 ? 1.0f : 0.0f);
    tone.set ("lfo.drawn", 1.0f);
    const auto chain = buildChain (tone);
    std::vector<float> l, r;
    runChain (*chain, sine (220.0, sr, (int) (4.0 / beatsPerSample), 0.1f), l, r, beatsPerSample);
    const double full = db (0.1 / std::sqrt (2.0));
    CHECK (levelAround (l, 0.9, 1.1) < full - 40.0);
    CHECK_NEAR (levelAround (l, 2.9, 3.1), full, 0.5);
}

TEST_CASE ("LFO: tied to the song, it moves the same way every time the song comes round")
{
    Tone tone = toneOf ({ "filter" });
    moveWithLfo (tone, "filter.cutoff", 0.8f);
    tone.set ("lfo.shape", choice ("lfo", "shape", "Random"));
    tone.set ("lfo.length", choice ("lfo", "length", "1/8"));

    const auto in = sine (1000.0, sr, (int) (2.0 / beatsPerSample), 0.1f);
    std::vector<float> firstTime, secondTime, r;
    runChain (*buildChain (tone), in, firstTime, r, beatsPerSample, 16.0);
    const auto later = buildChain (tone);
    std::vector<float> elsewhere;
    runChain (*later, in, elsewhere, r, beatsPerSample, 40.0);     // somewhere else first
    runChain (*later, in, secondTime, r, beatsPerSample, 16.0);

    // Allow the filter a moment to settle after the jump back.
    double worst = 0.0;
    for (size_t i = 4800; i < firstTime.size(); ++i)
        worst = std::max (worst, (double) std::fabs (firstTime[i] - secondTime[i]));
    CHECK (worst < 1.0e-3);
}

TEST_CASE ("LFO: free, it runs at its own rate whether or not there is a tempo")
{
    Tone tone = toneOf ({ "volume" });
    moveWithLfo (tone, "volume.level", -1.0f);
    tone.set ("lfo.length", choice ("lfo", "length", "Free"));
    tone.set ("lfo.rate", 0.0f);
    for (float v = 0.0f; v <= 1.0f; v += 0.001f)
        if (lfo::rateHz (v) <= 2.0f)
            tone.set ("lfo.rate", v);           // as near 2 Hz as the control goes
    const double hz = lfo::rateHz (tone.get ("lfo.rate"));

    std::vector<float> l, r;
    runChain (*buildChain (tone), sine (220.0, sr, 48000, 0.1f), l, r);

    // Silent half a cycle in, full again a cycle in.
    const auto at = [&] (double cycles) { const int i = (int) (cycles / hz * sr); return db (rms (l.data() + i - 240, 480)); };
    CHECK (at (0.5) < at (0.0) - 30.0);
    CHECK_NEAR (at (1.0), db (0.1 / std::sqrt (2.0)), 0.5);
    CHECK (at (1.5) < at (1.0) - 30.0);
}

TEST_CASE ("LFO: depth, its switch and the direction of each route say how far it pushes")
{
    const auto movedBy = [] (const Tone& tone)
    {
        const auto chain = buildChain (tone);
        std::vector<float> l, r;
        runChain (*chain, std::vector<float> ((size_t) (2.0 / beatsPerSample), 0.0f), l, r, beatsPerSample);   // to the middle of the bar
        int block = 0, param = 0;
        chain->resolve ("filter.cutoff", block, param);
        return chain->offset (block, param);
    };

    Tone tone = toneOf ({ "filter" });
    moveWithLfo (tone, "filter.cutoff", 0.5f);
    tone.set ("lfo.length", choice ("lfo", "length", "1 bar"));
    CHECK_NEAR (movedBy (tone), 0.5, 0.01);

    tone.set ("lfo.amount1", 0.25f);                // -50%
    CHECK_NEAR (movedBy (tone), -0.5, 0.01);

    tone.set ("lfo.depth", 0.5f);
    CHECK_NEAR (movedBy (tone), -0.25, 0.01);

    tone.set ("lfo.on", 0.0f);
    CHECK_NEAR (movedBy (tone), 0.0, 1e-6);
}

TEST_CASE ("LFO: each control it moves has a range of its own around where it is set, which the LFO stretches, squeezes or slides along all at once")
{
    // A square wave tied to a bar: at the bottom for the first half, at the top for the second.
    Tone tone = toneOf ({ "filter", "volume" });
    const auto cutoff = moveWithLfo (tone, "filter.cutoff");
    const auto level = moveWithLfo (tone, "volume.level");
    tone.set ("lfo.shape", choice ("lfo", "shape", "Square"));
    tone.set ("lfo.length", choice ("lfo", "length", "1 bar"));
    setRouteRange (tone, cutoff, -0.2f, 0.3f);
    setRouteRange (tone, level, 0.0f, -0.5f);
    CHECK_NEAR (tone.findBlock ("lfo")->params.at ("start1"), 0.4, 1e-6);
    CHECK_NEAR (tone.findBlock ("lfo")->params.at ("amount1"), 0.65, 1e-6);

    const auto movedAt = [&tone] (double beats, const char* key)
    {
        const auto chain = buildChain (tone);
        std::vector<float> l, r;
        runChain (*chain, std::vector<float> ((size_t) (beats / beatsPerSample), 0.0f), l, r, beatsPerSample);
        int block = 0, param = 0;
        chain->resolve (key, block, param);
        return chain->offset (block, param);
    };
    CHECK_NEAR (movedAt (1.0, "filter.cutoff"), -0.2, 1e-4);        // the bottom of the wave: its start
    CHECK_NEAR (movedAt (3.0, "filter.cutoff"), 0.3, 1e-4);         // the top: its end
    CHECK_NEAR (movedAt (1.0, "volume.level"), 0.0, 1e-4);
    CHECK_NEAR (movedAt (3.0, "volume.level"), -0.5, 1e-4);

    // Depth scales every range, both ends.
    tone.set ("lfo.depth", 0.5f);
    CHECK_NEAR (movedAt (1.0, "filter.cutoff"), -0.1, 1e-4);
    CHECK_NEAR (movedAt (3.0, "filter.cutoff"), 0.15, 1e-4);

    // Size and offset stretch, squeeze and slide the wave along every range at once.
    tone.set ("lfo.depth", 1.0f);
    tone.set ("lfo.size", 0.25f);                   // halfway along each range
    CHECK_NEAR (movedAt (1.0, "filter.cutoff"), -0.2, 1e-4);
    CHECK_NEAR (movedAt (3.0, "filter.cutoff"), 0.05, 1e-4);
    CHECK_NEAR (movedAt (3.0, "volume.level"), -0.25, 1e-4);
    tone.set ("lfo.offset", 0.75f);                 // and half a range on
    CHECK_NEAR (movedAt (1.0, "filter.cutoff"), 0.05, 1e-4);
    CHECK_NEAR (movedAt (3.0, "filter.cutoff"), 0.3, 1e-4);
    CHECK_NEAR (movedAt (1.0, "volume.level"), -0.25, 1e-4);
    tone.set ("lfo.size", 1.0f);                    // twice along each range
    tone.set ("lfo.offset", 0.5f);
    CHECK_NEAR (movedAt (3.0, "filter.cutoff"), 0.8, 1e-4);
    CHECK (findBlockType ("lfo")->params[(size_t) findBlockType ("lfo")->findParam ("size")].text (1.0f) == "200%");
    tone.set ("lfo.size", 0.5f);

    // Saved with the tone; freed, a route's range is back at nothing.
    Tone again;
    REQUIRE (parseTone (toJson (tone), again));
    CHECK (toJson (again) == toJson (tone));
    clearRoute (tone, cutoff);
    CHECK_NEAR (tone.findBlock ("lfo")->params.at ("start1"), 0.5, 1e-6);
    CHECK_NEAR (tone.findBlock ("lfo")->params.at ("amount1"), 0.5, 1e-6);

    // A tone saved before routes had a start reads as starting where the control is set.
    REQUIRE (parseTone (R"({ "id": "old", "chain": [
        { "id": "lfo", "type": "lfo", "params": { "amount1": 0.75 }, "targets": [ "filter.cutoff" ] },
        { "id": "filter", "type": "filter" } ] })", again));
    CHECK_NEAR (buildChain (again)->get ("lfo.start1"), 0.5, 1e-6);
}

TEST_CASE ("LFO: two LFOs on one control add up, and its own controls and switches are left alone")
{
    Tone tone = toneOf ({ "filter" });
    moveWithLfo (tone, "filter.cutoff", 0.3f);
    tone.findBlock ("lfo")->targets = { "filter.cutoff", "filter.on", "lfo.depth" };
    tone.set ("lfo.amount2", 1.0f);
    tone.set ("lfo.amount3", 1.0f);
    tone.set ("lfo.length", choice ("lfo", "length", "1 bar"));
    tone.chain.push_back (makeBlock (*findBlockType ("lfo"), tone));
    tone.chain.back().targets = { "filter.cutoff" };
    tone.set ("lfo-2.amount1", 0.6f);              // +20%
    tone.set ("lfo-2.length", choice ("lfo", "length", "1 bar"));

    const auto chain = buildChain (tone);
    std::vector<float> l, r;
    runChain (*chain, std::vector<float> ((size_t) (2.0 / beatsPerSample), 0.0f), l, r, beatsPerSample);
    CHECK_NEAR (chain->get ("filter.on"), 1.0, 1e-6);
    int block = 0, param = 0;
    REQUIRE (chain->resolve ("filter.cutoff", block, param));
    CHECK_NEAR (chain->offset (block, param), 0.5, 0.01);
    REQUIRE (chain->resolve ("lfo.depth", block, param));
    CHECK (! chain->isMoved (block, param));
}

TEST_CASE ("LFO: a block that stops being moved after an edit is let go of at once")
{
    Tone tone = toneOf ({ "filter" });
    moveWithLfo (tone, "filter.cutoff", 1.0f);
    tone.set ("lfo.length", choice ("lfo", "length", "1 bar"));
    const auto before = buildChain (tone);
    std::vector<float> l, r;
    const std::vector<float> silence ((size_t) (2.0 / beatsPerSample), 0.0f);
    runChain (*before, silence, l, r, beatsPerSample);
    int block = 0, param = 0;
    REQUIRE (before->resolve ("filter.cutoff", block, param));
    CHECK (before->offset (block, param) > 0.5f);

    removeBlock (tone, "lfo");
    const auto after = Chain::build (tone, resources(), sr, before);
    runChain (*after, std::vector<float> (64, 0.0f), l, r, beatsPerSample);
    REQUIRE (after->resolve ("filter.cutoff", block, param));
    CHECK (after->offset (block, param) == 0.0f);
}

TEST_CASE ("LFO: it leaves the sound itself alone")
{
    const auto in = sine (330.0, sr, 4800, 0.2f);
    std::vector<float> with, without, r;
    runChain (*buildChain (toneOf ({ "lfo", "chorus" })), in, with, r, beatsPerSample);
    runChain (*buildChain (toneOf ({ "chorus" })), in, without, r, beatsPerSample);
    CHECK (with == without);
}

// --- the effects made to be moved ------------------------------------------------------------

TEST_CASE ("Filter: low pass, band pass and high pass around a cutoff that can be swept fast")
{
    Tone tone = toneOf ({ "filter" });
    tone.set ("filter.cutoff", 0.5f);              // 800 Hz
    tone.set ("filter.resonance", 0.1f);           // gentle
    const auto levelAt = [&tone] (const char* mode, double hz)
    {
        Tone t = tone;
        t.set ("filter.mode", choice ("filter", "mode", mode));
        std::vector<float> l, r;
        runChain (*buildChain (t), sine (hz, sr, 24000, 0.1f), l, r);
        return db (rms (l.data() + 12000, 12000)) - db (0.1 / std::sqrt (2.0));
    };

    CHECK (levelAt ("Low pass", 100.0) > -3.0);
    CHECK (levelAt ("Low pass", 6400.0) < -30.0);
    CHECK (levelAt ("High pass", 6400.0) > -3.0);
    CHECK (levelAt ("High pass", 100.0) < -30.0);
    CHECK (levelAt ("Band pass", 800.0) > -1.0);
    CHECK (levelAt ("Band pass", 100.0) < -12.0);
    CHECK (levelAt ("Band pass", 6400.0) < -12.0);

    // More resonance, a peak at the cutoff.
    tone.set ("filter.resonance", 0.8f);
    CHECK (levelAt ("Low pass", 800.0) > levelAt ("Low pass", 200.0) + 6.0);

    // What the interface draws agrees with what is heard.
    const auto* type = findBlockType ("filter");
    const float params[] = { choice ("filter", "mode", "Low pass"), 0.5f, 0.1f, 1.0f }, readouts[] = { 0.5f, 0.0f };
    CHECK (type->scope.response (params, readouts, 100.0) > -3.0f);
    CHECK (type->scope.response (params, readouts, 6400.0) < -30.0f);

    // Swept from end to end every 1/32 at full resonance, it stays finite and bounded.
    Tone swept = tone;
    swept.set ("filter.resonance", 1.0f);
    moveWithLfo (swept, "filter.cutoff", 1.0f);
    swept.set ("filter.cutoff", 0.0f);
    swept.set ("lfo.shape", choice ("lfo", "shape", "Square"));
    swept.set ("lfo.length", choice ("lfo", "length", "1/32"));
    std::vector<float> l, r;
    runChain (*buildChain (swept), pluck (110.0, sr, 96000, 0.5f), l, r, beatsPerSample);
    CHECK (allFinite (l));
    CHECK (peak (l) < 4.0f);
}

TEST_CASE ("Phaser: notches where it is set, deeper with feedback, and moving it moves them")
{
    const auto levelAt = [] (float position, float feedback, double hz)
    {
        Tone tone = toneOf ({ "phaser" });
        tone.set ("phaser.position", position);
        tone.set ("phaser.feedback", feedback);
        std::vector<float> l, r;
        runChain (*buildChain (tone), sine (hz, sr, 24000, 0.1f), l, r);
        return db (rms (l.data() + 12000, 12000)) - db (0.1 / std::sqrt (2.0));
    };

    // With four stages the copy is turned half a turn where they all sit: the notch.
    const double notch = 120.0 * std::pow (40.0, 0.3);
    CHECK (levelAt (0.3f, 0.0f, notch) < -20.0);
    CHECK (levelAt (0.3f, 0.0f, notch * 4.0) > -6.0);
    CHECK (levelAt (0.7f, 0.0f, notch) > -6.0);

    const auto* type = findBlockType ("phaser");
    const float params[] = { 0.3f, 0.0f, 0.0f, 0.5f }, readouts[] = { 0.3f, 0.0f };
    CHECK (type->scope.response (params, readouts, notch) < -20.0f);
    CHECK_NEAR (type->scope.response (params, readouts, notch * 4.0), levelAt (0.3f, 0.0f, notch * 4.0), 1.0);

    // Every number of stages and the most feedback stay bounded.
    for (int stages = 0; stages < 4; ++stages)
    {
        Tone tone = toneOf ({ "phaser" });
        tone.set ("phaser.stages", stepValue (stages, 4));
        tone.set ("phaser.feedback", 1.0f);
        moveWithLfo (tone, "phaser.position", 1.0f);
        tone.set ("lfo.length", choice ("lfo", "length", "1/16"));
        std::vector<float> l, r;
        runChain (*buildChain (tone), pluck (110.0, sr, 48000, 0.5f), l, r, beatsPerSample);
        CHECK (allFinite (l));
        CHECK (peak (l) < 4.0f);
    }
}

TEST_CASE ("Pan: places the guitar between the sides, as loud wherever it is")
{
    const auto sides = [] (float position)
    {
        Tone tone = toneOf ({ "pan" });
        tone.set ("pan.position", position);
        std::vector<float> l, r;
        runChain (*buildChain (tone), sine (220.0, sr, 9600, 0.1f), l, r);
        return std::pair<double, double> { rms (l.data() + 4800, 4800), rms (r.data() + 4800, 4800) };
    };

    const auto centre = sides (0.5f), left = sides (0.0f), right = sides (1.0f), between = sides (0.3f);
    CHECK_NEAR (centre.first, 0.1 / std::sqrt (2.0), 1e-3);
    CHECK_NEAR (centre.second, centre.first, 1e-4);
    CHECK (right.first < 1.0e-4);
    CHECK (left.second < 1.0e-4);
    CHECK (between.first > between.second);
    for (const auto& s : { centre, left, right, between })
        CHECK_NEAR (s.first * s.first + s.second * s.second, 2.0 * centre.first * centre.first, 1e-4);

    CHECK (findBlockType ("pan")->params[0].text (0.5f) == "Centre");
    CHECK (findBlockType ("pan")->params[0].text (0.0f) == "L 100");
}

TEST_CASE ("Performance: an LFO costs a full chain little")
{
    Tone tone = defaultTone ("modern-raw");
    for (const char* extra : { "filter", "delay", "reverb", "volume" })
        tone.chain.push_back (makeBlock (*findBlockType (extra), tone));
    Tone moving = tone;
    moveWithLfo (moving, "filter.cutoff", 0.5f);
    moveWithLfo (moving, "volume.level", -0.3f);

    const auto in = pluck (82.4, sr, 48000 * 4, 0.3f);
    const auto load = [&in] (const Tone& t)
    {
        const auto chain = buildChain (t);
        std::vector<float> l ((size_t) maxProcessSize), r ((size_t) maxProcessSize);
        const auto start = std::chrono::steady_clock::now();
        for (int pos = 0; pos + maxProcessSize <= (int) in.size(); pos += maxProcessSize)
            chain->process (in.data() + pos, l.data(), r.data(), maxProcessSize, { pos * beatsPerSample, beatsPerSample });
        return 100.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count() / 4.0;
    };

    const double still = load (tone), moved = load (moving);
    std::printf ("    still %5.1f%% of one core, with an LFO %5.1f%%\n", still, moved);
    CHECK (moved < 1.5 * still + 1.0);
}
