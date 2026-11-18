#include "TestFramework.h"
#include "TestHelpers.h"

#include "guitarrero/Chain.h"
#include "guitarrero/Scope.h"

using namespace guitarrero;
using namespace helpers;

namespace
{
    constexpr double sr = 48000.0;

    double db (double linear) { return 20.0 * std::log10 (linear + 1.0e-12); }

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

    /// Everything the watched block has set aside.
    struct Seen { std::vector<float> in, out; };
    Seen collect (Chain& chain)
    {
        Seen seen;
        std::vector<float> in (4096), out (4096);
        for (int n = chain.readScope (in.data(), out.data(), 4096); n > 0; n = chain.readScope (in.data(), out.data(), 4096))
        {
            seen.in.insert (seen.in.end(), in.begin(), in.begin() + n);
            seen.out.insert (seen.out.end(), out.begin(), out.begin() + n);
        }
        return seen;
    }
}

TEST_CASE ("Scope: samples come out of the tap in the order they went in")
{
    ScopeTap tap;
    std::vector<float> in (1000), out (1000), readIn (ScopeTap::capacity), readOut (ScopeTap::capacity);
    CHECK (tap.read (readIn.data(), readOut.data(), 100) == 0);

    // More than the tap holds goes through it in pieces, so it wraps round several times.
    int written = 0, read = 0;
    for (int block = 0; block < 60; ++block)
    {
        for (int i = 0; i < 1000; ++i)
        {
            in[(size_t) i] = (float) (written + i);
            out[(size_t) i] = -(float) (written + i);
        }
        tap.write (in.data(), out.data(), 1000);
        written += 1000;

        const int n = tap.read (readIn.data(), readOut.data(), 700);
        CHECK (n == 700);
        for (int i = 0; i < n; ++i)
        {
            CHECK (readIn[(size_t) i] == (float) (read + i));
            CHECK (readOut[(size_t) i] == -(float) (read + i));
        }
        read += n;
        if (block % 2 == 1)
            read += tap.read (readIn.data(), readOut.data(), 600);     // catch up
    }
}

TEST_CASE ("Scope: a tap nobody reads keeps the oldest samples and drops the rest")
{
    ScopeTap tap;
    std::vector<float> ramp (1000), read (2 * ScopeTap::capacity), other (2 * ScopeTap::capacity);
    for (int block = 0; block < 40; ++block)
    {
        for (int i = 0; i < 1000; ++i)
            ramp[(size_t) i] = (float) (block * 1000 + i);
        tap.write (ramp.data(), ramp.data(), 1000);
    }
    const int n = tap.read (read.data(), other.data(), 2 * ScopeTap::capacity);
    CHECK (n == ScopeTap::capacity - 1);
    CHECK (read[0] == 0.0f);
    CHECK (read[(size_t) n - 1] == (float) (n - 1));

    // Once it has been read there is room again, and clearing forgets what is waiting.
    tap.write (ramp.data(), ramp.data(), 1000);
    CHECK (tap.read (read.data(), other.data(), 400) == 400);
    tap.clear();
    CHECK (tap.read (read.data(), other.data(), 400) == 0);
}

TEST_CASE ("Scope: the spectrum of a note reads its level at its pitch")
{
    SpectrumAnalyser analyser;
    CHECK (analyser.size() == 4096);
    constexpr int bands = 96;
    constexpr double low = 40.0, high = 16000.0;
    const auto bandOf = [] (double hz) { return (int) std::lround (std::log (hz / low) / std::log (high / low) * (bands - 1)); };

    for (double hz : { 82.4, 440.0, 1000.0, 5000.0 })
    {
        std::vector<float> levels (bands);
        analyser.analyse (sine (hz, sr, analyser.size(), 0.5f).data(), sr, low, high, levels.data(), bands);
        int loudest = 0;
        for (int b = 1; b < bands; ++b)
            if (levels[(size_t) b] > levels[(size_t) loudest])
                loudest = b;
        CHECK (std::abs (loudest - bandOf (hz)) <= 1);
        CHECK_NEAR (levels[(size_t) loudest], db (0.5), 1.6);

        // An octave and more away there is nothing.
        for (int b = 0; b < bands; ++b)
            if (std::abs (b - bandOf (hz)) > bands / 8)
                CHECK (levels[(size_t) b] < -70.0f);
    }

    // Silence reads as the bottom of the scale, not as an error.
    std::vector<float> levels (bands);
    analyser.analyse (std::vector<float> ((size_t) analyser.size(), 0.0f).data(), sr, low, high, levels.data(), bands);
    for (float level : levels)
        CHECK_NEAR (level, -120.0, 0.01);
}

