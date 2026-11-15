#include "TestFramework.h"
#include "TestHelpers.h"

#include <memory>
#include <set>

#include "divague/AmpModel.h"
#include "divague/Song.h"
#include "divague/Tone.h"

using namespace divague;
using namespace helpers;

namespace
{
    constexpr double sr = 48000.0;

    std::unique_ptr<AmpEngine> makeEngine()
    {
        auto engine = std::make_unique<AmpEngine>();
        addCatalogue (*engine);
        return engine;
    }

    /// RMS level in dB of the engine's left output for a steady low-level tone.
    double levelDb (AmpEngine& engine, float amplitude = 0.02f)
    {
        const auto in = sine (220.0, sr, 48000, amplitude);
        std::vector<float> l (in.size()), r (in.size());
        for (int pos = 0; pos < (int) in.size(); pos += 128)
            engine.process (in.data() + pos, l.data() + pos, r.data() + pos, 128);
        return 20.0 * std::log10 (rms (l.data() + 24000, 24000) + 1.0e-12);
    }
}

TEST_CASE ("Catalogue: ids are unique and every asset is bundled")
{
    std::set<std::string> ids;
    for (const auto& amp : ampCatalogue())
    {
        CHECK (ids.insert (amp.id).second);
        CHECK (slugify (amp.id) == amp.id);
        CHECK (! readFile (assetPath (std::string ("models/") + amp.asset + ".nam")).empty());
    }
    CHECK (ampCatalogue().size() >= 6);

    ids.clear();
    for (const auto& cab : cabCatalogue())
    {
        CHECK (ids.insert (cab.id).second);
        CHECK (slugify (cab.id) == cab.id);
        CHECK (! readFloats (assetPath (std::string ("cabs/processed/") + cab.asset + ".f32")).empty());
    }
    CHECK (cabCatalogue().size() >= 4);
}

TEST_CASE ("Catalogue: the ids saved in existing libraries still resolve")
{
    // Tones on disk refer to these. An entry may be added, never removed or renamed.
    for (const char* id : { "modern-raw", "modern-tight", "boogie-mark", "boogie-recto", "clean-glass", "clean-twin" })
        CHECK (findAmp (id) >= 0);
    for (const char* id : { "mesa-os-4x12", "v30-studio-mix", "bogren-rhythm", "bogren-clean" })
        CHECK (findCab (id) >= 0);

    CHECK (findAmp ("") == -1);
    CHECK (findAmp ("plexi-from-the-future") == -1);
    CHECK (findCab ("nope") == -1);
}

TEST_CASE ("Params: ids are unique, stable and found by name")
{
    // Automation and tones on disk refer to these. A parameter may be added, never renamed.
    const char* const frozen[] = {
        "inputTrim", "gate", "boostOn", "boostDrive", "boostTone", "boostLevel", "gain",
        "bass", "mid", "treble", "presence", "master", "cabOn",
        "delayOn", "delayTime", "delayFeedback", "delayMix", "reverbOn", "reverbDecay", "reverbMix",
        "volume",
        "compOn", "compAmount", "compLevel", "eqOn", "eqLowCut", "eqMid", "eqMidFreq", "eqHighCut",
        "stutterOn", "stutterRate", "stutterDepth",
    };
    for (const char* id : frozen)
    {
        const Param p = findParam (id);
        CHECK (p != Param::count);
        CHECK (std::string (paramId (p)) == id);
    }

    std::set<std::string> ids;
    for (int i = 0; i < numParams; ++i)
    {
        const auto& info = paramInfo ((Param) i);
        CHECK (ids.insert (info.id).second);
        CHECK (std::string (info.name).size() > 0);
        CHECK (findParam (info.id) == (Param) i);
        CHECK ((int) info.module >= 0 && (int) info.module < (int) Module::count);
        CHECK (std::string (moduleName (info.module)).size() > 0);
    }

    CHECK (findParam ("warp-drive") == Param::count);
    CHECK (findParam ("") == Param::count);
    CHECK (paramInfo (Param::delayOn).isSwitch);
    CHECK (! paramInfo (Param::delayMix).isSwitch);
    CHECK (! paramInfo (Param::inputTrim).perTone);
    CHECK (paramInfo (Param::volume).perTone);
}

