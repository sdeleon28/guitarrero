#include "TestFramework.h"
#include "TestHelpers.h"

#include <set>

#include "guitarrero/Tone.h"

using namespace guitarrero;
using namespace helpers;

TEST_CASE ("Tone: every amp has a factory sound, a short chain around it")
{
    for (const auto& amp : ampCatalogue())
    {
        const Tone tone = defaultTone (amp.id);
        CHECK (tone.name == amp.name);
        REQUIRE (tone.firstOfType ("amp") != nullptr);
        CHECK (tone.firstOfType ("amp")->choice == amp.id);
        REQUIRE (tone.firstOfType ("cab") != nullptr);
        CHECK (findCab (tone.firstOfType ("cab")->choice) >= 0);
        CHECK (tone.chain.size() <= 4);

        std::set<std::string> ids;
        for (const auto& block : tone.chain)
        {
            CHECK (ids.insert (block.id).second);
            CHECK (findBlockType (block.type) != nullptr);
            for (const auto& [param, value] : block.params)
                CHECK (value >= 0.0f && value <= 1.0f);
        }
    }

    CHECK (defaultTone ("modern-raw").firstOfType ("boost") != nullptr);
    CHECK (defaultTone ("clean-twin").firstOfType ("boost") == nullptr);
    CHECK (! defaultTone ("clean-twin").findBlock ("gate")->on);
    CHECK (defaultTone ("something-unknown").firstOfType ("amp")->choice == ampCatalogue().front().id);
}

TEST_CASE ("Tone: controls are read and set by key")
{
    Tone tone = defaultTone ("boogie-mark");

    CHECK_NEAR (tone.get ("amp.gain"), 0.62, 1e-6);
    CHECK_NEAR (tone.get ("gate.on"), 1.0, 1e-6);
    CHECK_NEAR (tone.get ("reverb.mix", 0.33f), 0.33, 1e-6);     // no such block
    CHECK_NEAR (tone.get ("amp.warp", 0.44f), 0.44, 1e-6);       // no such control
    CHECK_NEAR (tone.get ("nodot", 0.55f), 0.55, 1e-6);

    CHECK (tone.set ("amp.gain", 0.9f));
    CHECK (tone.set ("gate.on", 0.0f));
    CHECK (! tone.set ("reverb.mix", 0.5f));
    CHECK (! tone.set ("nodot", 0.5f));
    CHECK_NEAR (tone.get ("amp.gain"), 0.9, 1e-6);
    CHECK (! tone.findBlock ("gate")->on);

    // A control that was never written down reads as the block's default.
    tone.findBlock ("amp")->params.erase ("bass");
    CHECK_NEAR (tone.get ("amp.bass", 0.0f), 0.5, 1e-6);

    CHECK (makeKey ("delay-2", "mix") == "delay-2.mix");
    std::string block, param;
    CHECK (splitKey ("delay-2.mix", block, param));
    CHECK (block == "delay-2");
    CHECK (param == "mix");
    CHECK (! splitKey ("nodot", block, param));
    CHECK (! splitKey (".mix", block, param));
    CHECK (! splitKey ("delay.", block, param));
    CHECK (isSwitchKey ("delay.on"));
    CHECK (! isSwitchKey ("delay.mix"));
    CHECK (! isSwitchKey ("on"));
}

TEST_CASE ("Tone: a new block gets factory settings and an id of its own")
{
    Tone tone = defaultTone ("clean-glass");
    const auto* delay = findBlockType ("delay");

    tone.chain.push_back (makeBlock (*delay, tone));
    tone.chain.push_back (makeBlock (*delay, tone));
    tone.chain.push_back (makeBlock (*delay, tone));
    CHECK (tone.chain[tone.chain.size() - 3].id == "delay");
    CHECK (tone.chain[tone.chain.size() - 2].id == "delay-2");
    CHECK (tone.chain[tone.chain.size() - 1].id == "delay-3");
    CHECK (tone.chain.back().on);
    CHECK_NEAR (tone.get ("delay-3.mix"), 0.25, 1e-6);

    // Each is its own block.
    tone.set ("delay-2.mix", 0.9f);
    CHECK_NEAR (tone.get ("delay.mix"), 0.25, 1e-6);
    CHECK_NEAR (tone.get ("delay-2.mix"), 0.9, 1e-6);

    const auto amp = makeBlock (*findBlockType ("amp"), tone);
    CHECK (amp.id == "amp-2");
    CHECK (amp.choice == ampCatalogue().front().id);
}

