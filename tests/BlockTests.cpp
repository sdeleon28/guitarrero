#include "TestFramework.h"
#include "TestHelpers.h"

#include <chrono>
#include <set>

#include "guitarrero/AmpModel.h"
#include "guitarrero/Compressor.h"
#include "guitarrero/Song.h"
#include "guitarrero/Stutter.h"

using namespace guitarrero;
using namespace helpers;

namespace
{
    constexpr double sr = 48000.0;

    double db (double linear) { return 20.0 * std::log10 (linear + 1.0e-12); }

    /// A tone of just the named kinds of block, each at its factory settings.
    Tone toneOf (std::initializer_list<const char*> types)
    {
        Tone tone;
        tone.id = "test";
        for (const char* type : types)
            tone.chain.push_back (makeBlock (*findBlockType (type), tone));
        if (auto* amp = tone.findBlock ("amp"))
            amp->choice = "clean-glass";
        return tone;
    }

    /// Steady-state level of the left output for a sine, in dB.
    double levelDb (Chain& chain, double frequency = 220.0, float amplitude = 0.02f)
    {
        std::vector<float> l, r;
        runChain (chain, sine (frequency, sr, 48000, amplitude), l, r);
        return db (rms (l.data() + 24000, 24000));
    }
}

// --- Catalogue ------------------------------------------------------------------

TEST_CASE ("Blocks: every kind is well formed")
{
    std::set<std::string> ids;
    for (const auto* type : blockCatalogue())
    {
        CHECK (ids.insert (type->id).second);
        CHECK (std::string (type->id).find ('.') == std::string::npos);
        CHECK (std::string (type->name).size() > 0);
        CHECK (std::string (type->category).size() > 0);
        CHECK ((int) type->params.size() <= maxBlockParams);
        CHECK (findBlockType (type->id) == type);

        std::set<std::string> params;
        for (int i = 0; i < (int) type->params.size(); ++i)
        {
            const auto& param = type->params[(size_t) i];
            CHECK (params.insert (param.id).second);
            CHECK (std::string (param.id) != "on");          // reserved for the block's switch
            CHECK (std::string (param.id).find ('.') == std::string::npos);
            CHECK (param.defaultValue >= 0.0f && param.defaultValue <= 1.0f);
            CHECK (type->findParam (param.id) == i);
            for (float v : { 0.0f, 0.5f, 1.0f })
                CHECK (! param.text (v).empty());
        }
        CHECK (type->findParam ("no-such-control") == -1);

        if (type->choiceName != nullptr)
        {
            CHECK (! type->choices.empty());
            CHECK (type->findChoice (type->choices.front().id) != nullptr);
            CHECK (type->findChoice ("nope") == nullptr);
        }

        // One can be made and run without anything else around it.
        auto block = type->create (resources(), type->choices.empty() ? std::string() : type->choices.front().id);
        REQUIRE (block != nullptr);
        block->prepare (sr);
        std::vector<float> l (64, 0.01f), r (64, 0.01f);
        block->process (l.data(), r.data(), 64, {});
        CHECK (allFinite (l));
    }
    CHECK (findBlockType ("teleporter") == nullptr);
    CHECK (findBlockType ("") == nullptr);
}

TEST_CASE ("Blocks: the ids saved in existing libraries still resolve")
{
    // Tones and automation on disk refer to these. Entries may be added, never removed or renamed.
    const struct { const char* type; std::initializer_list<const char*> params; } frozen[] = {
        { "gate", { "threshold", "close", "hold", "release", "depth" } },
        { "transpose", { "shift", "mix" } },
        { "downtuner", { "mix" } },
        { "uptuner", { "mix" } },
        { "comp", { "amount", "level" } },
        { "soften", { "amount", "time" } },
        { "wah", { "position", "peak", "auto", "mix" } },
        { "boost", { "drive", "tone", "level" } },
        { "amp", { "gain", "bass", "mid", "treble", "presence", "master" } },
        { "cab", {} },
        { "eq", { "lowCut", "mid", "midFreq", "highCut" } },
        { "geq", { "hz31", "hz62", "hz125", "hz250", "hz500", "k1", "k2", "k4", "k8", "k16", "level" } },
        { "stutter", { "rate", "depth" } },
        { "chorus", { "rate", "depth", "mix" } },
        { "delay", { "time", "feedback", "mix" } },
        { "reverb", { "decay", "mix" } },
        { "volume", { "level" } },
    };
    for (const auto& kind : frozen)
    {
        const auto* type = findBlockType (kind.type);
        REQUIRE (type != nullptr);
        for (const char* param : kind.params)
            CHECK (type->findParam (param) >= 0);
    }

    for (const char* id : { "modern-raw", "modern-tight", "boogie-mark", "boogie-recto", "clean-glass", "clean-twin" })
    {
        CHECK (findAmp (id) >= 0);
        CHECK (findBlockType ("amp")->findChoice (id) != nullptr);
    }
    for (const char* id : { "mesa-os-4x12", "v30-studio-mix", "bogren-rhythm", "bogren-clean" })
    {
        CHECK (findCab (id) >= 0);
        CHECK (findBlockType ("cab")->findChoice (id) != nullptr);
    }
    CHECK (findAmp ("plexi-from-the-future") == -1);
    CHECK (findCab ("") == -1);
}

TEST_CASE ("Blocks: every amp and cabinet of the catalogue is bundled")
{
    std::set<std::string> ids;
    for (const auto& amp : ampCatalogue())
    {
        CHECK (ids.insert (amp.id).second);
        CHECK (slugify (amp.id) == amp.id);
        CHECK (resources().capture (amp.id) != nullptr);
        CHECK (! resources().capture (amp.id)->empty());
    }
    for (const auto& cab : cabCatalogue())
    {
        CHECK (ids.insert (cab.id).second);
        CHECK (resources().cabinet (cab.id) != nullptr);
    }
    CHECK (resources().capture ("nope") == nullptr);
    CHECK (resources().cabinet ("nope") == nullptr);
}

// --- AmpModel ---------------------------------------------------------------------

TEST_CASE ("AmpModel: rejects garbage and reports why")
{
    AmpModel model;
    std::string error;
    const std::string garbage = "this is not a capture";
    CHECK (! model.load (garbage.data(), garbage.size(), &error));
    CHECK (! error.empty());
    CHECK (! model.isLoaded());
}

TEST_CASE ("AmpModel: every bundled capture loads, runs, is loudness matched and idles in silence")
{
    for (const auto& amp : ampCatalogue())
    {
        const auto& data = *resources().capture (amp.id);
        AmpModel model;
        std::string error;
        REQUIRE (model.load (data.data(), data.size(), &error));
        CHECK_NEAR (model.expectedSampleRate(), 48000.0, 1.0);
        model.prepare (sr, 256);

        // A capture rarely idles at exactly zero on its own; the offset is taken
        // out so that nothing thumps through the filters after it.
        std::vector<float> silence (256, 0.0f), idle (256, 1.0f);
        model.process (silence.data(), idle.data(), 256);
        CHECK (db (peak (idle)) < -100.0);

        const auto in = pluck (110.0, sr, 24000, 0.25f);
        std::vector<float> out (in.size());
        for (int pos = 0; pos < (int) in.size(); pos += 256)
            model.process (in.data() + pos, out.data() + pos, std::min (256, (int) in.size() - pos));

        CHECK (allFinite (out));
        const double level = db (rms (out));
        std::printf ("    %-14s normalisation %+6.1f dB, pluck level %6.1f dBFS\n", amp.name, db (model.normalisationGain()), level);
        CHECK (level > -40.0);
        CHECK (level < -6.0);
    }
}

