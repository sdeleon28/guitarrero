#include "TestFramework.h"
#include "TestHelpers.h"

#include <chrono>
#include <memory>

#include "guitarrero/ToneRack.h"

using namespace guitarrero;
using namespace helpers;

namespace
{
    constexpr double sr = 48000.0;
    constexpr int blockSize = 128;

    struct Stereo { std::vector<float> l, r; };

    Stereo run (ToneRack& rack, const std::vector<float>& in)
    {
        Stereo out { std::vector<float> (in.size()), std::vector<float> (in.size()) };
        for (int pos = 0; pos < (int) in.size(); pos += blockSize)
            rack.process (in.data() + pos, out.l.data() + pos, out.r.data() + pos, std::min (blockSize, (int) in.size() - pos));
        return out;
    }

    Stereo runSilence (ToneRack& rack, double seconds)
    {
        return run (rack, std::vector<float> ((size_t) (seconds * sr), 0.0f));
    }

    double db (double linear) { return 20.0 * std::log10 (linear + 1.0e-12); }

    /// A clean amp and cabinet with nothing else, so levels are easy to reason about.
    Tone plainClean()
    {
        Tone tone = defaultTone ("clean-glass");
        tone.set ("gate.on", 0.0f);
        return tone;
    }

    Tone cleanWithReverb()
    {
        Tone tone = plainClean();
        tone.chain.push_back (makeBlock (*findBlockType ("reverb"), tone));
        tone.set ("reverb.decay", 0.6f);
        tone.set ("reverb.mix", 0.8f);
        return tone;
    }

    std::unique_ptr<ToneRack> makeRack (std::initializer_list<Tone> tones = {})
    {
        auto rack = std::make_unique<ToneRack>();
        int slot = 0;
        for (const auto& tone : tones)
            rack->setChain (slot++, buildChain (tone));
        rack->prepare (sr, blockSize);
        return rack;
    }
}

TEST_CASE ("ToneRack: an empty rack is silent and costs nothing")
{
    auto rack = makeRack();
    const auto out = run (*rack, sine (220.0, sr, 24000, 0.2f));
    CHECK (peak (out.l) == 0.0f);
    CHECK (rack->awakeSlots() == 0);
    CHECK (! rack->isSlotUsed (0));
    CHECK (rack->chain (0) == nullptr);

    // The input is still metered so the level display keeps working.
    CHECK_NEAR (rack->readInputPeak(), 0.2, 0.01);
}

TEST_CASE ("ToneRack: the live slot sounds like its chain on its own")
{
    const Tone tone = defaultTone ("boogie-mark");
    auto rack = makeRack ({ tone });
    const auto in = pluck (110.0, sr, 48000, 0.25f);
    const auto fromRack = run (*rack, in);

    std::vector<float> l, r;
    runChain (*buildChain (tone), in, l, r);

    CHECK (rms (fromRack.l) > 0.01);
    CHECK_NEAR (db (rms (fromRack.l)), db (rms (l)), 0.1);
    CHECK (rack->awakeSlots() == 1);
    CHECK (rack->liveSlot() == 0);
    CHECK (rack->isSlotUsed (0));
    CHECK (rack->chain (0) != nullptr);
}

TEST_CASE ("ToneRack: silence in gives silence out, whichever slot is live")
{
    auto rack = makeRack ({ defaultTone ("modern-raw"), defaultTone ("modern-tight"), defaultTone ("boogie-recto"), plainClean() });
    for (int slot = 0; slot < ToneRack::numSlots; ++slot)
    {
        rack->selectSlot (slot);
        const auto out = runSilence (*rack, 0.5);
        CHECK (allFinite (out.l));
        CHECK (db (peak (out.l)) < -80.0);
    }
}

TEST_CASE ("ToneRack: after a switch the old slot goes to sleep")
{
    auto rack = makeRack ({ defaultTone ("modern-raw"), defaultTone ("clean-twin") });
    const auto riff = pluck (110.0, sr, 24000, 0.25f);
    run (*rack, riff);
    CHECK (rack->awakeSlots() == 1);

    rack->selectSlot (1);
    run (*rack, std::vector<float> (riff.begin(), riff.begin() + 2400));
    CHECK (rack->awakeSlots() == 2);     // the old tone is still ringing out

    run (*rack, riff);
    run (*rack, riff);
    CHECK (rack->awakeSlots() == 1);
}

TEST_CASE ("ToneRack: the old tone's reverb rings out under the new tone")
{
    auto rack = makeRack ({ cleanWithReverb(), plainClean() });
    run (*rack, sine (330.0, sr, 24000, 0.2f));
    rack->selectSlot (1);

    // No more playing: whatever is heard now is slot 0's tail.
    const auto tail = runSilence (*rack, 1.0);
    CHECK (db (rms (tail.l.data() + 4800, 9600)) > -60.0);
    CHECK (rack->awakeSlots() == 2);

    for (int i = 0; i < 20 && rack->awakeSlots() > 1; ++i)
        runSilence (*rack, 1.0);
    CHECK (rack->awakeSlots() == 1);
    CHECK (db (peak (runSilence (*rack, 0.2).l)) < -80.0);
}