TEST_CASE ("Scope: a watched block sets aside what goes into it and what comes out")
{
    Tone tone = toneOf ({ "amp", "volume", "reverb" });
    tone.set ("volume.level", 0.25f);       // 12 dB down
    const auto chain = buildChain (tone);
    const auto in = sine (220.0, sr, 9600, 0.02f);
    std::vector<float> l, r;

    // Nothing is watched until asked.
    CHECK (chain->watchedBlock() == -1);
    runChain (*chain, in, l, r);
    CHECK (collect (*chain).in.empty());

    // The volume: what went in is the amp's output, what came out is 12 dB below it.
    chain->watch (chain->findBlock ("volume"));
    CHECK (chain->watchedBlock() == 1);
    runChain (*chain, in, l, r);
    const auto volume = collect (*chain);
    CHECK (volume.in.size() == in.size());
    CHECK (volume.out.size() == in.size());
    CHECK (db (rms (volume.in)) > -60.0);
    CHECK_NEAR (db (rms (volume.out)), db (rms (volume.in)) - 12.04, 0.1);

    // The first block is given the guitar itself.
    chain->watch (0);
    runChain (*chain, in, l, r);
    const auto amp = collect (*chain);
    CHECK (amp.in.size() == in.size());
    for (size_t i = 0; i < in.size(); i += 97)
        CHECK (amp.in[i] == in[i]);
    CHECK (std::fabs (db (rms (amp.out)) - db (rms (amp.in))) > 1.0);

    // A stereo block is seen with its two sides together.
    tone.set ("reverb.mix", 1.0f);
    chain->set ("reverb.mix", 1.0f);
    chain->watch (chain->findBlock ("reverb"));
    runChain (*chain, in, l, r);
    const auto reverb = collect (*chain);
    CHECK (reverb.in.size() == in.size());
    for (size_t i = 4800; i < in.size(); i += 97)
        CHECK_NEAR (reverb.out[i], 0.5f * (l[i] + r[i]), 1.0e-6);

    // A block that is switched off lets the guitar through, and is seen doing so.
    chain->set ("volume.on", 0.0f);
    runChain (*chain, in, l, r);        // the switch glides shut
    chain->watch (chain->findBlock ("volume"));
    runChain (*chain, in, l, r);
    const auto off = collect (*chain);
    CHECK (off.in.size() == in.size());
    CHECK (off.in == off.out);
    CHECK (db (rms (off.in)) > -60.0);

    // Watching another block forgets what was set aside for the one before, and -1 stops it.
    runChain (*chain, in, l, r);
    chain->watch (0);
    CHECK (collect (*chain).in.empty());
    chain->watch (-1);
    runChain (*chain, in, l, r);
    CHECK (collect (*chain).in.empty());
    chain->watch (99);
    CHECK (chain->watchedBlock() == -1);
}

TEST_CASE ("Scope: watching a block does not change what is heard")
{
    Tone tone = toneOf ({ "comp", "amp", "delay", "reverb" });
    const auto in = pluck (196.0, sr, 24000, 0.2f);
    std::vector<float> plainL, plainR, watchedL, watchedR;
    runChain (*buildChain (tone), in, plainL, plainR);

    const auto chain = buildChain (tone);
    chain->watch (2);
    runChain (*chain, in, watchedL, watchedR);
    CHECK (plainL == watchedL);
    CHECK (plainR == watchedR);
}

TEST_CASE ("Scope: each kind of block says how it is best pictured")
{
    // A gate and a compressor say the level they act from, at their settings.
    const auto* gate = findBlockType ("gate");
    const float gateAt[] = { 0.45f };
    CHECK (gate->scope.threshold != nullptr);
    CHECK_NEAR (gate->scope.threshold (gateAt), -57.5, 0.01);

    // A gate also says the lower level it lets go at; nothing else does.
    const float gateClosing[] = { 0.45f, 0.5f };
    CHECK (gate->scope.letsGo != nullptr);
    CHECK_NEAR (gate->scope.letsGo (gateClosing), -72.5, 0.01);
    for (const auto* type : blockCatalogue())
        CHECK ((type->scope.letsGo != nullptr) == (type == gate));

    const auto* comp = findBlockType ("comp");
    const float gentle[] = { 0.0f, 0.5f }, firm[] = { 1.0f, 0.5f };
    CHECK (comp->scope.threshold != nullptr);
    CHECK_NEAR (comp->scope.threshold (gentle), -14.0, 0.01);
    CHECK_NEAR (comp->scope.threshold (firm), -40.0, 0.01);

    // Below that level the compressor leaves the dynamics alone; above it, it squeezes.
    Tone tone = toneOf ({ "comp" });
    tone.set ("comp.amount", 0.5f);
    const float half[] = { 0.5f, 0.5f };
    const double threshold = comp->scope.threshold (half);
    const auto gainAt = [&tone] (double levelDb)
    {
        const auto chain = buildChain (tone);
        const auto in = sine (220.0, sr, 24000, (float) std::pow (10.0, levelDb / 20.0));
        std::vector<float> l, r;
        runChain (*chain, in, l, r);
        return db (rms (l.data() + 12000, 12000)) - db (rms (in.data() + 12000, 12000));
    };
    CHECK_NEAR (gainAt (threshold - 20.0), gainAt (threshold - 12.0), 0.1);
    CHECK (gainAt (threshold + 12.0) < gainAt (threshold - 12.0) - 4.0);

    // Only what rings on after the guitar has stopped is marked so.
    for (const auto* type : blockCatalogue())
    {
        const std::string id = type->id;
        CHECK (type->scope.rings == (id == "delay" || id == "reverb"));
    }
}