TEST_CASE ("Tone: writing and reading back gives the same tone")
{
    Tone tone = defaultTone ("modern-tight");
    tone.id = "rhythm";
    tone.name = "Rhythm \"tight\"";
    tone.chain.push_back (makeBlock (*findBlockType ("reverb"), tone));
    tone.set ("reverb.mix", 0.31f);
    tone.set ("boost.on", 0.0f);
    std::swap (tone.chain[0], tone.chain[1]);

    Tone again;
    REQUIRE (parseTone (toJson (tone), again));
    CHECK (again.id == tone.id);
    CHECK (again.name == tone.name);
    REQUIRE (again.chain.size() == tone.chain.size());
    for (size_t i = 0; i < tone.chain.size(); ++i)
    {
        CHECK (again.chain[i].id == tone.chain[i].id);
        CHECK (again.chain[i].type == tone.chain[i].type);
        CHECK (again.chain[i].choice == tone.chain[i].choice);
        CHECK (again.chain[i].on == tone.chain[i].on);
        CHECK (again.chain[i].params == tone.chain[i].params);
    }
    CHECK (toJson (again) == toJson (tone));
}

TEST_CASE ("Tone: a chain file is read as written, bad entries aside")
{
    Tone tone;
    REQUIRE (parseTone (R"({ "format": 2, "id": "lead", "name": "Lead", "chain": [
        { "id": "amp", "type": "amp", "choice": "boogie-mark", "params": { "gain": 0.9, "bass": 7, "mid": "loud" } },
        "junk",
        { "type": "delay", "on": false, "params": { "mix": 0.4 } },
        { "id": "amp", "type": "reverb" },
        { "id": "has.dot", "type": "reverb" },
        { "id": "no-type" },
        { "id": "cab", "type": "cab", "choice": "bogren-rhythm" } ] })", tone));

    CHECK (tone.id == "lead");
    REQUIRE (tone.chain.size() == 3);
    CHECK (tone.chain[0].choice == "boogie-mark");
    CHECK_NEAR (tone.get ("amp.gain"), 0.9, 1e-6);
    CHECK_NEAR (tone.get ("amp.bass"), 1.0, 1e-6);              // out of range values are brought in
    CHECK_NEAR (tone.get ("amp.mid"), 0.5, 1e-6);               // nonsense is ignored: the default
    CHECK (tone.chain[1].id == "delay");                        // a block without an id is named after its kind
    CHECK (! tone.chain[1].on);
    CHECK (tone.chain[2].type == "cab");

    std::string error;
    CHECK (! parseTone ("garbage", tone, &error));
    CHECK (! error.empty());
    CHECK (! parseTone (R"({ "name": "No id" })", tone, &error));
    CHECK (! parseTone ("[]", tone));
    CHECK (tone.id == "lead");
}

TEST_CASE ("Tone: a tone from a newer version survives a load and save")
{
    const char* const fromTheFuture = R"({ "format": 2, "id": "future", "name": "Future", "tags": ["live"], "chain": [
        { "id": "amp", "type": "amp", "choice": "plexi-2030", "params": { "gain": 0.8, "tubeSag": 0.3 }, "colour": "#ff0000" },
        { "id": "shimmer", "type": "shimmer-2030", "params": { "depth": 0.7 } },
        { "id": "split", "type": "split", "paths": [ [ { "id": "d", "type": "delay" } ], [] ] } ] })";

    Tone tone;
    REQUIRE (parseTone (fromTheFuture, tone));
    REQUIRE (tone.chain.size() == 3);

    // It still plays: the unknown amp as the first amp, the unknown blocks left out.
    const auto chain = buildChain (tone);
    CHECK (chain->numBlocks() == 1);

    tone.set ("amp.gain", 0.5f);
    const std::string written = toJson (tone);
    for (const char* kept : { "plexi-2030", "tubeSag", "#ff0000", "shimmer-2030", "depth", "tags", "paths", "split" })
        CHECK (written.find (kept) != std::string::npos);

    Tone again;
    REQUIRE (parseTone (written, again));
    CHECK_NEAR (again.get ("amp.gain"), 0.5, 1e-6);
    CHECK (again.chain.size() == 3);
}

// --- Tones from before chains ---------------------------------------------------------