TEST_CASE ("ToneRack: switching between slots does not click")
{
    auto rack = makeRack ({ plainClean(), plainClean() });
    const auto in = sine (220.0, sr, 96000, 0.1f);
    const auto settle = run (*rack, in);

    float steadyStep = 0.0f;
    for (size_t i = 48001; i < settle.l.size(); ++i)
        steadyStep = std::max (steadyStep, std::fabs (settle.l[i] - settle.l[i - 1]));

    // Two identical tones crossfading should be indistinguishable from one.
    float worstStep = 0.0f, last = settle.l.back();
    for (int round = 0; round < 6; ++round)
    {
        rack->selectSlot (round % 2 == 0 ? 1 : 0);
        const auto out = run (*rack, std::vector<float> (in.begin(), in.begin() + 9600));
        for (float s : out.l)
        {
            worstStep = std::max (worstStep, std::fabs (s - last));
            last = s;
        }
    }
    CHECK (worstStep < 2.0f * steadyStep);
}

TEST_CASE ("ToneRack: no slot, an empty slot or a slot out of range silences the guitar")
{
    auto rack = makeRack ({ plainClean() });
    run (*rack, sine (220.0, sr, 24000, 0.2f));

    rack->selectSlot (ToneRack::noSlot);
    CHECK (rack->liveSlot() == ToneRack::noSlot);
    run (*rack, sine (220.0, sr, 4800, 0.2f));
    CHECK (db (peak (run (*rack, sine (220.0, sr, 24000, 0.2f)).l)) < -80.0);

    rack->selectSlot (2);    // empty
    CHECK (db (peak (run (*rack, sine (220.0, sr, 24000, 0.2f)).l)) < -80.0);

    rack->selectSlot (99);
    CHECK (rack->liveSlot() == ToneRack::noSlot);

    // Out of range slots are ignored everywhere rather than crashing.
    rack->setChain (9, buildChain (plainClean()));
    rack->setFader (-1, 1.0f);
    rack->automate (7, 0, 0, 1.0f);
    CHECK (! rack->isSlotUsed (9));
    CHECK (rack->chain (9) == nullptr);
    CHECK (rack->fader (9) == 0.0f);
}

TEST_CASE ("ToneRack: a slot's fader sets its level, and the input trim is shared")
{
    auto rack = makeRack ({ plainClean() });
    const auto in = sine (220.0, sr, 48000, 0.01f);
    const double full = db (rms (run (*rack, in).l.data() + 24000, 24000));

    rack->setFader (0, 0.5f);
    CHECK_NEAR (rack->fader (0), 0.5, 1e-6);
    CHECK_NEAR (db (rms (run (*rack, in).l.data() + 24000, 24000)), full - 6.02, 0.2);
    rack->setFader (0, 1.0f);

    // The group level moves every slot on top of its own fader.
    rack->setLevel (0.5f);
    rack->setFader (0, 0.5f);
    CHECK_NEAR (rack->getLevel(), 0.5, 1e-6);
    run (*rack, in);
    CHECK_NEAR (db (rms (run (*rack, in).l.data() + 24000, 24000)), full - 12.04, 0.2);
    rack->setLevel (1.0f);
    rack->setFader (0, 1.0f);
    run (*rack, in);

    // The trim acts before the amp; a clean amp at low level follows it almost one to one.
    rack->setInputTrim (0.75f);     // +9 dB
    CHECK_NEAR (rack->getInputTrim(), 0.75, 1e-6);
    run (*rack, in);
    CHECK_NEAR (db (rms (run (*rack, in).l.data() + 24000, 24000)), full + 9.0, 1.0);
    rack->readInputPeak();
    run (*rack, in);
    CHECK_NEAR (db (rack->readInputPeak()), db (0.01) + 9.0, 0.2);
}