TEST_CASE ("AmpModel: a loudness measurement made earlier can be supplied instead of repeated")
{
    const auto& data = *resources().capture ("modern-raw");
    AmpModel measured, supplied;
    measured.load (data.data(), data.size());
    supplied.load (data.data(), data.size());
    measured.prepare (sr, 256);

    const auto start = std::chrono::steady_clock::now();
    supplied.setCalibration (sr, measured.normalisationGain());
    supplied.prepare (sr, 256);
    const double quick = std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();
    CHECK_NEAR (supplied.normalisationGain(), measured.normalisationGain(), 1e-9);

    const auto in = pluck (110.0, sr, 4096, 0.25f);
    std::vector<float> a (in.size()), b (in.size());
    for (int pos = 0; pos < 4096; pos += 256)
    {
        measured.process (in.data() + pos, a.data() + pos, 256);
        supplied.process (in.data() + pos, b.data() + pos, 256);
    }
    CHECK_NEAR (db (rms (a)), db (rms (b)), 0.1);
    std::printf ("    preparing with a known measurement took %.0f ms\n", quick * 1000.0);
}

// --- Chain -------------------------------------------------------------------------

TEST_CASE ("Chain: every amp's factory tone gives healthy, bounded output and silence for silence")
{
    const auto in = pluck (82.4, sr, 48000, 0.3f);
    for (const auto& amp : ampCatalogue())
    {
        const auto chain = buildChain (defaultTone (amp.id));
        std::vector<float> l, r;

        runChain (*chain, std::vector<float> (24000, 0.0f), l, r);
        CHECK (db (peak (l)) < -80.0);

        runChain (*chain, in, l, r);
        CHECK (allFinite (l));
        CHECK (allFinite (r));
        const double level = db (rms (l));
        std::printf ("    %-14s %6.1f dBFS rms, peak %.2f\n", amp.name, level, peak (l));
        CHECK (level > -40.0);
        CHECK (level < -3.0);
        CHECK_NEAR (db (rms (r)), level, 0.01);     // mono chain: both sides the same
    }
}

TEST_CASE ("Chain: an empty chain passes the guitar through to both sides")
{
    Tone tone;
    const auto chain = buildChain (tone);
    CHECK (chain->numBlocks() == 0);
    std::vector<float> l, r;
    const auto in = sine (220.0, sr, 1024, 0.1f);
    runChain (*chain, in, l, r);
    CHECK (l == in);
    CHECK (r == in);
}

TEST_CASE ("Chain: blocks of a kind this version does not know are left out, not fatal")
{
    Tone tone = toneOf ({ "amp", "cab" });
    BlockState future;
    future.id = "shimmer";
    future.type = "shimmer-from-2030";
    tone.chain.insert (tone.chain.begin() + 1, future);

    const auto chain = buildChain (tone);
    CHECK (chain->numBlocks() == 2);
    CHECK (chain->findBlock ("shimmer") == -1);
    CHECK (chain->findBlock ("cab") == 1);
    CHECK (levelDb (*chain) > -60.0);
}

TEST_CASE ("Chain: controls are found and set by key")
{
    Tone tone = toneOf ({ "gate", "amp", "delay" });
    tone.set ("amp.gain", 0.3f);
    tone.set ("delay.on", 0.0f);
    const auto chain = buildChain (tone);

    int block = -1, param = -1;
    REQUIRE (chain->resolve ("amp.gain", block, param));
    CHECK (block == 1);
    CHECK (param == findBlockType ("amp")->findParam ("gain"));
    CHECK (chain->blockId (1) == "amp");
    CHECK (std::string (chain->blockType (1).id) == "amp");
    REQUIRE (chain->resolve ("delay.on", block, param));
    CHECK (block == 2);
    CHECK (param == Chain::switchIndex);
    CHECK (! chain->resolve ("amp.warp", block, param));
    CHECK (! chain->resolve ("reverb.mix", block, param));
    CHECK (! chain->resolve ("nodot", block, param));

    CHECK_NEAR (chain->get ("amp.gain"), 0.3, 1e-6);
    CHECK_NEAR (chain->get ("amp.bass"), 0.5, 1e-6);          // never set: the default
    CHECK_NEAR (chain->get ("delay.on"), 0.0, 1e-6);
    CHECK_NEAR (chain->get ("gate.on"), 1.0, 1e-6);
    CHECK_NEAR (chain->get ("nope.gain", 0.77f), 0.77, 1e-6);

    chain->set ("amp.gain", 0.8f);
    chain->set ("delay.on", 1.0f);
    chain->set ("nope.gain", 1.0f);
    CHECK_NEAR (chain->get ("amp.gain"), 0.8, 1e-6);
    CHECK_NEAR (chain->get ("delay.on"), 1.0, 1e-6);

    // Out of range indices are ignored rather than crashing.
    chain->setParam (99, 0, 1.0f);
    chain->setParam (-1, 0, 1.0f);
    CHECK (chain->getParam (99, 0) == 0.0f);
}

TEST_CASE ("Chain: a held control ignores automation until released")
{
    const auto chain = buildChain (toneOf ({ "amp", "delay" }));
    int block = 0, gain = 0, sw = 0, delayBlock = 0;
    REQUIRE (chain->resolve ("amp.gain", block, gain));
    REQUIRE (chain->resolve ("delay.on", delayBlock, sw));

    chain->automate (block, gain, 0.2f);
    CHECK_NEAR (chain->get ("amp.gain"), 0.2, 1e-6);

    chain->setHeld (block, gain, true);
    chain->setHeld (delayBlock, sw, true);
    chain->automate (block, gain, 0.9f);
    chain->automate (delayBlock, sw, 0.0f);
    CHECK_NEAR (chain->get ("amp.gain"), 0.2, 1e-6);
    CHECK_NEAR (chain->get ("delay.on"), 1.0, 1e-6);

    // Other controls of the same block carry on, and the player's own hand still works.
    chain->automate (block, findBlockType ("amp")->findParam ("bass"), 0.9f);
    CHECK_NEAR (chain->get ("amp.bass"), 0.9, 1e-6);
    chain->setParam (block, gain, 0.4f);
    CHECK_NEAR (chain->get ("amp.gain"), 0.4, 1e-6);

    chain->releaseAll();
    chain->automate (block, gain, 0.9f);
    chain->automate (delayBlock, sw, 0.0f);
    CHECK_NEAR (chain->get ("amp.gain"), 0.9, 1e-6);
    CHECK_NEAR (chain->get ("delay.on"), 0.0, 1e-6);
}

TEST_CASE ("Chain: the order of the blocks is the order of the sound")
{
    // A delay before a high gain amp gets its repeats squashed up to the level of
    // the note; after the amp they stay as quiet echoes.
    const auto tailDb = [] (std::initializer_list<const char*> order)
    {
        Tone tone = toneOf (order);
        tone.findBlock ("amp")->choice = "modern-raw";
        tone.set ("delay.time", 0.35f);
        tone.set ("delay.mix", 0.3f);
        const auto chain = buildChain (tone);
        auto in = sine (220.0, sr, 4800, 0.2f);
        in.resize (48000, 0.0f);
        std::vector<float> l, r;
        runChain (*chain, in, l, r);
        return db (rms (l.data() + 16000, 6000)) - db (rms (l.data() + 1000, 3000));
    };

    const double before = tailDb ({ "delay", "amp" });
    const double after = tailDb ({ "amp", "delay" });
    std::printf ("    first repeat against the note: delay first %+.1f dB, amp first %+.1f dB\n", before, after);
    CHECK (before > after + 6.0);
}

