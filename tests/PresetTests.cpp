#include "TestFramework.h"
#include "TestHelpers.h"

#include <set>

#include "guitarrero/Pedalboard.h"
#include "guitarrero/Presets.h"
#include "guitarrero/Song.h"
#include "guitarrero/Sync.h"
#include "guitarrero/Tuner.h"

using namespace guitarrero;
using namespace helpers;

namespace
{
    constexpr double sr = 48000.0;
    double db (double linear) { return 20.0 * std::log10 (linear + 1.0e-12); }

    double levelDb (Chain& chain, double frequency, float amplitude = 0.02f)
    {
        std::vector<float> l, r;
        runChain (chain, sine (frequency, sr, 48000, amplitude), l, r);
        return db (rms (l.data() + 24000, 24000));
    }
}

// --- Mod control, instrument and style on a tone ------------------------------------------

TEST_CASE ("Mod: the strip's position maps onto the control's range, in either direction")
{
    const ModControl up { "delay.mix", 0.1f, 0.5f };
    CHECK (up.isSet());
    CHECK_NEAR (up.valueAt (0.0f), 0.1, 1e-6);
    CHECK_NEAR (up.valueAt (0.5f), 0.3, 1e-6);
    CHECK_NEAR (up.valueAt (1.0f), 0.5, 1e-6);
    CHECK_NEAR (up.valueAt (7.0f), 0.5, 1e-6);
    CHECK_NEAR (up.valueAt (-1.0f), 0.1, 1e-6);
    CHECK_NEAR (up.positionOf (0.3f), 0.5, 1e-6);
    CHECK_NEAR (up.positionOf (0.0f), 0.0, 1e-6);       // below the range: the bottom of the strip
    CHECK_NEAR (up.positionOf (0.9f), 1.0, 1e-6);

    // A control that should fall as the pedal goes down.
    const ModControl down { "amp.gain", 0.8f, 0.2f };
    CHECK_NEAR (down.valueAt (0.0f), 0.8, 1e-6);
    CHECK_NEAR (down.valueAt (1.0f), 0.2, 1e-6);
    CHECK_NEAR (down.positionOf (0.5f), 0.5, 1e-6);

    CHECK (! ModControl().isSet());
    const ModControl flat { "x.y", 0.4f, 0.4f };
    CHECK_NEAR (flat.positionOf (0.4f), 0.0, 1e-6);
    CHECK_NEAR (flat.valueAt (0.7f), 0.4, 1e-6);
}

TEST_CASE ("Tone: instrument, style and mod control are saved with it")
{
    Tone tone = defaultTone ("clean-twin");
    tone.id = "bass-clean";
    tone.instrument = Instrument::bass;
    tone.style = "Clean";
    tone.mod = { "amp.gain", 0.2f, 0.7f };

    Tone again;
    REQUIRE (parseTone (toJson (tone), again));
    CHECK (again.instrument == Instrument::bass);
    CHECK (again.style == "Clean");
    CHECK (again.mod.control == "amp.gain");
    CHECK_NEAR (again.mod.from, 0.2, 1e-6);
    CHECK_NEAR (again.mod.to, 0.7, 1e-6);
    CHECK (toJson (again) == toJson (tone));

    // A tone that says nothing is a guitar tone without a mod control; removing the mod removes it from the file.
    REQUIRE (parseTone (R"({ "id": "plain", "chain": [] })", again));
    CHECK (again.instrument == Instrument::guitar);
    CHECK (again.style.empty());
    CHECK (! again.mod.isSet());
    tone.mod = {};
    CHECK (toJson (tone).find ("\"mod\"") == std::string::npos);

    // Tones from before chains keep these too, and out of range ends are brought in.
    REQUIRE (parseTone (R"({ "format": 1, "id": "old", "amp": "clean-twin", "instrument": "bass",
                             "mod": { "control": "amp.gain", "from": -3, "to": 9 } })", again));
    CHECK (again.instrument == Instrument::bass);
    CHECK (again.mod.control == "amp.gain");
    CHECK_NEAR (again.mod.from, 0.0, 1e-6);
    CHECK_NEAR (again.mod.to, 1.0, 1e-6);

    CHECK (std::string (instrumentId (Instrument::bass)) == "bass");
    CHECK (instrumentFromId ("bass") == Instrument::bass);
    CHECK (instrumentFromId ("guitar") == Instrument::guitar);
    CHECK (instrumentFromId ("theremin") == Instrument::guitar);
}