TEST_CASE ("Tone: every amp has a factory sound")
{
    for (const auto& amp : ampCatalogue())
    {
        const Tone tone = defaultTone (amp.id);
        CHECK (tone.amp == amp.id);
        CHECK (tone.name == amp.name);
        CHECK (findCab (tone.cab) >= 0);
        for (float v : tone.values)
            CHECK (v >= 0.0f && v <= 1.0f);
        CHECK_NEAR (tone.values[(size_t) Param::volume], 0.5, 1e-6);
    }

    CHECK (defaultTone ("modern-raw").values[(size_t) Param::boostOn] > 0.5f);
    CHECK (defaultTone ("clean-twin").values[(size_t) Param::gate] < 0.01f);
    CHECK (defaultTone ("something-unknown").amp == ampCatalogue().front().id);
}

TEST_CASE ("Tone: reads a tone file, filling in what it leaves out")
{
    Tone tone;
    REQUIRE (parseTone (R"({ "format": 1, "id": "lead", "name": "Lead", "amp": "boogie-mark", "cab": "bogren-rhythm",
                             "params": { "gain": 0.9, "delayOn": 1, "delayMix": 0.4, "volume": 0.7 } })", tone));
    CHECK (tone.id == "lead");
    CHECK (tone.name == "Lead");
    CHECK (tone.amp == "boogie-mark");
    CHECK (tone.cab == "bogren-rhythm");
    CHECK_NEAR (tone.values[(size_t) Param::gain], 0.9, 1e-6);
    CHECK_NEAR (tone.values[(size_t) Param::delayOn], 1.0, 1e-6);
    CHECK_NEAR (tone.values[(size_t) Param::delayMix], 0.4, 1e-6);
    CHECK_NEAR (tone.values[(size_t) Param::volume], 0.7, 1e-6);

    // Untouched controls sit at the amp's factory value.
    const Tone factory = defaultTone ("boogie-mark");
    CHECK_NEAR (tone.values[(size_t) Param::mid], factory.values[(size_t) Param::mid], 1e-6);
    CHECK_NEAR (tone.values[(size_t) Param::presence], factory.values[(size_t) Param::presence], 1e-6);
}

TEST_CASE ("Tone: values are kept in range and device settings are not part of a tone")
{
    Tone tone;
    REQUIRE (parseTone (R"({ "id": "x", "amp": "clean-twin", "params": { "gain": 7, "bass": -3, "mid": "loud", "inputTrim": 0.9 } })", tone));
    CHECK_NEAR (tone.values[(size_t) Param::gain], 1.0, 1e-6);
    CHECK_NEAR (tone.values[(size_t) Param::bass], 0.0, 1e-6);
    CHECK_NEAR (tone.values[(size_t) Param::mid], defaultTone ("clean-twin").values[(size_t) Param::mid], 1e-6);
    CHECK_NEAR (tone.values[(size_t) Param::inputTrim], AmpEngine::defaultValue (Param::inputTrim), 1e-6);
    CHECK (toJson (tone).find ("inputTrim") == std::string::npos);
    CHECK (tone.name == "x");
}

TEST_CASE ("Tone: writing and reading back gives the same tone")
{
    Tone tone = defaultTone ("modern-tight");
    tone.id = "rhythm";
    tone.name = "Rhythm \"tight\"";
    tone.cab = "bogren-rhythm";
    tone.values[(size_t) Param::gain] = 0.31f;
    tone.values[(size_t) Param::reverbOn] = 1.0f;

    Tone again;
    REQUIRE (parseTone (toJson (tone), again));
    CHECK (again.id == tone.id);
    CHECK (again.name == tone.name);
    CHECK (again.amp == tone.amp);
    CHECK (again.cab == tone.cab);
    for (int i = 0; i < numParams; ++i)
        CHECK_NEAR (again.values[(size_t) i], tone.values[(size_t) i], 1e-6);
}