TEST_CASE ("Chain: switching a block on and off does not click, and off means untouched")
{
    Tone tone = toneOf ({ "amp", "boost" });
    tone.set ("boost.on", 0.0f);
    const auto chain = buildChain (tone);
    const double without = levelDb (*chain);

    chain->set ("boost.on", 1.0f);
    levelDb (*chain);
    CHECK (std::fabs (levelDb (*chain) - without) > 1.0);

    // Toggle mid-note and look for a step bigger than the sine makes by itself.
    const auto in = sine (220.0, sr, 96000, 0.02f);
    std::vector<float> l, r;
    runChain (*chain, in, l, r);
    float steady = 0.0f;
    for (size_t i = 48001; i < l.size(); ++i)
        steady = std::max (steady, std::fabs (l[i] - l[i - 1]));

    float worst = 0.0f, last = l.back();
    for (int round = 0; round < 6; ++round)
    {
        chain->set ("boost.on", round % 2 == 0 ? 0.0f : 1.0f);
        runChain (*chain, std::vector<float> (in.begin(), in.begin() + 9600), l, r);
        for (float s : l)
        {
            worst = std::max (worst, std::fabs (s - last));
            last = s;
        }
    }
    CHECK (worst < 3.0f * steady);

    chain->set ("boost.on", 0.0f);
    levelDb (*chain);
    CHECK_NEAR (levelDb (*chain), without, 0.05);
}

TEST_CASE ("Chain: a block switched off forgets its tail")
{
    Tone tone = toneOf ({ "amp", "delay" });
    tone.set ("delay.feedback", 0.9f);
    tone.set ("delay.mix", 1.0f);
    const auto chain = buildChain (tone);
    std::vector<float> l, r;

    runChain (*chain, sine (220.0, sr, 24000, 0.2f), l, r);
    chain->set ("delay.on", 0.0f);
    runChain (*chain, std::vector<float> (24000, 0.0f), l, r);

    // Back on with nothing playing: the old repeats must not come back.
    chain->set ("delay.on", 1.0f);
    runChain (*chain, std::vector<float> (48000, 0.0f), l, r);
    CHECK (db (peak (l)) < -70.0);
}

TEST_CASE ("Chain: stereo blocks widen the sound and a mono block after them narrows it again")
{
    const auto sideDb = [] (std::initializer_list<const char*> order)
    {
        Tone tone = toneOf (order);
        tone.set ("reverb.mix", 1.0f);
        const auto chain = buildChain (tone);
        std::vector<float> l, r;
        runChain (*chain, pluck (110.0, sr, 48000, 0.25f), l, r);
        std::vector<float> side (l.size());
        for (size_t i = 0; i < l.size(); ++i)
            side[i] = 0.5f * (l[i] - r[i]);
        return db (rms (side));
    };

    CHECK (sideDb ({ "amp", "reverb" }) > -60.0);                // the two sides differ
    CHECK (sideDb ({ "amp", "reverb", "volume" }) > -60.0);      // and a stereo block keeps them apart
    CHECK (sideDb ({ "amp", "reverb", "eq" }) < -120.0);         // a mono block hears both together
    CHECK (sideDb ({ "amp" }) < -120.0);
}

TEST_CASE ("Chain: rebuilding after an edit carries the unchanged blocks over")
{
    Tone tone = toneOf ({ "amp", "delay" });
    tone.set ("delay.feedback", 0.8f);
    tone.set ("delay.mix", 1.0f);
    auto chain = buildChain (tone);
    std::vector<float> l, r;
    runChain (*chain, sine (220.0, sr, 24000, 0.2f), l, r);

    // Add a block in front and move the delay: its repeats must keep ringing.
    tone.chain.insert (tone.chain.begin(), makeBlock (*findBlockType ("gate"), tone));
    tone.set ("gate.on", 0.0f);
    std::swap (tone.chain[1], tone.chain[2]);
    tone.set ("amp.gain", 0.21f);
    const auto edited = Chain::build (tone, resources(), sr, chain);
    CHECK (edited->numBlocks() == 3);
    CHECK_NEAR (edited->get ("amp.gain"), 0.21, 1e-6);          // carried over blocks take the tone's new settings
    runChain (*edited, std::vector<float> (24000, 0.0f), l, r);
    CHECK (db (rms (l.data() + 12000, 12000)) > -65.0);         // quiet through the turned-down amp, but there

    // Without the old chain to draw on, the same tone starts from silence.
    const auto fresh = buildChain (tone);
    runChain (*fresh, std::vector<float> (24000, 0.0f), l, r);
    CHECK (db (peak (l)) < -80.0);

    // A block given another variant is a new block: nothing of the old one is kept.
    tone.findBlock ("amp")->choice = "clean-twin";
    const auto swapped = Chain::build (tone, resources(), sr, edited);
    CHECK (swapped->numBlocks() == 3);
    CHECK (levelDb (*swapped) > -65.0);
}

TEST_CASE ("Chain: two amps in one tone both run")
{
    Tone tone = toneOf ({ "amp" });
    const double one = levelDb (*buildChain (tone), 220.0, 0.005f);
    tone.chain.push_back (makeBlock (*findBlockType ("amp"), tone));
    CHECK (tone.chain.back().id == "amp-2");
    tone.chain.back().choice = "modern-raw";
    const auto chain = buildChain (tone);
    CHECK (chain->numBlocks() == 2);
    CHECK (levelDb (*chain, 220.0, 0.005f) > one + 6.0);        // the second, high gain amp lifts a quiet note a long way
}

// --- The blocks themselves --------------------------------------------------------------

TEST_CASE ("Gate: keeps a high gain amp quiet between notes")
{
    std::vector<float> noise (48000);
    unsigned int seed = 5;
    for (auto& sample : noise)
    {
        seed = seed * 1664525u + 1013904223u;
        sample = 0.0005f * ((float) (seed >> 8) / 8388608.0f - 1.0f);     // hum and hiss at -62 dBFS
    }

    Tone tone = defaultTone ("modern-raw");
    const auto level = [&] (bool gateOn)
    {
        tone.set ("gate.on", gateOn ? 1.0f : 0.0f);
        const auto chain = buildChain (tone);
        std::vector<float> l, r;
        runChain (*chain, noise, l, r);
        return db (rms (l.data() + 24000, 24000));
    };

    const double open = level (false), gated = level (true);
    std::printf ("    idle noise: gate off %.1f dBFS, gate on %.1f dBFS\n", open, gated);
    CHECK (open > -45.0);
    CHECK (gated < open - 40.0);
}

TEST_CASE ("Gate: out of the box a mute is cut at once and a chord rings on below the threshold")
{
    const auto* gate = findBlockType ("gate");
    const auto reading = [gate] (const char* id, float v) { return gate->params[(size_t) gate->findParam (id)].text (v); };
    const auto factory = [gate, &reading] (const char* id) { return reading (id, gate->params[(size_t) gate->findParam (id)].defaultValue); };
    CHECK (factory ("threshold") == "-49 dB");
    CHECK (factory ("close") == "-15 dB");
    CHECK (factory ("hold") == "10 ms");
    CHECK (factory ("release") == "30 ms");
    CHECK (factory ("depth") == "Full");
    CHECK (reading ("depth", 0.5f) == "-50 dB");
    CHECK (reading ("release", 0.0f) == "5 ms");
    CHECK (reading ("release", 1.0f) == "500 ms");

    // A note, then what is left of it: the low ring of a chord at -58 dBFS, or a mute at -75.
    const auto afterNote = [] (float leftDb)
    {
        auto in = sine (110.0, sr, 24000, dbToGain (-12.0f));
        const auto rest = sine (110.0, sr, 24000, dbToGain (leftDb));
        for (int i = 9600; i < 24000; ++i)
            in[(size_t) i] = rest[(size_t) i];
        const auto chain = buildChain (toneOf ({ "gate" }));
        std::vector<float> l, r;
        runChain (*chain, in, l, r);
        return l;
    };

    const auto ringing = afterNote (-58.0f);
    CHECK_NEAR (db (rms (ringing.data() + 14400, 9600)), -58.0 - 3.0, 0.1);

    const auto muted = afterNote (-75.0f);
    CHECK (db (rms (muted.data() + 9600 + 3600, 1200)) < -75.0 - 3.0 - 40.0);     // 75 ms after the mute
    CHECK (db (rms (muted.data() + 14400, 9600)) < -150.0);

    // With some depth left, a shut gate only turns it down.
    Tone shallow = toneOf ({ "gate" });
    shallow.set ("gate.depth", 0.25f);
    const auto chain = buildChain (shallow);
    std::vector<float> l, r;
    runChain (*chain, sine (110.0, sr, 24000, dbToGain (-75.0f)), l, r);
    CHECK_NEAR (db (rms (l.data() + 12000, 12000)), -75.0 - 3.0 - 30.0, 0.2);
}