// --- Presets -------------------------------------------------------------------------------

TEST_CASE ("Presets: every preset tone is complete and has a mod control that works")
{
    std::set<std::string> ids;
    int guitars = 0;
    for (const auto& tone : presetTones())
    {
        CHECK (ids.insert (tone.id).second);
        CHECK (slugify (tone.name) == tone.id);
        CHECK (! tone.style.empty());
        CHECK (presetIntroducedIn (tone.id) >= 1);
        CHECK (presetIntroducedIn (tone.id) <= presetVersion);
        guitars += tone.instrument == Instrument::guitar ? 1 : 0;

        // Every block is one this version has, with a variant it knows.
        const auto chain = buildChain (tone);
        CHECK (chain->numBlocks() == (int) tone.chain.size());
        CHECK (tone.firstOfType ("amp") != nullptr);
        for (const auto& block : tone.chain)
        {
            const auto* type = findBlockType (block.type);
            REQUIRE (type != nullptr);
            if (type->choiceName != nullptr)
                CHECK (type->findChoice (block.choice) != nullptr);
            for (const auto& [param, value] : block.params)
                test::report (type->findParam (param) >= 0 && value >= 0.0f && value <= 1.0f,
                              "preset control", __FILE__, __LINE__, tone.id + " " + block.id + "." + param);
        }

        // The mod control exists, is a control rather than a switch, and its two ends differ.
        int block = 0, param = 0;
        test::report (tone.mod.isSet() && chain->resolve (tone.mod.control, block, param) && param != Chain::switchIndex,
                      "mod control", __FILE__, __LINE__, tone.id + " -> " + tone.mod.control);
        CHECK (std::fabs (tone.mod.to - tone.mod.from) >= 0.2f);
        CHECK (tone.mod.from >= 0.0f && tone.mod.from <= 1.0f && tone.mod.to >= 0.0f && tone.mod.to <= 1.0f);

        // And it survives being written to a library and read back.
        Tone saved;
        REQUIRE (parseTone (toJson (tone), saved));
        CHECK (toJson (saved) == toJson (tone));
    }
    CHECK (guitars >= 14);

    std::set<std::string> styles;
    for (const auto& tone : presetTones())
        styles.insert (tone.style);
    for (const char* style : { "Metalcore", "Punk", "Grunge", "Clean", "Reggae", "Modulation" })
        CHECK (styles.count (style) == 1);
}

TEST_CASE ("Presets: every preset gives healthy, bounded sound and silence for silence")
{
    for (const auto& tone : presetTones())
    {
        const auto chain = buildChain (tone);
        std::vector<float> l, r;

        runChain (*chain, std::vector<float> (24000, 0.0f), l, r);
        CHECK (db (peak (l)) < -80.0);

        // A low string of the instrument it is for.
        const double note = tone.instrument == Instrument::bass ? 41.2 : 82.4;
        runChain (*chain, pluck (note, sr, 48000, 0.3f), l, r);
        const double level = db (rms (l));
        std::printf ("    %-20s %-9s %6.1f dBFS rms, peak %.2f\n", tone.name.c_str(), tone.style.c_str(), level, peak (l));
        CHECK (allFinite (l));
        CHECK (allFinite (r));

        // A tone whose mod control is a swell starts silent at the bottom of the strip; open it up to measure.
        if (level < -60.0 && tone.mod.control == "volume.level")
        {
            chain->set (tone.mod.control, tone.mod.valueAt (1.0f));
            runChain (*chain, pluck (note, sr, 48000, 0.3f), l, r);
        }
        // Presets sit at about the same level as each other, so that switching between them in a
        // board does not jump. The stutter is quieter by the half it chops away.
        test::report (db (rms (l)) > -25.0 && db (rms (l)) < -12.0, "preset level", __FILE__, __LINE__,
                      tone.id + " at " + std::to_string (db (rms (l))) + " dBFS");
        CHECK (peak (l) < 4.0f);    // the rack's limiter does the rest
    }
}