TEST_CASE ("Tone: a tone from a newer version survives a load and save")
{
    const char* const fromTheFuture = R"({ "format": 1, "id": "future", "name": "Future", "amp": "plexi-2030", "cab": "ownhammer-x",
        "params": { "gain": 0.8, "tubeSag": 0.3, "shimmer": { "depth": 2 } }, "tags": ["live"] })";

    Tone tone;
    REQUIRE (parseTone (fromTheFuture, tone));
    CHECK (tone.amp == "plexi-2030");
    CHECK (tone.cab == "ownhammer-x");
    CHECK_NEAR (tone.values[(size_t) Param::gain], 0.8, 1e-6);

    // It still plays, on the first amp and cabinet.
    const ResolvedTone resolved = resolve (tone);
    CHECK (resolved.model == 0);
    CHECK (resolved.cab == 0);

    tone.values[(size_t) Param::gain] = 0.5f;
    const std::string written = toJson (tone);
    CHECK (written.find ("plexi-2030") != std::string::npos);
    CHECK (written.find ("ownhammer-x") != std::string::npos);
    CHECK (written.find ("tubeSag") != std::string::npos);
    CHECK (written.find ("shimmer") != std::string::npos);
    CHECK (written.find ("tags") != std::string::npos);

    Tone again;
    REQUIRE (parseTone (written, again));
    CHECK_NEAR (again.values[(size_t) Param::gain], 0.5, 1e-6);
    CHECK (again.unknownParams == tone.unknownParams);
}

TEST_CASE ("Tone: unusable documents are rejected")
{
    Tone tone;
    std::string error;
    CHECK (! parseTone ("garbage", tone, &error));
    CHECK (! error.empty());
    CHECK (! parseTone (R"({ "name": "No id" })", tone, &error));
    CHECK (! parseTone ("[]", tone));
}

TEST_CASE ("Tone: resolving finds the amp and cabinet in the catalogue")
{
    Tone tone = defaultTone ("clean-twin");
    tone.cab = "bogren-rhythm";
    const ResolvedTone resolved = resolve (tone);
    CHECK (resolved.model == findAmp ("clean-twin"));
    CHECK (resolved.cab == findCab ("bogren-rhythm"));
    CHECK (resolved.values == tone.values);
}

TEST_CASE ("Tone: applying a tone sets its controls and leaves the input trim alone")
{
    AmpEngine engine;
    engine.setParam (Param::inputTrim, 0.8f);

    Tone tone = defaultTone ("boogie-recto");
    tone.values[(size_t) Param::inputTrim] = 0.1f;
    tone.values[(size_t) Param::gain] = 0.33f;
    tone.values[(size_t) Param::volume] = 0.9f;
    applyTone (engine, resolve (tone));

    CHECK_NEAR (engine.getParam (Param::inputTrim), 0.8, 1e-6);
    CHECK_NEAR (engine.getParam (Param::gain), 0.33, 1e-6);
    CHECK_NEAR (engine.getParam (Param::volume), 0.9, 1e-6);
    CHECK_NEAR (engine.getParam (Param::mid), tone.values[(size_t) Param::mid], 1e-6);
}

TEST_CASE ("AmpEngine: the volume control is unity in the middle, silent at zero and +12 dB at full")
{
    auto engine = makeEngine();
    applyTone (*engine, resolve (defaultTone ("clean-glass")));
    engine->prepare (sr, 128);

    engine->setParam (Param::volume, 0.5f);
    const double unity = levelDb (*engine);
    CHECK (unity > -60.0);
    CHECK (unity < -12.0); // quiet enough that the output limiter stays out of the way

    engine->setParam (Param::volume, 1.0f);
    CHECK_NEAR (levelDb (*engine), unity + 12.04, 0.3);

    engine->setParam (Param::volume, 0.25f);
    CHECK_NEAR (levelDb (*engine), unity - 12.04, 0.3);

    engine->setParam (Param::volume, 0.0f);
    CHECK (levelDb (*engine) < -100.0);
}