TEST_CASE ("Tone: a tone saved before chains becomes the chain the fixed signal path was")
{
    Tone tone;
    REQUIRE (parseTone (R"({ "format": 1, "id": "lead", "name": "Lead", "amp": "boogie-mark", "cab": "bogren-rhythm",
        "params": { "gate": 0.3, "boostOn": 1, "boostDrive": 0.2, "gain": 0.9, "presence": 0.7, "cabOn": 1,
                    "delayOn": 1, "delayTime": 0.5, "delayMix": 0.4, "reverbOn": 0, "reverbMix": 0.6,
                    "volume": 0.7, "compOn": 1, "compAmount": 0.8, "eqOn": 0, "eqMid": 0.2,
                    "stutterOn": 0, "stutterRate": 0.2, "inputTrim": 0.9 } })", tone));

    CHECK (tone.id == "lead");
    CHECK (tone.name == "Lead");

    // Old automation is converted to these ids. The EQ of the time is a graphic EQ now, under the id it had.
    std::vector<std::string> ids, types;
    for (const auto& block : tone.chain)
    {
        ids.push_back (block.id);
        types.push_back (block.type);
    }
    CHECK (ids == std::vector<std::string> ({ "gate", "comp", "boost", "amp", "cab", "eq", "stutter", "delay", "reverb", "volume" }));
    CHECK (types == std::vector<std::string> ({ "gate", "comp", "boost", "amp", "cab", "geq", "stutter", "delay", "reverb", "volume" }));

    CHECK (tone.findBlock ("amp")->choice == "boogie-mark");
    CHECK (tone.findBlock ("cab")->choice == "bogren-rhythm");
    CHECK_NEAR (tone.get ("gate.threshold"), 0.3, 1e-6);
    CHECK_NEAR (tone.get ("gate.on"), 1.0, 1e-6);
    CHECK_NEAR (tone.get ("boost.on"), 1.0, 1e-6);
    CHECK_NEAR (tone.get ("boost.drive"), 0.2, 1e-6);
    CHECK_NEAR (tone.get ("amp.gain"), 0.9, 1e-6);
    CHECK_NEAR (tone.get ("amp.presence"), 0.7, 1e-6);
    CHECK_NEAR (tone.get ("amp.mid"), 0.42, 1e-6);              // not in the file: the amp's factory value
    CHECK_NEAR (tone.get ("cab.on"), 1.0, 1e-6);
    CHECK_NEAR (tone.get ("delay.on"), 1.0, 1e-6);
    CHECK_NEAR (tone.get ("delay.time"), 0.5, 1e-6);
    CHECK_NEAR (tone.get ("delay.mix"), 0.4, 1e-6);
    CHECK_NEAR (tone.get ("reverb.on"), 0.0, 1e-6);
    CHECK_NEAR (tone.get ("reverb.mix"), 0.6, 1e-6);            // kept though the reverb is off
    CHECK_NEAR (tone.get ("volume.level"), 0.7, 1e-6);
    CHECK_NEAR (tone.get ("comp.on"), 1.0, 1e-6);
    CHECK_NEAR (tone.get ("comp.amount"), 0.8, 1e-6);
    CHECK_NEAR (tone.get ("eq.on"), 0.0, 1e-6);
    CHECK (tone.get ("eq.k1") < 0.3f);                          // the mids it pulled down at 900 Hz, on the fader nearest
    CHECK_NEAR (tone.get ("stutter.rate"), 0.2, 1e-6);

    // Saved again it is a chain file, and reads back the same.
    const std::string written = toJson (tone);
    CHECK (written.find ("\"chain\"") != std::string::npos);
    Tone again;
    REQUIRE (parseTone (written, again));
    CHECK (toJson (again) == written);
}

TEST_CASE ("Tone: a gate saved before its timings could be set keeps the ones it had")
{
    const auto checkOldTimings = [] (const Tone& tone)
    {
        const auto* gate = tone.findBlock ("gate");
        REQUIRE (gate != nullptr);
        const auto* type = findBlockType ("gate");
        const auto reads = [&] (const char* id) { return type->params[(size_t) type->findParam (id)].text (gate->params.at (id)); };
        CHECK (reads ("close") == "-6 dB");
        CHECK (reads ("hold") == "40 ms");
        CHECK (reads ("release") == "276 ms");
        CHECK (reads ("depth") == "Full");
    };

    Tone chained;
    REQUIRE (parseTone (R"({ "format": 2, "id": "x", "chain": [ { "id": "gate", "type": "gate", "params": { "threshold": 0.5 } } ] })", chained));
    CHECK_NEAR (chained.get ("gate.threshold"), 0.5, 1e-6);
    checkOldTimings (chained);

    Tone legacy;
    REQUIRE (parseTone (R"({ "id": "y", "amp": "modern-raw", "params": { "gate": 0.3 } })", legacy));
    CHECK_NEAR (legacy.get ("gate.threshold"), 0.3, 1e-6);
    checkOldTimings (legacy);

    // An old tone that never mentioned its gate had the factory one of the time.
    REQUIRE (parseTone (R"({ "id": "z", "amp": "modern-raw" })", legacy));
    CHECK_NEAR (legacy.get ("gate.threshold"), 0.45, 1e-6);
    checkOldTimings (legacy);

    // A gate made now has the new ones, and keeps them through saving.
    Tone fresh;
    fresh.id = "fresh";
    fresh.chain.push_back (makeBlock (*findBlockType ("gate"), fresh));
    Tone again;
    REQUIRE (parseTone (toJson (fresh), again));
    CHECK (again.findBlock ("gate")->params == fresh.findBlock ("gate")->params);
    CHECK_NEAR (again.get ("gate.close"), 0.5, 1e-6);
}