TEST_CASE ("Presets: every gate opens for a soft note, lets a chord ring on and shuts on the hum between notes")
{
    // Each preset's gate alone: a note picked softly, then either the quiet tail of a chord
    // at -60 dBFS or hum at -75, each well below where the gate opened.
    const auto after = [] (const BlockState& gate, float leftDb)
    {
        Tone alone;
        alone.id = "gate";
        alone.chain.push_back (gate);
        auto in = sine (110.0, sr, 48000, dbToGain (-36.0f));
        for (int i = 9600; i < 48000; ++i)
            in[(size_t) i] *= dbToGain (leftDb + 36.0f);
        std::vector<float> l, r;
        runChain (*buildChain (alone), in, l, r);
        return std::make_pair (db (rms (l.data() + 4800, 4800)), db (rms (l.data() + 24000, 24000)));
    };

    int gated = 0;
    for (const auto& tone : presetTones())
        for (const auto& block : tone.chain)
        {
            if (block.type != "gate" || ! block.on)
                continue;
            ++gated;
            const auto [note, tail] = after (block, -60.0f);
            const auto [_, hum] = after (block, -75.0f);
            std::printf ("    %-20s note %.1f  tail %.1f  hum %.1f dBFS\n", tone.name.c_str(), note, tail, hum);
            CHECK_NEAR (note, -36.0 - 3.0, 0.1);
            CHECK_NEAR (tail, -60.0 - 3.0, 0.1);
            CHECK (hum < -150.0);
        }
    CHECK (gated >= 7);
}

TEST_CASE ("Presets: the reggae skank is round where the reggae rhythm is bright, and the strip opens its top")
{
    const auto find = [] (const char* id)
    {
        for (const auto& tone : presetTones())
            if (tone.id == id)
                return tone;
        throw std::runtime_error (std::string ("no preset ") + id);
    };

    // How far the pick's click, around 4 kHz, sits above or below the body of a chord, around 500 Hz.
    const auto clickOverBody = [] (Chain& chain) { return levelDb (chain, 4000.0) - levelDb (chain, 500.0); };

    const auto rhythm = buildChain (find ("reggae-rhythm"));
    const auto skank = buildChain (find ("reggae-skank"));
    const double bright = clickOverBody (*rhythm);
    const double round = clickOverBody (*skank);
    std::printf ("    4 kHz over 500 Hz: rhythm %+.1f dB, skank %+.1f dB\n", bright, round);
    CHECK (bright > 0.0);
    CHECK (round < -10.0);
    CHECK (round < bright - 20.0);

    // The chord itself is not thinned out, and the rumble under it is.
    CHECK (levelDb (*skank, 250.0) > levelDb (*skank, 2000.0));
    CHECK (levelDb (*skank, 60.0) < levelDb (*skank, 250.0) - 20.0);

    // The top of the strip gives some of the click back, without getting as bright as the rhythm.
    const auto tone = find ("reggae-skank");
    skank->set (tone.mod.control, tone.mod.valueAt (1.0f));
    const double opened = clickOverBody (*skank);
    CHECK (opened > round + 6.0);
    CHECK (opened < bright);
}

TEST_CASE ("Presets: sweeping the mod strip changes the sound and never breaks it")
{
    for (const auto& tone : presetTones())
    {
        const auto chain = buildChain (tone);
        const double note = tone.instrument == Instrument::bass ? 55.0 : 110.0;
        const double tempo = 1.0 / 24000.0;     // 120 bpm, so tempo-matched blocks have a beat to follow
        std::vector<float> bottom, top, r;

        chain->set (tone.mod.control, tone.mod.valueAt (0.0f));
        runChain (*chain, pluck (note, sr, 48000, 0.3f), bottom, r, tempo);
        runChain (*chain, pluck (note, sr, 48000, 0.3f), bottom, r, tempo);
        chain->set (tone.mod.control, tone.mod.valueAt (1.0f));
        runChain (*chain, pluck (note, sr, 48000, 0.3f), top, r, tempo);
        runChain (*chain, pluck (note, sr, 48000, 0.3f), top, r, tempo);

        CHECK (allFinite (bottom));
        CHECK (allFinite (top));
        double difference = 0.0;
        for (size_t i = 0; i < top.size(); ++i)
            difference += std::fabs (top[i] - bottom[i]);
        test::report (difference / (double) top.size() > 1.0e-4, "mod sweep is audible", __FILE__, __LINE__, tone.id);
    }
}