TEST_CASE ("AmpEngine: volume changes glide instead of jumping")
{
    auto engine = makeEngine();
    applyTone (*engine, resolve (defaultTone ("clean-glass")));
    engine->prepare (sr, 128);
    levelDb (*engine);

    // Drop the volume to zero mid-stream: the first samples after the change
    // must still be close to what came before.
    const auto in = sine (220.0, sr, 256, 0.02f);
    std::vector<float> before (128), after (128), r (128);
    engine->process (in.data(), before.data(), r.data(), 128);
    engine->setParam (Param::volume, 0.0f);
    engine->process (in.data() + 128, after.data(), r.data(), 128);

    CHECK (std::fabs (after[0]) > 0.5f * std::fabs (before[127]) - 1.0e-4f);
    CHECK (rms (after.data(), 16) > 0.5 * rms (before.data() + 112, 16));
}

TEST_CASE ("AmpEngine: a second engine can borrow the first one's loudness measurements")
{
    auto first = makeEngine();
    auto second = makeEngine();
    first->prepare (sr, 128);

    second->adoptCalibration (*first);
    second->prepare (sr, 128);

    for (const char* amp : { "modern-raw", "clean-twin" })
    {
        applyTone (*first, resolve (defaultTone (amp)));
        applyTone (*second, resolve (defaultTone (amp)));
        // Let the capture change settle, then compare levels.
        levelDb (*first, 0.1f);
        levelDb (*second, 0.1f);
        CHECK_NEAR (levelDb (*first, 0.1f), levelDb (*second, 0.1f), 0.2);
    }
}

TEST_CASE ("AmpModel: every capture is silent when idle, from its very first sample")
{
    for (const auto& amp : ampCatalogue())
    {
        const auto data = readFile (assetPath (std::string ("models/") + amp.asset + ".nam"));
        AmpModel model;
        REQUIRE (model.load (data.data(), data.size()));
        model.prepare (sr, 256);

        // A capture rarely idles at exactly zero on its own; the offset is taken
        // out so that nothing thumps through the tone stack and cabinet when a
        // capture is switched in.
        std::vector<float> silence (256, 0.0f), out (256, 1.0f);
        float worst = 0.0f;
        for (int block = 0; block < 20; ++block)
        {
            model.process (silence.data(), out.data(), 256);
            worst = std::max (worst, peak (out));
        }
        CHECK (20.0 * std::log10 (worst + 1.0e-12) < -100.0);
    }
}

TEST_CASE ("AmpEngine: changing capture on silence makes no sound")
{
    auto engine = makeEngine();
    applyTone (*engine, resolve (defaultTone ("clean-glass")));
    engine->prepare (sr, 128);

    std::vector<float> silence (128, 0.0f), l (128), r (128);
    float worst = 0.0f;
    for (const auto& amp : ampCatalogue())
    {
        Tone tone = defaultTone (amp.id);
        tone.values[(size_t) Param::gate] = 0.0f;
        applyTone (*engine, resolve (tone));
        for (int block = 0; block < 100; ++block)
        {
            engine->process (silence.data(), l.data(), r.data(), 128);
            worst = std::max (worst, std::max (peak (l), peak (r)));
        }
    }
    CHECK (20.0 * std::log10 (worst + 1.0e-12) < -90.0);
}

// --- Extras: compressor, EQ, stutter ---------------------------------------------------

#include "divague/Compressor.h"

namespace
{
    /// A clean tone with nothing else in the chain, so one extra can be measured at a time.
    Tone bareClean()
    {
        Tone tone = defaultTone ("clean-glass");
        tone.values[(size_t) Param::gate] = 0.0f;
        tone.values[(size_t) Param::cabOn] = 0.0f;
        return tone;
    }

    /// Steady-state output level in dB for a sine of a given frequency.
    double toneLevelDb (AmpEngine& engine, double frequency, float amplitude = 0.01f)
    {
        const auto in = sine (frequency, sr, 48000, amplitude);
        std::vector<float> l (in.size()), r (in.size());
        for (int pos = 0; pos < (int) in.size(); pos += 128)
            engine.process (in.data() + pos, l.data() + pos, r.data() + pos, 128);
        return 20.0 * std::log10 (rms (l.data() + 24000, 24000) + 1.0e-12);
    }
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
        return 20.0 * std::log10 (rms (signal.data() + 24000, 24000) + 1.0e-12);
    };

    const double loud = levelAfter (0.5f);
    CHECK (compressor.reductionDb() < -6.0f);
    const double quiet = levelAfter (0.005f);

    // 40 dB apart going in, far less coming out.
    CHECK (loud - quiet < 25.0);
    CHECK (loud > quiet);

    // The gentlest setting barely touches a moderate signal.
    compressor.prepare (sr);
    compressor.setAmount (0.0f);
    auto moderate = sine (220.0, sr, 48000, 0.05f);
    const double before = 20.0 * std::log10 (rms (moderate.data() + 24000, 24000));
    compressor.process (moderate.data(), (int) moderate.size());
    CHECK_NEAR (20.0 * std::log10 (rms (moderate.data() + 24000, 24000)), before, 4.0);
    CHECK (allFinite (moderate));
}