TEST_CASE ("ToneRack: a slot can be given another chain while it plays, without a click")
{
    auto rack = makeRack ({ plainClean() });
    const auto in = sine (220.0, sr, 48000, 0.1f);
    const auto settle = run (*rack, in);
    float steadyStep = 0.0f;
    for (size_t i = 24001; i < settle.l.size(); ++i)
        steadyStep = std::max (steadyStep, std::fabs (settle.l[i] - settle.l[i - 1]));

    // The player picks another amp mid-note.
    Tone louder = plainClean();
    louder.findBlock ("amp")->choice = "clean-twin";
    const auto replacement = buildChain (louder);
    rack->setChain (0, replacement);
    CHECK (rack->chain (0) == replacement);

    const auto during = run (*rack, in);
    float worstStep = 0.0f, last = settle.l.back();
    for (float s : during.l)
    {
        worstStep = std::max (worstStep, std::fabs (s - last));
        last = s;
    }
    CHECK (worstStep < 3.0f * steadyStep + 0.01f);
    CHECK (std::fabs (db (rms (during.l.data() + 24000, 24000)) - db (rms (settle.l.data() + 24000, 24000))) > 1.0);

    // Emptying the slot silences it; filling it again brings it back.
    rack->setChain (0, nullptr);
    CHECK (! rack->isSlotUsed (0));
    run (*rack, in);
    CHECK (db (peak (run (*rack, in).l)) < -80.0);
    rack->setChain (0, buildChain (plainClean()));
    run (*rack, in);
    CHECK (db (rms (run (*rack, in).l)) > -60.0);
}

TEST_CASE ("ToneRack: several changes of chain in quick succession end on the last one")
{
    auto rack = makeRack ({ plainClean() });
    run (*rack, sine (220.0, sr, 4800, 0.1f));

    std::shared_ptr<Chain> last;
    for (int i = 0; i < 20; ++i)
    {
        Tone tone = plainClean();
        tone.set ("amp.master", 0.1f + 0.04f * (float) i);
        last = buildChain (tone);
        rack->setChain (0, last);
        if (i % 3 == 0)
            run (*rack, sine (220.0, sr, 64, 0.1f));
    }
    run (*rack, sine (220.0, sr, 9600, 0.1f));
    CHECK (rack->chain (0) == last);

    // What plays is the last chain: moving its control is heard.
    const auto in = sine (220.0, sr, 24000, 0.02f);
    const double before = db (rms (run (*rack, in).l.data() + 12000, 12000));
    last->set ("amp.master", 0.3f);
    run (*rack, in);
    CHECK (db (rms (run (*rack, in).l.data() + 12000, 12000)) < before - 6.0);
}

TEST_CASE ("ToneRack: automation reaches the chain a slot is playing")
{
    auto rack = makeRack ({ plainClean(), plainClean() });
    const auto chain = rack->chain (1);
    int block = 0, param = 0;
    REQUIRE (chain->resolve ("amp.gain", block, param));

    // Before the audio thread has run, a slot has not taken its chain up yet.
    runSilence (*rack, 0.05);
    rack->automate (1, block, param, 0.2f);
    CHECK_NEAR (chain->get ("amp.gain"), 0.2, 1e-6);

    chain->setHeld (block, param, true);
    rack->automate (1, block, param, 0.9f);
    CHECK_NEAR (chain->get ("amp.gain"), 0.2, 1e-6);
}

TEST_CASE ("ToneRack: a chain put in a sleeping slot is ready from the first note")
{
    auto rack = makeRack ({ plainClean(), defaultTone ("modern-raw") });
    runSilence (*rack, 0.2);

    // Slot 1 has never played. Give it a different tone, as loading the next song does, then switch to it on a note.
    Tone next = plainClean();
    next.findBlock ("amp")->choice = "clean-twin";
    next.findBlock ("cab")->choice = "bogren-rhythm";
    next.set ("amp.master", 0.8f);
    rack->setChain (1, buildChain (next));
    runSilence (*rack, 0.05);

    rack->selectSlot (1);
    const auto in = sine (220.0, sr, 9600, 0.05f);
    const auto first = run (*rack, in);

    std::vector<float> l, r;
    runChain (*buildChain (next), in, l, r);

    // After the 5 ms input fade the two already match: no slow fade-in, no glide from the old sound.
    CHECK_NEAR (db (rms (first.l.data() + 480, 960)), db (rms (l.data() + 480, 960)), 1.0);
    CHECK_NEAR (db (rms (first.l.data() + 4800, 4800)), db (rms (l.data() + 4800, 4800)), 0.2);
}

TEST_CASE ("ToneRack: tempo-matched blocks are told where the song is")
{
    Tone chopped = plainClean();
    chopped.chain.push_back (makeBlock (*findBlockType ("stutter"), chopped));
    chopped.set ("stutter.rate", 0.0f);     // quarter notes: open on the beat, shut on the off-beat
    auto rack = makeRack ({ chopped });

    // Start half way through a beat, in the shut half.
    rack->setBeat (8.5, 1.0 / 24000.0);
    const auto out = run (*rack, sine (220.0, sr, 24000, 0.1f));
    const double shut = db (rms (out.l.data() + 1000, 9000));
    const double open = db (rms (out.l.data() + 13000, 9000));
    CHECK (open > -50.0);
    CHECK (shut < open - 40.0);
}

