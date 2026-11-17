#include "TestFramework.h"
#include "TestHelpers.h"

#include "divague/Chain.h"
#include "divague/Scope.h"

using namespace divague;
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