TEST_CASE ("AmpEngine: the compressor evens out playing dynamics and has its own level")
{
    auto engine = makeEngine();
    Tone tone = bareClean();
    applyTone (*engine, resolve (tone));
    engine->prepare (sr, 128);

    const double spreadWithout = toneLevelDb (*engine, 220.0, 0.1f) - toneLevelDb (*engine, 220.0, 0.005f);

    engine->setParam (Param::compOn, 1.0f);
    engine->setParam (Param::compAmount, 1.0f);
    toneLevelDb (*engine, 220.0, 0.005f);
    const double quiet = toneLevelDb (*engine, 220.0, 0.005f);
    const double spreadWith = toneLevelDb (*engine, 220.0, 0.1f) - quiet;
    CHECK (spreadWith < spreadWithout - 6.0);

    engine->setParam (Param::compLevel, 1.0f);
    toneLevelDb (*engine, 220.0, 0.005f);
    CHECK (toneLevelDb (*engine, 220.0, 0.005f) > quiet + 8.0);
}

TEST_CASE ("AmpEngine: the EQ cuts lows and highs and moves the mids, and is flat by default")
{
    auto engine = makeEngine();
    applyTone (*engine, resolve (bareClean()));
    engine->prepare (sr, 128);

    const double low = toneLevelDb (*engine, 60.0), mid = toneLevelDb (*engine, 894.0), high = toneLevelDb (*engine, 8000.0);

    // Switched on with its factory settings it changes next to nothing.
    engine->setParam (Param::eqOn, 1.0f);
    toneLevelDb (*engine, 894.0);
    CHECK_NEAR (toneLevelDb (*engine, 894.0), mid, 0.5);
    CHECK_NEAR (toneLevelDb (*engine, 8000.0), high, 1.5);

    engine->setParam (Param::eqLowCut, 1.0f);       // 400 Hz
    toneLevelDb (*engine, 60.0);
    CHECK (toneLevelDb (*engine, 60.0) < low - 20.0);
    CHECK_NEAR (toneLevelDb (*engine, 894.0), mid, 1.5);

    engine->setParam (Param::eqHighCut, 0.0f);      // 2 kHz
    toneLevelDb (*engine, 8000.0);
    CHECK (toneLevelDb (*engine, 8000.0) < high - 18.0);

    engine->setParam (Param::eqLowCut, 0.25f);
    engine->setParam (Param::eqHighCut, 1.0f);
    engine->setParam (Param::eqMid, 1.0f);          // +12 dB at 894 Hz
    toneLevelDb (*engine, 894.0);
    CHECK (toneLevelDb (*engine, 894.0) > mid + 8.0);
    engine->setParam (Param::eqMid, 0.0f);          // -12 dB
    toneLevelDb (*engine, 894.0);
    CHECK (toneLevelDb (*engine, 894.0) < mid - 8.0);

    // Off again: back to where it started.
    engine->setParam (Param::eqOn, 0.0f);
    toneLevelDb (*engine, 894.0);
    CHECK_NEAR (toneLevelDb (*engine, 894.0), mid, 0.5);
}