TEST_CASE ("ToneRack: with no song to follow, tempo-matched blocks tick at 90 bpm")
{
    Tone chopped = plainClean();
    chopped.chain.push_back (makeBlock (*findBlockType ("stutter"), chopped));
    chopped.set ("stutter.rate", 0.0f);     // quarter notes
    auto rack = makeRack ({ chopped });

    // A beat at 90 bpm is 32000 samples: open for the first half of it, shut for the second.
    const auto out = run (*rack, sine (220.0, sr, 64000, 0.1f));
    const auto part = [&out] (int from) { return db (rms (out.l.data() + from, 12000)); };
    CHECK (part (2000) > -50.0);
    CHECK (part (18000) < part (2000) - 40.0);
    CHECK_NEAR (part (34000), part (2000), 1.0);
    CHECK (part (50000) < part (2000) - 40.0);

    // A tempo given without a place in the song takes over from where the beat is.
    rack->setTempo (1.0 / 24000.0);         // 120 bpm; the rack stands at beat 2
    const auto faster = run (*rack, sine (220.0, sr, 24000, 0.1f));
    CHECK (db (rms (faster.l.data() + 1000, 10000)) > -50.0);
    CHECK (db (rms (faster.l.data() + 13000, 10000)) < db (rms (faster.l.data() + 1000, 10000)) - 40.0);
}

TEST_CASE ("ToneRack: output stays below full scale with every fader pushed")
{
    Tone loud = defaultTone ("modern-tight");
    loud.chain.push_back (makeBlock (*findBlockType ("reverb"), loud));
    loud.chain.push_back (makeBlock (*findBlockType ("volume"), loud));
    loud.set ("volume.level", 1.0f);
    loud.set ("amp.master", 1.0f);
    auto rack = makeRack ({ loud, loud, loud, loud });
    for (int i = 0; i < ToneRack::numSlots; ++i)
        rack->setFader (i, 4.0f);

    const auto in = sine (110.0, sr, 9600, 0.9f);
    for (int round = 0; round < 8; ++round)
    {
        rack->selectSlot (round % ToneRack::numSlots);
        const auto out = run (*rack, in);
        CHECK (allFinite (out.l));
        CHECK (peak (out.l) < 1.0f);
        CHECK (peak (out.r) < 1.0f);
    }
    CHECK (rack->readOutputPeak() < 1.0f);
}

TEST_CASE ("ToneRack: accepts any block size, and is silent before it is prepared")
{
    ToneRack unprepared;
    unprepared.setChain (0, buildChain (plainClean()));
    std::vector<float> some (256, 0.5f), l (256, 1.0f), r (256, 1.0f);
    unprepared.process (some.data(), l.data(), r.data(), 256);
    CHECK (peak (l) == 0.0f);

    auto rack = makeRack ({ defaultTone ("modern-raw"), cleanWithReverb() });
    const auto in = pluck (110.0, sr, 20000, 0.25f);
    std::vector<float> outL (in.size()), outR (in.size());
    int pos = 0, round = 0;
    for (int size : { 1, 3, 64, 255, 256, 257, 1000, 4096, 14068 })
    {
        rack->selectSlot (round++ % 2);
        rack->process (in.data() + pos, outL.data() + pos, outR.data() + pos, size);
        pos += size;
    }
    CHECK (pos == (int) in.size());
    CHECK (allFinite (outL));
    CHECK (rms (outL) > 0.001);
}

TEST_CASE ("Performance: four loaded tones cost about the same as one")
{
    const auto start = std::chrono::steady_clock::now();
    auto rack = makeRack ({ defaultTone ("modern-raw"), defaultTone ("modern-tight"), defaultTone ("boogie-recto"), defaultTone ("clean-twin") });
    std::printf ("    building and preparing four tones took %.2f s\n",
                 std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count());

    const auto in = pluck (110.0, sr, 48000 * 4, 0.25f);
    const auto time = [&] (int switchesPerSecond)
    {
        const auto begin = std::chrono::steady_clock::now();
        std::vector<float> l (blockSize), r (blockSize);
        const int blocksBetweenSwitches = switchesPerSecond > 0 ? (int) (sr / blockSize / switchesPerSecond) : 0;
        int slot = 0;
        for (int pos = 0, block = 0; pos + blockSize <= (int) in.size(); pos += blockSize, ++block)
        {
            if (blocksBetweenSwitches > 0 && block % blocksBetweenSwitches == 0)
                rack->selectSlot (++slot % ToneRack::numSlots);
            rack->process (in.data() + pos, l.data(), r.data(), blockSize);
        }
        return 100.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - begin).count() / 4.0;
    };

    const double steady = time (0);
    std::printf ("    one tone live, three asleep    %4.1f%% of one core\n", steady);
    CHECK (rack->awakeSlots() == 1);
    const double busy = time (8);
    std::printf ("    switching tone 8 times a second %4.1f%% of one core\n", busy);
    CHECK (steady < 50.0);
    CHECK (busy < 80.0);
}