TEST_CASE ("Presets: the modulation tones move with an LFO tied to the song, and are new in version 3")
{
    int found = 0;
    for (const auto& tone : presetTones())
    {
        if (tone.style != "Modulation")
            continue;
        ++found;
        CHECK (presetIntroducedIn (tone.id) == 3);

        // Each has an LFO that moves something it has.
        const auto* lfoState = tone.firstOfType ("lfo");
        REQUIRE (lfoState != nullptr);
        bool moves = false;
        for (int route = 0; route < maxRoutes; ++route)
            moves = moves || isRouteInUse (tone, *lfoState, route);
        test::report (moves, "LFO moves something", __FILE__, __LINE__, tone.id);

        // Held on one note, the sound changes over two bars, and changes the same way the next time
        // round (once what rings on from before has settled).
        const auto chain = buildChain (tone);
        const double tempo = 1.0 / 24000.0;      // 120 bpm: two bars are 192000 samples
        const auto in = sine (220.0, sr, 192000, 0.1f);
        std::vector<float> first, second, r;
        runChain (*chain, in, first, r, tempo, 0.0);
        runChain (*chain, in, first, r, tempo, 8.0);
        runChain (*chain, in, second, r, tempo, 16.0);
        double lowest = 1.0e9, highest = -1.0e9, apart = 0.0;
        for (int at = 4800; at + 2400 <= 192000; at += 2400)
        {
            const double level = 20.0 * std::log10 (rms (first.data() + at, 2400) + 1.0e-9);
            lowest = std::min (lowest, level);
            highest = std::max (highest, level);
            apart = std::max (apart, std::fabs (level - 20.0 * std::log10 (rms (second.data() + at, 2400) + 1.0e-9)));
        }
        test::report (highest - lowest > 1.5, "the LFO is heard", __FILE__, __LINE__, tone.id);
        test::report (apart < 1.0 || tone.id == "drift-pad" || tone.id == "robot-filter", "the same every bar", __FILE__, __LINE__, tone.id);
    }
    CHECK (found >= 4);
    CHECK (presetIntroducedIn ("modulation-board") == 3);
    CHECK (presetIntroducedIn ("reggae-skank") == 2);
    CHECK (presetIntroducedIn ("glass-clean") == 1);
}

TEST_CASE ("Amp: its low cut can be brought down for low tunings, and is where it always was by default")
{
    const auto* amp = findBlockType ("amp");
    const int lowCut = amp->findParam ("lowCut");
    REQUIRE (lowCut >= 0);
    CHECK (amp->params[(size_t) lowCut].text (amp->params[(size_t) lowCut].defaultValue) == "55 Hz");

    Tone plain;
    plain.chain.push_back (makeBlock (*amp, plain));
    plain.chain.back().choice = "clean-glass";
    const double asBuilt = levelDb (*buildChain (plain), 31.0, 0.01f);
    plain.set ("amp.lowCut", 0.0f);     // 20 Hz
    CHECK (levelDb (*buildChain (plain), 31.0, 0.01f) > asBuilt + 6.0);

    // A tone saved before the control existed sounds as it always did.
    Tone old;
    REQUIRE (parseTone (R"({ "format": 2, "id": "old", "chain": [ { "id": "amp", "type": "amp", "choice": "clean-glass", "params": { "gain": 0.667 } } ] })", old));
    CHECK_NEAR (levelDb (*buildChain (old), 31.0, 0.01f), asBuilt, 0.1);
}

TEST_CASE ("Presets: every board is four preset tones for one instrument")
{
    std::set<std::string> ids;
    for (const auto& board : presetBoards())
    {
        CHECK (ids.insert (board.id).second);
        CHECK (slugify (board.id) == board.id);
        CHECK (! board.name.empty());
        CHECK (board.slots.size() == 4);
        std::set<std::string> tones;
        for (const auto& slot : board.slots)
        {
            const Tone* found = nullptr;
            for (const auto& tone : presetTones())
                if (tone.id == slot.tone)
                    found = &tone;
            test::report (found != nullptr && found->instrument == board.instrument, "board tone", __FILE__, __LINE__, board.id + " -> " + slot.tone);
            CHECK (tones.insert (slot.tone).second);
            CHECK_NEAR (slot.fader, 1.0, 1e-6);
        }
    }
    CHECK (presetBoards().size() >= 5);

    // No board shares an id with a tone: they live in different folders, but an id should mean one thing.
    for (const auto& tone : presetTones())
        CHECK (ids.count (tone.id) == 0);
}