TEST_CASE ("Tone: an old tone with its gate at zero has the gate switched off")
{
    Tone tone;
    REQUIRE (parseTone (R"({ "id": "x", "amp": "modern-raw", "params": { "gate": 0 } })", tone));
    CHECK (! tone.findBlock ("gate")->on);

    // And an old clean tone that never mentioned the gate keeps the clean amps' factory setting: off.
    REQUIRE (parseTone (R"({ "id": "y", "amp": "clean-twin" })", tone));
    CHECK (! tone.findBlock ("gate")->on);
    CHECK (tone.findBlock ("cab")->choice == "bogren-clean");
    CHECK (tone.name == "y");
}

TEST_CASE ("Tone: every old control has a new key that exists in a converted tone, but for the old EQ's")
{
    const char* const oldIds[] = {
        "gate", "boostOn", "boostDrive", "boostTone", "boostLevel", "gain", "bass", "mid", "treble", "presence", "master",
        "cabOn", "delayOn", "delayTime", "delayFeedback", "delayMix", "reverbOn", "reverbDecay", "reverbMix", "volume",
        "compOn", "compAmount", "compLevel", "eqOn", "eqLowCut", "eqMid", "eqMidFreq", "eqHighCut",
        "stutterOn", "stutterRate", "stutterDepth",
    };

    Tone converted;
    REQUIRE (parseTone (R"({ "id": "old", "amp": "modern-raw" })", converted));
    const auto chain = buildChain (converted);

    for (const char* oldId : oldIds)
    {
        const std::string key = legacyKey (oldId);
        CHECK (! key.empty());
        // The old EQ's switch carries over to the graphic EQ; its three controls have no one fader each.
        const bool oldEqControl = key.rfind ("eq.", 0) == 0 && key != "eq.on";
        int block = 0, param = 0;
        test::report (chain->resolve (key, block, param) != oldEqControl, oldId, __FILE__, __LINE__, "-> " + key);
    }

    CHECK (legacyKey ("inputTrim").empty());        // a device setting, never part of a tone
    CHECK (legacyKey ("warpDrive").empty());
    CHECK (legacyKey ("delay.mix").empty());        // already a key
}

TEST_CASE ("Tone: a converted tone sounds like a tone built the new way with the same settings")
{
    Tone old;
    REQUIRE (parseTone (R"({ "id": "old", "amp": "boogie-recto", "cab": "v30-studio-mix",
                             "params": { "gate": 0, "gain": 0.5, "delayOn": 1, "delayMix": 0.3 } })", old));

    Tone built;
    built.chain.push_back (makeBlock (*findBlockType ("amp"), built));
    built.chain.back().choice = "boogie-recto";
    built.chain.push_back (makeBlock (*findBlockType ("cab"), built));
    built.chain.back().choice = "v30-studio-mix";
    built.chain.push_back (makeBlock (*findBlockType ("delay"), built));
    for (const char* key : { "amp.gain", "amp.mid", "amp.presence", "amp.master", "delay.mix" })
        built.set (key, old.get (key));

    const auto in = pluck (110.0, 48000.0, 48000, 0.25f);
    std::vector<float> a, b, r;
    runChain (*buildChain (old), in, a, r);
    runChain (*buildChain (built), in, b, r);
    CHECK (rms (a) > 0.01);
    CHECK_NEAR (20.0 * std::log10 (rms (a)), 20.0 * std::log10 (rms (b)), 0.1);
}

TEST_CASE ("Tone: a song's tones are listed first, in the order of its slots, then the rest of the library")
{
    std::vector<Tone> library (5);
    for (int i = 0; i < 5; ++i)
        library[(size_t) i].id = "t" + std::to_string (i);

    // A is t3, B is empty, C is t1, D is t3 again; a tone no longer in the library is passed over.
    CHECK ((songTonesFirst (library, { "t3", "", "t1", "t3", "gone" }) == std::vector<int> { 3, 1, 0, 2, 4 }));

    // No song: the library as it is.
    CHECK ((songTonesFirst (library, {}) == std::vector<int> { 0, 1, 2, 3, 4 }));
    CHECK (songTonesFirst ({}, { "t1" }).empty());
}