TEST_CASE ("Amp: the tone controls shape the sound and the master sets its level")
{
    Tone tone = toneOf ({ "amp" });
    const auto measure = [&] (const char* key, float v, double frequency)
    {
        Tone edited = tone;
        edited.set (key, v);
        return levelDb (*buildChain (edited), frequency);
    };

    CHECK (measure ("amp.bass", 1.0f, 90.0) > measure ("amp.bass", 0.0f, 90.0) + 10.0);
    CHECK (measure ("amp.treble", 1.0f, 6000.0) > measure ("amp.treble", 0.0f, 6000.0) + 10.0);
    CHECK (measure ("amp.mid", 1.0f, 700.0) > measure ("amp.mid", 0.0f, 700.0) + 10.0);
    CHECK (measure ("amp.master", 1.0f, 220.0) > measure ("amp.master", 0.3f, 220.0) + 15.0);
    CHECK (measure ("amp.master", 0.0f, 220.0) < -100.0);
}

TEST_CASE ("Cab: changes the tone, and each cabinet sounds different")
{
    Tone bare = toneOf ({ "amp" });
    Tone withCab = toneOf ({ "amp", "cab" });
    const double fizzBare = levelDb (*buildChain (bare), 9000.0);
    withCab.findBlock ("cab")->choice = "mesa-os-4x12";
    const double fizzMesa = levelDb (*buildChain (withCab), 9000.0);
    CHECK (fizzMesa < fizzBare - 6.0);      // a guitar speaker rolls the top end off

    std::set<int> levels;
    for (const auto& cab : cabCatalogue())
    {
        withCab.findBlock ("cab")->choice = cab.id;
        levels.insert ((int) std::lround (10.0 * levelDb (*buildChain (withCab), 3000.0)));
    }
    CHECK (levels.size() == cabCatalogue().size());
}

TEST_CASE ("Delay and reverb: add a tail, in stereo")
{
    for (const char* kind : { "delay", "reverb" })
    {
        Tone tone = toneOf ({ "amp", kind });
        auto in = sine (440.0, sr, 4800, 0.2f);
        in.resize (48000, 0.0f);
        std::vector<float> l, r;

        tone.set (std::string (kind) + ".on", 0.0f);
        runChain (*buildChain (tone), in, l, r);
        const double dry = db (rms (l.data() + 19200, 9600));
        CHECK (dry < -70.0);

        tone.set (std::string (kind) + ".on", 1.0f);
        runChain (*buildChain (tone), in, l, r);
        CHECK (db (rms (l.data() + 19200, 9600) + rms (r.data() + 19200, 9600)) > dry + 20.0);
    }
}

TEST_CASE ("Delay: the repeats come a note length apart, at the tempo of the song")
{
    const auto& time = findBlockType ("delay")->params[0];
    CHECK (time.steps == 9);
    CHECK (time.text (time.defaultValue) == "1/8.");
    CHECK (time.text (0.0f) == "1/32");
    CHECK (time.text (1.0f) == "1/2");

    // Where the first repeat of a click lands, in samples.
    const auto firstRepeat = [] (const char* note, double bpm, int settle = 0)
    {
        Tone tone = toneOf ({ "delay" });
        const auto& spec = findBlockType ("delay")->params[0];
        for (int i = 0; i < spec.steps; ++i)
            if (spec.text (stepValue (i, spec.steps)) == note)
                tone.set ("delay.time", stepValue (i, spec.steps));
        tone.set ("delay.mix", 1.0f);
        tone.set ("delay.feedback", 0.0f);
        const auto chain = buildChain (tone);
        const double beatsPerSample = bpm > 0.0 ? bpm / (60.0 * sr) : 0.0;

        std::vector<float> l, r;
        if (settle > 0)
        {
            // Played at 120 bpm first: the time then has to follow the new tempo, which it glides to.
            runChain (*chain, std::vector<float> ((size_t) settle, 0.0f), l, r, 120.0 / (60.0 * sr));
            runChain (*chain, std::vector<float> ((size_t) settle, 0.0f), l, r, beatsPerSample);
        }
        std::vector<float> in (96000, 0.0f);
        in[0] = 0.5f;
        runChain (*chain, in, l, r, beatsPerSample);
        int best = 1000;
        for (int i = 1000; i < (int) l.size(); ++i)
            if (std::fabs (l[(size_t) i]) > std::fabs (l[(size_t) best]))
                best = i;
        CHECK (std::fabs (l[(size_t) best]) > 0.1f);
        return best;
    };

    // At 120 bpm a beat is 24000 samples.
    CHECK_NEAR (firstRepeat ("1/4", 120.0), 24000, 3);
    CHECK_NEAR (firstRepeat ("1/8", 120.0), 12000, 3);
    CHECK_NEAR (firstRepeat ("1/8.", 120.0), 18000, 3);
    CHECK_NEAR (firstRepeat ("1/8T", 120.0), 8000, 3);
    CHECK_NEAR (firstRepeat ("1/2", 120.0), 48000, 3);

    // A song at another tempo moves them with it, decimals and all.
    CHECK_NEAR (firstRepeat ("1/4", 95.5), 60.0 / 95.5 * sr, 3);
    CHECK_NEAR (firstRepeat ("1/16", 85.0), 15.0 / 85.0 * sr, 3);

    // With no tempo to follow it is 90 bpm, a beat of 32000 samples.
    CHECK_NEAR (firstRepeat ("1/4", 0.0), 32000, 3);
    CHECK_NEAR (firstRepeat ("1/8", 0.0), 16000, 3);

    // A delay that was running at one tempo moves to the next one's time.
    CHECK_NEAR (firstRepeat ("1/4", 90.0, 4 * 48000), 32000, 3);
}

TEST_CASE ("Volume: unity in the middle, silent at zero, +12 dB at full, and it glides")
{
    Tone tone = toneOf ({ "amp", "volume" });
    const auto chain = buildChain (tone);
    const double unity = levelDb (*chain);
    CHECK_NEAR (unity, levelDb (*buildChain (toneOf ({ "amp" }))), 0.05);

    chain->set ("volume.level", 1.0f);
    levelDb (*chain);
    CHECK_NEAR (levelDb (*chain), unity + 12.04, 0.2);
    chain->set ("volume.level", 0.25f);
    levelDb (*chain);
    CHECK_NEAR (levelDb (*chain), unity - 12.04, 0.2);

    // Drop to zero mid-note: the first samples after the change are still close to what came before.
    chain->set ("volume.level", 0.5f);
    levelDb (*chain);
    const auto in = sine (220.0, sr, 256, 0.02f);
    std::vector<float> before (128), after (128), r (128);
    chain->process (in.data(), before.data(), r.data(), 128, {});
    chain->set ("volume.level", 0.0f);
    chain->process (in.data() + 128, after.data(), r.data(), 128, {});
    CHECK (rms (after.data(), 16) > 0.5 * rms (before.data() + 112, 16));

    levelDb (*chain);
    CHECK (levelDb (*chain) < -100.0);
}