TEST_CASE ("AmpEngine: stutter rates are note lengths")
{
    CHECK_NEAR (AmpEngine::stutterStepBeats (0.0f), 1.0, 1e-9);          // quarter notes
    CHECK_NEAR (AmpEngine::stutterStepBeats (0.2f), 0.5, 1e-9);          // eighths
    CHECK_NEAR (AmpEngine::stutterStepBeats (0.4f), 1.0 / 3.0, 1e-9);    // eighth triplets
    CHECK_NEAR (AmpEngine::stutterStepBeats (0.6f), 0.25, 1e-9);         // sixteenths
    CHECK_NEAR (AmpEngine::stutterStepBeats (0.8f), 1.0 / 6.0, 1e-9);    // sixteenth triplets
    CHECK_NEAR (AmpEngine::stutterStepBeats (1.0f), 0.125, 1e-9);        // thirty-seconds
    CHECK_NEAR (AmpEngine::stutterStepBeats (0.55f), 0.25, 1e-9);        // in between snaps to the nearest
    CHECK_NEAR (AmpEngine::stutterStepBeats (7.0f), 0.125, 1e-9);
    CHECK_NEAR (AmpEngine::stutterStepBeats (-1.0f), 1.0, 1e-9);
}

TEST_CASE ("AmpEngine: the stutter chops in time with the beat it is given")
{
    auto engine = makeEngine();
    Tone tone = bareClean();
    tone.values[(size_t) Param::stutterOn] = 1.0f;
    tone.values[(size_t) Param::stutterRate] = 0.2f;     // eighths: open for a sixteenth, shut for a sixteenth
    tone.values[(size_t) Param::stutterDepth] = 1.0f;
    applyTone (*engine, resolve (tone));
    engine->prepare (sr, 128);

    // 120 bpm: a beat is 24000 samples, so the gate opens and shuts every 6000.
    const auto in = sine (220.0, sr, 24000, 0.05f);
    std::vector<float> l (in.size()), r (in.size());
    engine->setBeat (0.0, 1.0 / 24000.0);
    for (int pos = 0; pos < (int) in.size(); pos += 128)
        engine->process (in.data() + pos, l.data() + pos, r.data() + pos, std::min (128, (int) in.size() - pos));

    const auto db = [&] (int from, int length) { return 20.0 * std::log10 (rms (l.data() + from, length) + 1.0e-12); };
    const double open1 = db (1000, 4000), shut1 = db (7000, 4000), open2 = db (13000, 4000), shut2 = db (19000, 4000);
    CHECK (open1 > -60.0);
    CHECK (shut1 < open1 - 50.0);
    CHECK_NEAR (open2, open1, 0.5);
    CHECK (shut2 < open1 - 50.0);

    // The chop edges are rounded, not clicks: no step much bigger than the sine's own.
    float steady = 0.0f, worst = 0.0f;
    for (int i = 2001; i < 4000; ++i)
        steady = std::max (steady, std::fabs (l[(size_t) i] - l[(size_t) i - 1]));
    for (int i = 5000; i < 14000; ++i)
        worst = std::max (worst, std::fabs (l[(size_t) i] - l[(size_t) i - 1]));
    CHECK (worst < 1.5f * steady);
}

TEST_CASE ("AmpEngine: stutter depth sets how far it cuts, and off leaves the signal alone")
{
    auto engine = makeEngine();
    Tone tone = bareClean();
    tone.values[(size_t) Param::stutterRate] = 0.0f;     // quarter notes: open half a beat, shut half a beat
    applyTone (*engine, resolve (tone));
    engine->prepare (sr, 128);

    const auto shutVersusOpen = [&]
    {
        const auto in = sine (220.0, sr, 48000, 0.02f);
        std::vector<float> l (in.size()), r (in.size());
        engine->setBeat (0.0, 1.0 / 24000.0);
        for (int pos = 0; pos < (int) in.size(); pos += 128)
            engine->process (in.data() + pos, l.data() + pos, r.data() + pos, 128);
        // The second beat, well after any switch-on glide.
        return 20.0 * std::log10 (rms (l.data() + 38000, 8000) / (rms (l.data() + 26000, 8000) + 1.0e-12) + 1.0e-12);
    };

    CHECK_NEAR (shutVersusOpen(), 0.0, 0.2);             // off

    engine->setParam (Param::stutterOn, 1.0f);
    engine->setParam (Param::stutterDepth, 0.5f);
    shutVersusOpen();
    CHECK_NEAR (shutVersusOpen(), -6.02, 0.5);

    engine->setParam (Param::stutterDepth, 0.0f);
    shutVersusOpen();
    CHECK_NEAR (shutVersusOpen(), 0.0, 0.2);
}