TEST_CASE ("Scope: a filter's curve is what the filter does")
{
    // How many dB a block adds or takes at a frequency, measured with a sine.
    const auto measured = [] (const Tone& tone, double hz)
    {
        const auto chain = buildChain (tone);
        const auto in = sine (hz, sr, 24000, 0.05f);
        std::vector<float> l, r;
        runChain (*chain, in, l, r);
        return db (rms (l.data() + 12000, 12000)) - db (rms (in.data() + 12000, 12000));
    };
    const auto settings = [] (const Tone& tone, const char* blockId)
    {
        const auto* type = findBlockType (tone.findBlock (blockId)->type);
        std::vector<float> params;
        for (const auto& spec : type->params)
            params.push_back (tone.get (makeKey (blockId, spec.id), spec.defaultValue));
        return params;
    };
    const float none[maxBlockReadouts] = {};

    // The graphic EQ: flat with its faders at rest, and the curve of its faders once they are moved.
    const auto* geq = findBlockType ("geq");
    CHECK (geq->scope.spectrum);
    CHECK (geq->scope.response != nullptr);
    Tone eq = toneOf ({ "geq" });
    for (double hz : { 50.0, 440.0, 3000.0, 12000.0 })
        CHECK_NEAR (geq->scope.response (settings (eq, "geq").data(), none, hz), 0.0, 0.01);

    eq.set ("geq.hz250", 0.75f);        // +6 dB
    eq.set ("geq.k2", 0.0f);            // -12 dB
    eq.set ("geq.level", 0.625f);       // +3 dB
    CHECK_NEAR (geq->scope.response (settings (eq, "geq").data(), none, 250.0), 9.0, 0.6);
    CHECK_NEAR (geq->scope.response (settings (eq, "geq").data(), none, 2000.0), -9.0, 0.6);
    for (double hz : { 60.0, 180.0, 250.0, 700.0, 1400.0, 2000.0, 5000.0 })
        CHECK_NEAR (geq->scope.response (settings (eq, "geq").data(), none, hz), measured (eq, hz), 0.3);

    // The wah: a peak where it is parked, and the guitar thinned out on both sides of it.
    const auto* wah = findBlockType ("wah");
    CHECK (wah->scope.spectrum);
    Tone parked = toneOf ({ "wah" });
    parked.set ("wah.position", 0.5f);
    parked.set ("wah.peak", 0.7f);
    const float at[maxBlockReadouts] = { 0.5f };
    for (double hz : { 200.0, 600.0, 877.0, 1300.0, 3000.0 })
        CHECK_NEAR (wah->scope.response (settings (parked, "wah").data(), at, hz), measured (parked, hz), 1.0);
    CHECK (wah->scope.response (settings (parked, "wah").data(), at, 877.0) > wah->scope.response (settings (parked, "wah").data(), at, 300.0) + 12.0);

    // Mixed half and half with the guitar, the curve is that of the mix.
    parked.set ("wah.mix", 0.5f);
    for (double hz : { 200.0, 877.0, 3000.0 })
        CHECK_NEAR (wah->scope.response (settings (parked, "wah").data(), at, hz), measured (parked, hz), 1.0);

    // A cabinet is seen across the spectrum too, by what it does to the guitar alone.
    CHECK (findBlockType ("cab")->scope.spectrum);
    CHECK (findBlockType ("cab")->scope.response == nullptr);
    CHECK (! findBlockType ("comp")->scope.spectrum);
}

TEST_CASE ("Scope: the wah says where its peak is, pedal and playing together")
{
    Tone tone = toneOf ({ "wah" });
    tone.set ("wah.position", 0.3f);
    const auto chain = buildChain (tone);
    std::vector<float> l, r;

    // Parked, it is where the pedal is, before a note is played and after.
    CHECK_NEAR (chain->readout (0, 0), 0.3, 1e-6);
    runChain (*chain, sine (220.0, sr, 9600, 0.3f), l, r);
    CHECK_NEAR (chain->readout (0, 0), 0.3, 1e-3);

    // With Auto up a loud note opens it, and it falls back when the note stops.
    chain->set ("wah.auto", 0.6f);
    runChain (*chain, sine (220.0, sr, 9600, 0.3f), l, r);
    const float open = chain->readout (0, 0);
    CHECK (open > 0.7f);
    runChain (*chain, std::vector<float> (48000, 0.0f), l, r);
    CHECK_NEAR (chain->readout (0, 0), 0.3, 0.02);

    // The pedal moves it too.
    chain->set ("wah.position", 0.9f);
    runChain (*chain, std::vector<float> (9600, 0.0f), l, r);
    CHECK_NEAR (chain->readout (0, 0), 0.9, 1e-3);

    // Blocks with nothing to say read zero, as does anything out of range.
    CHECK (buildChain (toneOf ({ "comp" }))->readout (0, 0) == 0.0f);
    CHECK (chain->readout (5, 0) == 0.0f);
    CHECK (chain->readout (0, 9) == 0.0f);
}