TEST_CASE ("Compressor: loud signals are turned down more than quiet ones")
{
    Compressor compressor;
    compressor.prepare (sr);
    compressor.setAmount (1.0f);
    const auto levelAfter = [&] (float amplitude)
    {
        auto signal = sine (220.0, sr, 48000, amplitude);
        compressor.process (signal.data(), (int) signal.size());
        return db (rms (signal.data() + 24000, 24000));
    };
    const double loud = levelAfter (0.5f);
    CHECK (compressor.reductionDb() < -6.0f);
    const double quiet = levelAfter (0.005f);
    CHECK (loud - quiet < 25.0);     // 40 dB apart going in
    CHECK (loud > quiet);

    // In a chain: evens out playing dynamics, and has its own level.
    Tone tone = toneOf ({ "comp", "amp" });
    tone.set ("comp.on", 0.0f);
    auto chain = buildChain (tone);
    const double spreadWithout = levelDb (*chain, 220.0, 0.1f) - levelDb (*chain, 220.0, 0.005f);

    tone.set ("comp.on", 1.0f);
    tone.set ("comp.amount", 1.0f);
    chain = buildChain (tone);
    const double quietLevel = levelDb (*chain, 220.0, 0.005f);
    CHECK (levelDb (*chain, 220.0, 0.1f) - quietLevel < spreadWithout - 6.0);

    chain->set ("comp.level", 1.0f);
    levelDb (*chain, 220.0, 0.005f);
    CHECK (levelDb (*chain, 220.0, 0.005f) > quietLevel + 8.0);
}

TEST_CASE ("Soften: takes the attack off every note and leaves the rest of it alone")
{
    // Two notes that start at full level, as a pick makes them, with the strings muted in between.
    const int gap = 24000, length = 14400;
    std::vector<float> in;
    for (int note = 0; note < 2; ++note)
    {
        in.resize (in.size() + (size_t) gap, 0.0f);
        const auto played = sine (440.0, sr, length, 0.2f);
        in.insert (in.end(), played.begin(), played.end());
    }
    const int first = gap, second = 2 * gap + length;

    struct Heard { double attack, afterTen, body; };
    const auto hear = [&] (const Tone& tone, int start)
    {
        std::vector<float> l, r;
        runChain (*buildChain (tone), in, l, r);
        CHECK (allFinite (l));
        return Heard { db (peak ({ l.begin() + start, l.begin() + start + 96 })),              // its first 2 ms
                       db (peak ({ l.begin() + start + 480, l.begin() + start + 624 })),       // 10 ms in
                       db (rms (l.data() + start + 7200, 4800)) };                           // well into the note
    };

    Tone tone = toneOf ({ "soften" });
    tone.set ("soften.amount", 0.0f);
    const auto untouched = hear (tone, first);
    CHECK_NEAR (untouched.attack, db (0.2), 0.1);
    CHECK_NEAR (untouched.body, db (0.2 / std::sqrt (2.0)), 0.1);

    tone.set ("soften.amount", 1.0f);
    const auto soft = hear (tone, first);
    CHECK (soft.attack < untouched.attack - 12.0);
    CHECK (soft.afterTen > soft.attack + 6.0);                  // it swells into the note
    CHECK_NEAR (soft.body, untouched.body, 0.3);                // which is then as loud as it was played

    // The next note, after the strings were muted, gets the same treatment.
    const auto again = hear (tone, second);
    CHECK_NEAR (again.attack, soft.attack, 1.0);
    CHECK_NEAR (again.body, untouched.body, 0.3);

    // Half way softens by about half as much, in dB.
    tone.set ("soften.amount", 0.5f);
    const auto half = hear (tone, first);
    CHECK (half.attack < untouched.attack - 5.0);
    CHECK (half.attack > soft.attack + 5.0);

    // A longer time is a slower swell.
    tone.set ("soften.amount", 1.0f);
    tone.set ("soften.time", 1.0f);
    CHECK (hear (tone, first).afterTen < soft.afterTen - 6.0);
    tone.set ("soften.time", 0.0f);
    CHECK (hear (tone, first).afterTen > soft.afterTen + 1.0);
}

TEST_CASE ("Soften: the swell takes a note length, at the tempo of the song")
{
    const auto& time = findBlockType ("soften")->params[1];
    CHECK (time.steps == 7);
    CHECK (time.text (time.defaultValue) == "1/256");
    CHECK (time.text (0.0f) == "1/512");
    CHECK (time.text (1.0f) == "1/8");

    // How long a note that starts at full level takes to come up to half of it, in milliseconds.
    const auto halfWay = [] (const char* note, double bpm)
    {
        Tone tone = toneOf ({ "soften" });
        const auto& spec = findBlockType ("soften")->params[1];
        for (int i = 0; i < spec.steps; ++i)
            if (spec.text (stepValue (i, spec.steps)) == note)
                tone.set ("soften.time", stepValue (i, spec.steps));
        tone.set ("soften.amount", 1.0f);
        std::vector<float> in (4800, 0.0f), l, r;
        const auto played = sine (440.0, sr, 96000, 0.2f);
        in.insert (in.end(), played.begin(), played.end());
        runChain (*buildChain (tone), in, l, r, bpm > 0.0 ? bpm / (60.0 * sr) : 0.0);
        for (int i = 4800; i < (int) l.size(); ++i)
            if (std::fabs (l[(size_t) i]) >= 0.1f)
                return (double) (i - 4800) / sr * 1000.0;
        return 1.0e9;
    };

    // The slow envelope closes on the note exponentially: half way after ln 2 of its time.
    const double half = std::log (2.0);
    CHECK_NEAR (halfWay ("1/16", 120.0), 125.0 * half, 4.0);
    CHECK_NEAR (halfWay ("1/16", 60.0), 250.0 * half, 6.0);
    CHECK_NEAR (halfWay ("1/8", 95.5), 30000.0 / 95.5 * half, 6.0);
    CHECK_NEAR (halfWay ("1/64", 120.0), 31.25 * half, 2.0);

    // With no tempo to follow it is 90 bpm: a sixteenth of 167 ms.
    CHECK_NEAR (halfWay ("1/16", 0.0), 15000.0 / 90.0 * half, 5.0);
}

TEST_CASE ("Soften: a note that rings is left as it is, down to the low strings")
{
    Tone tone = toneOf ({ "soften" });
    tone.set ("soften.amount", 1.0f);
    const auto chain = buildChain (tone);
    for (double note : { 82.4, 196.0, 880.0 })
        CHECK_NEAR (levelDb (*chain, note, 0.1f), db (0.1 / std::sqrt (2.0)), 0.5);

    std::vector<float> l, r;
    runChain (*chain, std::vector<float> (4800, 0.0f), l, r);
    CHECK (peak (l) == 0.0f);
}

TEST_CASE ("Wah: a peak in the middle of the guitar that its position moves from low to high")
{
    Tone tone = toneOf ({ "wah" });
    const auto chain = buildChain (tone);
    const auto settle = [&] (const char* key, float v) { chain->set (key, v); levelDb (*chain); };
    const double played = db (0.02 / std::sqrt (2.0));

    // Pedal back: the peak is down at 350 Hz and the top of the guitar is gone.
    settle ("wah.position", 0.0f);
    CHECK (levelDb (*chain, 350.0) > played);
    CHECK (levelDb (*chain, 350.0) > levelDb (*chain, 2200.0) + 15.0);
    CHECK (levelDb (*chain, 350.0) > levelDb (*chain, 80.0) + 10.0);

    // Pedal forward: it is up at 2.2 kHz, and now the bottom is gone.
    settle ("wah.position", 1.0f);
    CHECK (levelDb (*chain, 2200.0) > played);
    CHECK (levelDb (*chain, 2200.0) > levelDb (*chain, 350.0) + 15.0);

    // In between it is in between, and falls away on both sides.
    settle ("wah.position", 0.5f);
    const double centre = 350.0 * std::sqrt (2200.0 / 350.0);
    CHECK (levelDb (*chain, centre) > levelDb (*chain, 350.0) + 6.0);
    CHECK (levelDb (*chain, centre) > levelDb (*chain, 2200.0) + 6.0);

    // A sharper peak stands further above what is around it.
    const auto stands = [&] { return levelDb (*chain, centre) - levelDb (*chain, centre * 2.0); };
    settle ("wah.peak", 0.0f);
    const double broad = stands();
    settle ("wah.peak", 1.0f);
    CHECK (stands() > broad + 8.0);

    // With the mix down the guitar passes as it is.
    settle ("wah.mix", 0.0f);
    for (double note : { 110.0, 880.0, 3520.0 })
        CHECK_NEAR (levelDb (*chain, note), played, 0.05);
}