// --- Pedalboard documents ----------------------------------------------------------------------

TEST_CASE ("Pedalboard: reads, writes and keeps keys it does not know")
{
    Pedalboard board;
    REQUIRE (parsePedalboard (R"({ "format": 1, "id": "live-rig", "name": "Live rig", "instrument": "bass", "colour": "#ff0000",
        "slots": [ { "tone": "a", "fader": 0.8 }, { "tone": "" }, "junk", { "tone": "d", "fader": 99 }, { "tone": "e" }, { "tone": "f" } ] })", board));
    CHECK (board.id == "live-rig");
    CHECK (board.name == "Live rig");
    CHECK (board.instrument == Instrument::bass);
    REQUIRE (board.slots.size() == 4);          // a board holds four
    CHECK (board.slots[0].tone == "a");
    CHECK_NEAR (board.slots[0].fader, 0.8, 1e-6);
    CHECK (board.slots[1].tone.empty());        // an empty slot keeps its place
    CHECK (board.slots[2].tone.empty());
    CHECK_NEAR (board.slots[3].fader, 4.0, 1e-6);

    board.name = "Live rig 2";
    const std::string written = toJson (board);
    CHECK (written.find ("#ff0000") != std::string::npos);
    Pedalboard again;
    REQUIRE (parsePedalboard (written, again));
    CHECK (again.name == "Live rig 2");
    CHECK (again.instrument == Instrument::bass);
    CHECK (again.slots.size() == 4);
    CHECK (toJson (again) == written);

    std::string error;
    CHECK (! parsePedalboard ("nope", again, &error));
    CHECK (! error.empty());
    CHECK (! parsePedalboard (R"({ "name": "No id" })", again));
    CHECK (again.name == "Live rig 2");

    REQUIRE (parsePedalboard (R"({ "id": "bare" })", again));
    CHECK (again.name == "bare");
    CHECK (again.instrument == Instrument::guitar);
    CHECK (again.slots.empty());
}

TEST_CASE ("Sync: pedalboards are part of the library")
{
    CHECK (isSyncPath ("boards/metalcore-board.json"));
    CHECK (! isSyncPath ("boards/"));
    CHECK (! isSyncPath ("boards/../tones/x.json"));
    CHECK (! isSyncPath ("pedals/x.json"));
}

// --- Tuner, for bass ---------------------------------------------------------------------------

TEST_CASE ("Tuner: reads down to the low strings of a bass, for low tunings and extended range guitars")
{
    const struct { double frequency; const char* name; int octave; } strings[] = {
        { 30.87, "B", 0 }, { 41.20, "E", 1 }, { 55.00, "A", 1 }, { 73.42, "D", 2 }, { 98.00, "G", 2 },
    };

    for (const auto& string : strings)
    {
        // A bass string: a fundamental with overtones louder than itself.
        std::vector<float> tone (48000, 0.0f);
        const float levels[] = { 0.5f, 0.9f, 0.6f, 0.3f };
        for (int h = 0; h < 4; ++h)
            for (size_t i = 0; i < tone.size(); ++i)
                tone[i] += 0.1f * levels[h] * (float) std::sin (2.0 * 3.14159265358979323846 * string.frequency * (h + 1) * (double) i / sr + 0.7 * h);

        Tuner tuner;
        tuner.prepare (sr);
        for (int pos = 0; pos < (int) tone.size(); pos += 128)
            tuner.push (tone.data() + pos, 128);
        const auto reading = tuner.read();
        REQUIRE (reading.valid);
        test::report (std::string (reading.name) == string.name && reading.octave == string.octave, "bass string", __FILE__, __LINE__,
                      std::string (string.name) + std::to_string (string.octave) + " read as " + reading.name + std::to_string (reading.octave));
        CHECK_NEAR (reading.cents, 0.0, 3.0);
    }
}