TEST_CASE ("Wah: with Auto up, playing harder opens it, and it falls back as the note dies")
{
    Tone tone = toneOf ({ "wah" });
    tone.set ("wah.position", 0.0f);

    // What is heard of a high note, well above where the peak is parked, played softly and hard.
    const auto opens = [&]
    {
        const auto chain = buildChain (tone);
        return levelDb (*chain, 2200.0, 0.3f) - levelDb (*chain, 2200.0, 0.003f);
    };
    CHECK_NEAR (opens(), 40.0, 0.5);        // parked: 40 dB apart going in, 40 dB apart coming out
    tone.set ("wah.auto", 1.0f);
    CHECK (opens() > 55.0);                 // the hard one moved the peak up to meet it

    // A hard chop: bright while it lasts, and the filter is back down a moment after it stops.
    const auto chain = buildChain (tone);
    auto in = sine (2200.0, sr, 9600, 0.3f);
    const auto quiet = sine (2200.0, sr, 48000, 0.003f);
    in.insert (in.end(), quiet.begin(), quiet.end());
    std::vector<float> l, r;
    runChain (*chain, in, l, r);
    CHECK (allFinite (l));
    const double during = db (rms (l.data() + 4800, 4800)) - db (0.3 / std::sqrt (2.0));
    const double after = db (rms (l.data() + 9600 + 38400, 9600)) - db (0.003 / std::sqrt (2.0));
    CHECK (during > after + 15.0);

    runChain (*chain, std::vector<float> (48000, 0.0f), l, r);
    CHECK (db (peak ({ l.end() - 4800, l.end() })) < -100.0);
}

TEST_CASE ("Wah: sweeping it by hand while playing stays within bounds")
{
    Tone tone = toneOf ({ "wah" });
    tone.set ("wah.peak", 1.0f);
    const auto chain = buildChain (tone);
    const auto in = pluck (196.0, sr, 96000, 0.3f);
    std::vector<float> l (in.size()), r (in.size());
    for (int pos = 0; pos < (int) in.size(); pos += 128)
    {
        // Heel to toe and back eight times a second, in the steps a control arrives in.
        chain->set ("wah.position", 0.5f + 0.5f * (float) std::sin (2.0 * 3.14159265 * 8.0 * pos / sr));
        chain->process (in.data() + pos, l.data() + pos, r.data() + pos, 128, {});
    }
    CHECK (allFinite (l));
    CHECK (peak (l) < 1.5f);
    CHECK (db (rms (l)) > -40.0);
}

TEST_CASE ("Graphic EQ: flat with its faders in the middle, and each fader moves its own octave")
{
    const auto* type = findBlockType ("geq");
    REQUIRE (type != nullptr);
    CHECK (type->faders);
    CHECK (! type->retired);
    CHECK (std::string (type->name) == "EQ");
    CHECK (type->params.front().text (0.0f) == "-12.0 dB");
    CHECK (type->params.front().text (1.0f) == "+12.0 dB");

    const struct { const char* id; double hz; } bands[] = {
        { "hz31", 31.25 }, { "hz62", 62.5 }, { "hz125", 125.0 }, { "hz250", 250.0 }, { "hz500", 500.0 },
        { "k1", 1000.0 }, { "k2", 2000.0 }, { "k4", 4000.0 }, { "k8", 8000.0 }, { "k16", 16000.0 },
    };

    // Nothing but the EQ, so that what goes in is what should come out.
    const auto chain = buildChain (toneOf ({ "geq" }));
    const double in = db (0.02 / std::sqrt (2.0));
    for (const auto& band : bands)
        CHECK_NEAR (levelDb (*chain, band.hz), in, 0.05);

    for (const auto& band : bands)
    {
        const std::string key = std::string ("geq.") + band.id;

        chain->set (key, 1.0f);
        levelDb (*chain, band.hz);
        CHECK_NEAR (levelDb (*chain, band.hz), in + 12.0, 0.5);
        // Two octaves off, in whichever direction there is room, it is nearly out of the way.
        const double away = band.hz >= 4000.0 ? band.hz / 4.0 : band.hz * 4.0;
        CHECK_NEAR (levelDb (*chain, away), in, 1.5);

        chain->set (key, 0.0f);
        levelDb (*chain, band.hz);
        CHECK_NEAR (levelDb (*chain, band.hz), in - 12.0, 0.5);

        chain->set (key, 0.75f);
        levelDb (*chain, band.hz);
        CHECK_NEAR (levelDb (*chain, band.hz), in + 6.0, 0.5);

        chain->set (key, 0.5f);
        levelDb (*chain, band.hz);
    }
    CHECK_NEAR (levelDb (*chain, 1000.0), in, 0.05);

    // The level fader moves everything.
    chain->set ("geq.level", 1.0f);
    levelDb (*chain, 300.0);
    CHECK_NEAR (levelDb (*chain, 300.0), in + 12.0, 0.1);
    chain->set ("geq.level", 0.0f);
    levelDb (*chain, 300.0);
    CHECK_NEAR (levelDb (*chain, 300.0), in - 12.0, 0.1);
}

TEST_CASE ("Graphic EQ: the EQ before it is retired")
{
    const auto* old = findBlockType ("eq");
    REQUIRE (old != nullptr);
    CHECK (old->retired);
    CHECK (! old->faders);
    CHECK (std::string (old->name) != findBlockType ("geq")->name);

    // Retired kinds come after everything the palette offers.
    bool seenRetired = false;
    for (const auto* type : blockCatalogue())
    {
        CHECK (! (seenRetired && ! type->retired));
        seenRetired = seenRetired || type->retired;
    }
}

TEST_CASE ("Graphic EQ: a tone with the EQ before it loads with a graphic EQ set to the nearest curve")
{
    const double in = db (0.02 / std::sqrt (2.0));
    const struct { const char* name; std::map<std::string, float> params; } settings[] = {
        { "as it came", {} },
        { "low cut at 80 Hz, high cut at 10 kHz", { { "lowCut", 0.4627f }, { "highCut", 0.699f } } },
        { "low cut at 180 Hz, high cut at 9 kHz", { { "lowCut", 0.7334f }, { "highCut", 0.653f } } },
        { "mids up 9 dB at 900 Hz", { { "mid", 0.875f } } },
        { "mids out at 400 Hz", { { "mid", 0.0f }, { "midFreq", 0.2314f } } },
        { "mids up 12 dB at 3 kHz", { { "mid", 1.0f }, { "midFreq", 0.904f } } },
        { "everything at once", { { "lowCut", 1.0f }, { "highCut", 0.0f }, { "mid", 0.8f } } },
    };

    for (const auto& setting : settings)
    {
        // As a library holds it: nothing but the old EQ, so the two curves can be measured alone.
        Tone old;
        old.id = "old";
        old.chain.push_back ({ "eq", "eq", {}, true, setting.params, {} });

        Tone now;
        REQUIRE (parseTone (toJson (old), now));
        REQUIRE (now.chain.size() == 1);
        CHECK (now.chain[0].type == "geq");
        CHECK (now.chain[0].id == "eq");            // what switched the old one still finds this one
        CHECK (now.chain[0].on);
        CHECK (now.chain[0].params.count ("lowCut") == 0);
        CHECK (now.chain[0].params.count ("level") == 0);     // left at 0 dB
        for (const auto& [id, value] : now.chain[0].params)
        {
            CHECK (findBlockType ("geq")->findParam (id) >= 0);
            const double halves = (-12.0 + 24.0 * value) * 2.0;
            CHECK_NEAR (halves, std::round (halves), 1e-3);    // faders land on half decibels
        }

        // Where the old curve can be heard, the new one stays close: within a decibel on
        // average, and never further off than a peak that falls between two faders.
        const auto was = buildChain (old), is = buildChain (now);
        double worst = 0.0, sum = 0.0;
        int count = 0;
        for (double hz : { 40.0, 60.0, 80.0, 120.0, 180.0, 250.0, 400.0, 600.0, 900.0, 1400.0, 2000.0, 3000.0, 4500.0, 7000.0, 10000.0, 14000.0 })
        {
            const double before = levelDb (*was, hz) - in, after = levelDb (*is, hz) - in;
            if (before < -15.0)
            {
                test::report (after < -8.0, "what was cut away stays cut", __FILE__, __LINE__, setting.name);
                continue;
            }
            worst = std::max (worst, std::fabs (before - after));
            sum += std::fabs (before - after);
            ++count;
        }
        test::report (sum / count < 1.0, "close on average", __FILE__, __LINE__, setting.name);
        test::report (worst < 5.0, "close everywhere", __FILE__, __LINE__, setting.name);

        // Saved and read again, it is what it was.
        Tone again;
        REQUIRE (parseTone (toJson (now), again));
        CHECK (again.chain[0].type == "geq");
        CHECK (again.chain[0].params == now.chain[0].params);
    }
}

TEST_CASE ("Graphic EQ: what an old EQ carried with it survives the change")
{
    // Its place in the chain, its switch, and the mod strip on its mid control.
    Tone saved;
    REQUIRE (parseTone (R"({ "format": 2, "id": "old", "mod": { "control": "eq.mid", "from": 0.25, "to": 0.9 },
                             "chain": [ { "id": "amp", "type": "amp", "choice": "clean-glass" },
                                        { "id": "eq", "type": "eq", "on": false, "params": { "mid": 0.7, "midFreq": 0.77 } },
                                        { "id": "reverb", "type": "reverb" } ] })", saved));
    REQUIRE (saved.chain.size() == 3);
    CHECK (saved.chain[1].id == "eq");
    CHECK (saved.chain[1].type == "geq");
    CHECK (! saved.chain[1].on);
    CHECK (saved.mod.control == "eq.k2");           // the fader nearest 2 kHz, where the mid control sat
    CHECK_NEAR (saved.mod.from, 0.25, 1e-6);
    CHECK_NEAR (saved.mod.to, 0.9, 1e-6);
    CHECK (buildChain (saved)->numBlocks() == 3);

    // The mod strip on a control with no fader to stand in for it lets go.
    Tone cut;
    REQUIRE (parseTone (R"({ "format": 2, "id": "cut", "mod": { "control": "eq.lowCut", "from": 0, "to": 1 },
                             "chain": [ { "id": "eq", "type": "eq" } ] })", cut));
    CHECK (! cut.mod.isSet());

    // One on another block is left alone.
    Tone other;
    REQUIRE (parseTone (R"({ "format": 2, "id": "other", "mod": { "control": "amp.gain", "from": 0, "to": 1 },
                             "chain": [ { "id": "amp", "type": "amp", "choice": "clean-glass" }, { "id": "eq", "type": "eq" } ] })", other));
    CHECK (other.mod.control == "amp.gain");

    // A tone from before chains had the old EQ in its fixed chain, switched off unless it said otherwise.
    Tone older;
    REQUIRE (parseTone (R"({ "format": 1, "id": "older", "amp": "clean-glass", "params": { "eqOn": 1, "eqMid": 1.0 } })", older));
    REQUIRE (older.findBlock ("eq") != nullptr);
    CHECK (older.findBlock ("eq")->type == "geq");
    CHECK (older.findBlock ("eq")->on);
    CHECK (older.get ("eq.k1") > 0.8f);             // the mids it pushed, at 900 Hz, are pushed still

    Tone plain;
    REQUIRE (parseTone (R"({ "format": 1, "id": "plain", "amp": "clean-glass" })", plain));
    REQUIRE (plain.findBlock ("eq") != nullptr);
    CHECK (plain.findBlock ("eq")->type == "geq");
    CHECK (! plain.findBlock ("eq")->on);
}

TEST_CASE ("Old EQ: flat at its factory settings, cuts lows and highs, moves the mids")
{
    const double low = levelDb (*buildChain (toneOf ({ "amp" })), 60.0);
    const double mid = levelDb (*buildChain (toneOf ({ "amp" })), 894.0);
    const double high = levelDb (*buildChain (toneOf ({ "amp" })), 8000.0);

    const auto chain = buildChain (toneOf ({ "amp", "eq" }));
    CHECK_NEAR (levelDb (*chain, 894.0), mid, 0.5);
    CHECK_NEAR (levelDb (*chain, 8000.0), high, 1.5);

    chain->set ("eq.lowCut", 1.0f);
    levelDb (*chain, 60.0);
    CHECK (levelDb (*chain, 60.0) < low - 20.0);
    chain->set ("eq.highCut", 0.0f);
    levelDb (*chain, 8000.0);
    CHECK (levelDb (*chain, 8000.0) < high - 18.0);

    chain->set ("eq.lowCut", 0.25f);
    chain->set ("eq.highCut", 1.0f);
    chain->set ("eq.mid", 1.0f);
    levelDb (*chain, 894.0);
    CHECK (levelDb (*chain, 894.0) > mid + 8.0);
    chain->set ("eq.mid", 0.0f);
    levelDb (*chain, 894.0);
    CHECK (levelDb (*chain, 894.0) < mid - 8.0);
}

TEST_CASE ("Blocks: a control that is one of a few choices says how many, and names each")
{
    CHECK (stepOf (0.0f, 6) == 0);
    CHECK (stepOf (0.29f, 6) == 1);
    CHECK (stepOf (0.31f, 6) == 2);
    CHECK (stepOf (1.0f, 6) == 5);
    CHECK (stepOf (3.0f, 6) == 5);
    CHECK (stepOf (-1.0f, 6) == 0);
    CHECK (stepOf (0.7f, 0) == 0);
    CHECK_NEAR (stepValue (2, 6), 0.4, 1e-6);
    CHECK_NEAR (stepValue (9, 6), 1.0, 1e-6);

    // Every choice of every such control reads differently, and its default is one of them.
    int stepped = 0;
    for (const auto* type : blockCatalogue())
        for (const auto& spec : type->params)
        {
            if (spec.steps == 0)
                continue;
            ++stepped;
            CHECK (spec.steps >= 2);
            std::set<std::string> names;
            for (int i = 0; i < spec.steps; ++i)
                names.insert (spec.text (stepValue (i, spec.steps)));
            CHECK ((int) names.size() == spec.steps);
            CHECK (names.count ("") == 0);
            CHECK_NEAR (stepValue (stepOf (spec.defaultValue, spec.steps), spec.steps), spec.defaultValue, 1e-3);
        }
    CHECK (stepped >= 1);

    const auto& rate = findBlockType ("stutter")->params[0];
    CHECK (rate.steps == 6);
    CHECK (rate.text (0.0f) == "1/4");
    CHECK (rate.text (0.4f) == "1/8T");
    CHECK (rate.text (1.0f) == "1/32");
}

TEST_CASE ("Stutter: chops in time with the beat it is given")
{
    CHECK_NEAR (stutterStepBeats (0.0f), 1.0, 1e-9);
    CHECK_NEAR (stutterStepBeats (0.2f), 0.5, 1e-9);
    CHECK_NEAR (stutterStepBeats (0.4f), 1.0 / 3.0, 1e-9);
    CHECK_NEAR (stutterStepBeats (0.6f), 0.25, 1e-9);
    CHECK_NEAR (stutterStepBeats (0.8f), 1.0 / 6.0, 1e-9);
    CHECK_NEAR (stutterStepBeats (1.0f), 0.125, 1e-9);
    CHECK_NEAR (stutterStepBeats (7.0f), 0.125, 1e-9);
    CHECK_NEAR (stutterStepBeats (-1.0f), 1.0, 1e-9);

    Tone tone = toneOf ({ "amp", "stutter" });
    tone.set ("stutter.rate", 0.2f);        // eighths: open for a sixteenth, shut for a sixteenth
    const auto chain = buildChain (tone);

    // 120 bpm: a beat is 24000 samples, so the gate opens and shuts every 6000.
    std::vector<float> l, r;
    runChain (*chain, sine (220.0, sr, 24000, 0.05f), l, r, 1.0 / 24000.0);
    const auto part = [&] (int from) { return db (rms (l.data() + from, 4000)); };
    CHECK (part (1000) > -60.0);
    CHECK (part (7000) < part (1000) - 50.0);
    CHECK_NEAR (part (13000), part (1000), 0.5);
    CHECK (part (19000) < part (1000) - 50.0);

    // The chop edges are rounded, not clicks.
    float steady = 0.0f, worst = 0.0f;
    for (int i = 2001; i < 4000; ++i)
        steady = std::max (steady, std::fabs (l[(size_t) i] - l[(size_t) i - 1]));
    for (int i = 5000; i < 14000; ++i)
        worst = std::max (worst, std::fabs (l[(size_t) i] - l[(size_t) i - 1]));
    CHECK (worst < 1.5f * steady);

    // Half depth cuts by half.
    chain->set ("stutter.depth", 0.5f);
    runChain (*chain, sine (220.0, sr, 48000, 0.05f), l, r, 1.0 / 24000.0);
    CHECK_NEAR (db (rms (l.data() + 24000 + 7000, 4000)) - db (rms (l.data() + 24000 + 1000, 4000)), -6.02, 0.5);
}

// --- Other rates, and cost --------------------------------------------------------------------

TEST_CASE ("Chorus: lays a drifting copy over the guitar, spread across the two sides")
{
    const auto in = sine (440.0, sr, 96000, 0.1f);
    const double dry = db (0.1 / std::sqrt (2.0));

    struct Heard { double level, side, movement; };
    const auto hear = [&] (const Tone& tone)
    {
        std::vector<float> l, r;
        runChain (*buildChain (tone), in, l, r);
        CHECK (allFinite (l));
        CHECK (allFinite (r));

        std::vector<float> side (l.size());
        for (size_t i = 0; i < l.size(); ++i)
            side[i] = 0.5f * (l[i] - r[i]);

        // How much the level of one side moves over time, a tenth of a second at a go.
        double quietest = 1.0e9, loudest = -1.0e9;
        for (int start = 4800; start + 4800 <= (int) l.size(); start += 4800)
        {
            const double level = db (rms (l.data() + start, 4800));
            quietest = std::min (quietest, level);
            loudest = std::max (loudest, level);
        }
        return Heard { db (rms (l.data() + 4800, 91200)), db (rms (side.data() + 4800, 91200)), loudest - quietest };
    };

    // With the mix down the guitar passes as it is, the same on both sides.
    Tone tone = toneOf ({ "chorus" });
    tone.set ("chorus.mix", 0.0f);
    const auto off = hear (tone);
    CHECK_NEAR (off.level, dry, 0.01);
    CHECK (off.side < -120.0);
    CHECK (off.movement < 0.01);

    // At its factory settings the copy drifts in and out of step with the guitar, differently on each
    // side, and the sound is about as loud as it was.
    const auto on = hear (toneOf ({ "chorus" }));
    CHECK (on.movement > 3.0);
    CHECK (on.side > dry - 20.0);
    CHECK_NEAR (on.level, dry, 2.5);

    // Without depth the copy stands still: a fixed colour, the same on both sides.
    tone = toneOf ({ "chorus" });
    tone.set ("chorus.depth", 0.0f);
    const auto still = hear (tone);
    CHECK (still.movement < 0.1);
    CHECK (still.side < -100.0);

    // What is left of the copy when the guitar stops is gone within a few milliseconds.
    const auto chain = buildChain (toneOf ({ "chorus" }));
    std::vector<float> l, r;
    runChain (*chain, in, l, r);
    runChain (*chain, std::vector<float> (4800, 0.0f), l, r);
    CHECK (peak ({ l.begin() + 960, l.end() }) == 0.0f);
    CHECK (peak ({ r.begin() + 960, r.end() }) == 0.0f);
}

TEST_CASE ("Chorus: a faster rate drifts faster, and every setting stays within bounds")
{
    // How many times in four seconds the level of one side turns from falling to rising.
    const auto turns = [] (float rate)
    {
        Tone tone = toneOf ({ "chorus" });
        tone.set ("chorus.rate", rate);
        tone.set ("chorus.depth", 0.15f);
        std::vector<float> l, r;
        // A note whose cycles fit the windows it is measured in, so only the chorus moves their level.
        runChain (*buildChain (tone), sine (240.0, sr, 192000, 0.1f), l, r);

        std::vector<double> levels;
        for (int start = 0; start + 1200 <= (int) l.size(); start += 1200)
            levels.push_back (rms (l.data() + start, 1200));
        int count = 0;
        for (size_t i = 2; i < levels.size(); ++i)
            if (levels[i - 1] < levels[i - 2] && levels[i] > levels[i - 1])
                ++count;
        return count;
    };
    const int slow = turns (0.3f), fast = turns (0.8f);
    std::printf ("    level turns in four seconds: %d at 0.3 Hz, %d at 2.3 Hz\n", slow, fast);
    CHECK (slow >= 1);
    CHECK (fast > 3 * slow);

    for (float rate : { 0.0f, 1.0f })
        for (float depth : { 0.0f, 1.0f })
        {
            Tone tone = toneOf ({ "chorus" });
            tone.set ("chorus.rate", rate);
            tone.set ("chorus.depth", depth);
            tone.set ("chorus.mix", 1.0f);
            std::vector<float> l, r;
            runChain (*buildChain (tone), pluck (196.0, sr, 48000, 0.3f), l, r);
            CHECK (allFinite (l));
            CHECK (allFinite (r));
            CHECK (peak (l) < 0.9f);
            CHECK (peak (r) < 0.9f);
        }
}

TEST_CASE ("Chain: runs at other sample rates")
{
    for (double rate : { 44100.0, 96000.0 })
    {
        Tone tone = defaultTone ("boogie-mark");
        tone.chain.push_back (makeBlock (*findBlockType ("delay"), tone));
        tone.chain.push_back (makeBlock (*findBlockType ("reverb"), tone));
        const auto chain = buildChain (tone, rate);
        CHECK_NEAR (chain->sampleRate(), rate, 1e-9);

        const auto in = pluck (110.0, rate, (int) rate, 0.3f);
        std::vector<float> l (in.size()), r (in.size());
        for (int pos = 0; pos < (int) in.size(); pos += 200)
            chain->process (in.data() + pos, l.data() + pos, r.data() + pos, std::min (200, (int) in.size() - pos), {});
        CHECK (allFinite (l));
        CHECK (rms (l) > 0.001);
    }
}

TEST_CASE ("Performance: a full chain runs many times faster than real time")
{
    for (const auto& amp : ampCatalogue())
    {
        Tone tone = defaultTone (amp.id);
        for (const char* extra : { "comp", "eq", "delay", "reverb", "volume" })
            tone.chain.push_back (makeBlock (*findBlockType (extra), tone));

        const auto built = std::chrono::steady_clock::now();
        const auto chain = buildChain (tone);
        const double buildMs = 1000.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - built).count();

        const auto in = pluck (82.4, sr, 48000 * 4, 0.3f);
        std::vector<float> l (64), r (64);
        const auto start = std::chrono::steady_clock::now();
        for (int pos = 0; pos + 64 <= (int) in.size(); pos += 64)
            chain->process (in.data() + pos, l.data(), r.data(), 64, {});
        const double seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();
        const double load = 100.0 * seconds / 4.0;
        std::printf ("    %-14s %5.1f%% of one core, built in %.0f ms\n", amp.name, load, buildMs);
        CHECK (load < 50.0);
    }
}
