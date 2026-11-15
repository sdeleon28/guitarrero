#include "TestFramework.h"
#include "TestHelpers.h"

#include <chrono>
#include <memory>

#include "divague/ToneRack.h"

using namespace divague;
using namespace helpers;

namespace
{
    constexpr double sr = 48000.0;
    constexpr int blockSize = 128;

    std::unique_ptr<ToneRack> makeRack()
    {
        auto rack = std::make_unique<ToneRack>();
        addCatalogue (*rack);
        return rack;
    }

    struct Stereo { std::vector<float> l, r; };

    Stereo run (ToneRack& rack, const std::vector<float>& in)
    {
        Stereo out { std::vector<float> (in.size()), std::vector<float> (in.size()) };
        for (int pos = 0; pos < (int) in.size(); pos += blockSize)
        {
            const int n = std::min (blockSize, (int) in.size() - pos);
            rack.process (in.data() + pos, out.l.data() + pos, out.r.data() + pos, n);
        }
        return out;
    }

    Stereo runSilence (ToneRack& rack, double seconds)
    {
        return run (rack, std::vector<float> ((size_t) (seconds * sr), 0.0f));
    }

    double db (double linear) { return 20.0 * std::log10 (linear + 1.0e-12); }

    /// A clean tone with no gate or effects, so levels are easy to reason about.
    Tone plainClean()
    {
        Tone tone = defaultTone ("clean-glass");
        tone.values[(size_t) Param::gate] = 0.0f;
        return tone;
    }

    Tone cleanWithReverb()
    {
        Tone tone = plainClean();
        tone.values[(size_t) Param::reverbOn] = 1.0f;
        tone.values[(size_t) Param::reverbDecay] = 0.6f;
        tone.values[(size_t) Param::reverbMix] = 0.8f;
        return tone;
    }
}

TEST_CASE ("ToneRack: an empty rack is silent and costs nothing")
{
    auto rack = makeRack();
    rack->prepare (sr, blockSize);

    const auto out = run (*rack, sine (220.0, sr, 24000, 0.2f));
    CHECK (peak (out.l) == 0.0f);
    CHECK (peak (out.r) == 0.0f);
    CHECK (rack->awakeSlots() == 0);
    CHECK (! rack->isSlotUsed (0));

    // The input is still metered so the tuner and level display keep working.
    CHECK_NEAR (rack->readInputPeak(), 0.2, 0.01);
}

TEST_CASE ("ToneRack: the live slot sounds like a single amp with the same tone")
{
    auto rack = makeRack();
    rack->setTone (0, resolve (defaultTone ("boogie-mark")));
    rack->prepare (sr, blockSize);

    AmpEngine engine;
    addCatalogue (engine);
    applyTone (engine, resolve (defaultTone ("boogie-mark")));
    engine.prepare (sr, blockSize);

    const auto in = pluck (110.0, sr, 48000, 0.25f);
    const auto fromRack = run (*rack, in);

    std::vector<float> l (in.size()), r (in.size());
    for (int pos = 0; pos < (int) in.size(); pos += blockSize)
        engine.process (in.data() + pos, l.data() + pos, r.data() + pos, blockSize);

    CHECK (rms (fromRack.l) > 0.01);
    CHECK_NEAR (db (rms (fromRack.l)), db (rms (l)), 0.1);
    CHECK_NEAR (db (rms (fromRack.r)), db (rms (r)), 0.1);
    CHECK (rack->awakeSlots() == 1);
    CHECK (rack->liveSlot() == 0);
    CHECK (rack->isSlotUsed (0));
}

TEST_CASE ("ToneRack: silence in gives silence out")
{
    auto rack = makeRack();
    for (int i = 0; i < ToneRack::numSlots; ++i)
        rack->setTone (i, resolve (defaultTone (ampCatalogue()[(size_t) i].id)));
    rack->prepare (sr, blockSize);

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
    auto rack = makeRack();
    rack->setTone (0, resolve (defaultTone ("modern-raw")));
    rack->setTone (1, resolve (defaultTone ("clean-twin")));
    rack->prepare (sr, blockSize);

    const auto riff = pluck (110.0, sr, 24000, 0.25f);
    run (*rack, riff);
    CHECK (rack->awakeSlots() == 1);

    rack->selectSlot (1);
    run (*rack, std::vector<float> (riff.begin(), riff.begin() + 2400));
    CHECK (rack->awakeSlots() == 2); // the old tone is still ringing out
    CHECK (rack->liveSlot() == 1);

    run (*rack, riff);
    run (*rack, riff);
    CHECK (rack->awakeSlots() == 1);
}

TEST_CASE ("ToneRack: the old tone's reverb rings out under the new tone")
{
    auto rack = makeRack();
    rack->setTone (0, resolve (cleanWithReverb()));
    rack->setTone (1, resolve (plainClean()));
    rack->prepare (sr, blockSize);

    run (*rack, sine (330.0, sr, 24000, 0.2f));
    rack->selectSlot (1);

    // No more playing: whatever is heard now is slot 0's tail.
    const auto tail = runSilence (*rack, 1.0);
    const double early = db (rms (tail.l.data() + 4800, 9600));
    CHECK (early > -60.0);
    CHECK (rack->awakeSlots() == 2);

    // It dies away and the slot is put to sleep.
    for (int i = 0; i < 20 && rack->awakeSlots() > 1; ++i)
        runSilence (*rack, 1.0);
    CHECK (rack->awakeSlots() == 1);
    CHECK (db (peak (runSilence (*rack, 0.2).l)) < -80.0);
}

TEST_CASE ("ToneRack: without reverb the old tone is gone almost at once")
{
    auto rack = makeRack();
    rack->setTone (0, resolve (plainClean()));
    rack->setTone (1, resolve (plainClean()));
    rack->prepare (sr, blockSize);

    run (*rack, sine (330.0, sr, 24000, 0.2f));
    rack->selectSlot (1);
    const auto after = runSilence (*rack, 0.5);
    CHECK (db (rms (after.l.data() + 4800, 4800)) < -70.0);
}

TEST_CASE ("ToneRack: switching between slots does not click")
{
    auto rack = makeRack();
    rack->setTone (0, resolve (plainClean()));
    rack->setTone (1, resolve (plainClean()));
    rack->prepare (sr, blockSize);

    const auto in = sine (220.0, sr, 96000, 0.1f);
    const auto settle = run (*rack, in);

    float steadyStep = 0.0f;
    for (size_t i = 48001; i < settle.l.size(); ++i)
        steadyStep = std::max (steadyStep, std::fabs (settle.l[i] - settle.l[i - 1]));
    REQUIRE (steadyStep > 0.0f);

    // Switch back and forth mid-note. Two identical tones crossfading should be
    // indistinguishable from one, so no step may be much larger than the sine's own.
    float worstStep = 0.0f;
    float last = settle.l.back();
    for (int round = 0; round < 6; ++round)
    {
        rack->selectSlot (round % 2 == 0 ? 1 : 0);
        const auto out = run (*rack, std::vector<float> (in.begin(), in.begin() + 9600));
        for (float s : out.l)
        {
            worstStep = std::max (worstStep, std::fabs (s - last));
            last = s;
        }
        CHECK (db (rms (out.l.data() + 4800, 4800)) > db (rms (settle.l.data() + 48000, 4800)) - 1.0);
    }
    CHECK (worstStep < 2.0f * steadyStep);
}

TEST_CASE ("ToneRack: no slot selected silences the guitar")
{
    auto rack = makeRack();
    rack->setTone (0, resolve (plainClean()));
    rack->prepare (sr, blockSize);
    run (*rack, sine (220.0, sr, 24000, 0.2f));

    rack->selectSlot (ToneRack::noSlot);
    CHECK (rack->liveSlot() == ToneRack::noSlot);
    run (*rack, sine (220.0, sr, 4800, 0.2f));
    const auto out = run (*rack, sine (220.0, sr, 24000, 0.2f));
    CHECK (db (peak (out.l)) < -80.0);

    rack->readInputPeak();
    run (*rack, sine (220.0, sr, 4800, 0.2f));
    CHECK_NEAR (rack->readInputPeak(), 0.2, 0.01);
    CHECK (! rack->isGateOpen());
}

TEST_CASE ("ToneRack: an empty or out of range slot cannot be made live")
{
    auto rack = makeRack();
    rack->setTone (0, resolve (plainClean()));
    rack->prepare (sr, blockSize);

    rack->selectSlot (2); // empty
    run (*rack, sine (220.0, sr, 4800, 0.2f));
    CHECK (db (peak (run (*rack, sine (220.0, sr, 24000, 0.2f)).l)) < -80.0);

    rack->selectSlot (99);
    CHECK (rack->liveSlot() == ToneRack::noSlot);
    rack->selectSlot (-7);
    CHECK (rack->liveSlot() == ToneRack::noSlot);

    // Out of range slots are ignored everywhere rather than crashing.
    rack->setTone (9, resolve (plainClean()));
    rack->setParam (9, Param::gain, 1.0f);
    rack->setFader (-1, 1.0f);
    rack->clearSlot (4);
    CHECK (! rack->isSlotUsed (9));
    CHECK (rack->getParam (9, Param::gain) == 0.0f);
    CHECK (rack->fader (9) == 0.0f);
}

TEST_CASE ("ToneRack: clearing the live slot silences it")
{
    auto rack = makeRack();
    rack->setTone (0, resolve (plainClean()));
    rack->prepare (sr, blockSize);
    CHECK (db (rms (run (*rack, sine (220.0, sr, 24000, 0.2f)).l)) > -60.0);

    rack->clearSlot (0);
    CHECK (! rack->isSlotUsed (0));
    run (*rack, sine (220.0, sr, 4800, 0.2f));
    CHECK (db (peak (run (*rack, sine (220.0, sr, 24000, 0.2f)).l)) < -80.0);
}

TEST_CASE ("ToneRack: a slot's fader sets its level")
{
    auto rack = makeRack();
    rack->setTone (0, resolve (plainClean()));
    rack->prepare (sr, blockSize);

    const auto in = sine (220.0, sr, 48000, 0.02f);
    const double full = db (rms (run (*rack, in).l.data() + 24000, 24000));

    rack->setFader (0, 0.5f);
    CHECK_NEAR (rack->fader (0), 0.5, 1e-6);
    const double half = db (rms (run (*rack, in).l.data() + 24000, 24000));
    CHECK_NEAR (half, full - 6.02, 0.2);

    rack->setFader (0, 0.0f);
    CHECK (db (rms (run (*rack, in).l.data() + 24000, 24000)) < -100.0);
}

TEST_CASE ("ToneRack: each slot keeps its own tone")
{
    auto rack = makeRack();
    rack->setTone (0, resolve (defaultTone ("modern-raw")));
    Tone quiet = plainClean();
    quiet.values[(size_t) Param::volume] = 0.25f;
    rack->setTone (1, resolve (quiet));
    rack->prepare (sr, blockSize);

    CHECK_NEAR (rack->getParam (0, Param::boostOn), 1.0, 1e-6);
    CHECK_NEAR (rack->getParam (1, Param::boostOn), 0.0, 1e-6);
    CHECK_NEAR (rack->getParam (1, Param::volume), 0.25, 1e-6);

    rack->setParam (1, Param::volume, 0.6f);
    CHECK_NEAR (rack->getParam (1, Param::volume), 0.6, 1e-6);
    CHECK_NEAR (rack->getParam (0, Param::volume), 0.5, 1e-6);

    const auto in = pluck (110.0, sr, 48000, 0.25f);
    const double driven = db (rms (run (*rack, in).l));
    rack->selectSlot (1);
    run (*rack, in);
    const double clean = db (rms (run (*rack, in).l));
    CHECK (std::fabs (driven - clean) > 1.0);
}

TEST_CASE ("ToneRack: the input trim is shared by every slot")
{
    auto rack = makeRack();
    for (int i = 0; i < ToneRack::numSlots; ++i)
        rack->setTone (i, resolve (plainClean()));
    rack->setInputTrim (0.8f);
    for (int i = 0; i < ToneRack::numSlots; ++i)
        CHECK_NEAR (rack->getParam (i, Param::inputTrim), 0.8, 1e-6);

    // Loading a tone does not undo it.
    rack->setTone (2, resolve (defaultTone ("clean-twin")));
    CHECK_NEAR (rack->getParam (2, Param::inputTrim), 0.8, 1e-6);
}

TEST_CASE ("ToneRack: a tone loaded into a sleeping slot is ready from the first note")
{
    auto rack = makeRack();
    rack->setTone (0, resolve (plainClean()));
    rack->setTone (1, resolve (defaultTone ("modern-raw")));
    rack->prepare (sr, blockSize);
    runSilence (*rack, 0.2);

    // Slot 1 has never played. Give it a different amp, cabinet and level, as
    // loading the next song does, then switch to it on a note.
    Tone next = plainClean();
    next.amp = "clean-twin";
    next.cab = "bogren-rhythm";
    next.values[(size_t) Param::volume] = 0.7f;
    rack->setTone (1, resolve (next));
    runSilence (*rack, 0.05);

    rack->selectSlot (1);
    const auto in = sine (220.0, sr, 9600, 0.05f);
    const auto first = run (*rack, in);

    // Reference: an engine that has had that tone all along.
    AmpEngine engine;
    addCatalogue (engine);
    applyTone (engine, resolve (next));
    engine.prepare (sr, blockSize);
    std::vector<float> l (in.size()), r (in.size());
    for (int pos = 0; pos < (int) in.size(); pos += blockSize)
        engine.process (in.data() + pos, l.data() + pos, r.data() + pos, blockSize);

    // After the 5 ms input fade the two must already match: no slow fade-in
    // from the capture change, no glide from the old level.
    CHECK_NEAR (db (rms (first.l.data() + 480, 960)), db (rms (l.data() + 480, 960)), 1.0);
    CHECK_NEAR (db (rms (first.l.data() + 4800, 4800)), db (rms (l.data() + 4800, 4800)), 0.2);
}

TEST_CASE ("ToneRack: a tone loaded after start-up settles in the background and then sleeps")
{
    auto rack = makeRack();
    rack->setTone (0, resolve (plainClean()));
    rack->prepare (sr, blockSize);
    runSilence (*rack, 0.1);
    CHECK (rack->awakeSlots() == 1);

    // Loading a tone wakes the slot briefly so the new capture is settled
    // before it is ever switched to, then lets it sleep again.
    rack->setTone (2, resolve (defaultTone ("boogie-recto")));
    runSilence (*rack, 0.05);
    CHECK (rack->awakeSlots() == 2);
    runSilence (*rack, 1.0);
    CHECK (rack->awakeSlots() == 1);

    // Switching to it on silence is then inaudible.
    rack->selectSlot (2);
    CHECK (db (peak (runSilence (*rack, 0.5).l)) < -80.0);
}

TEST_CASE ("ToneRack: output stays below full scale with every fader pushed")
{
    auto rack = makeRack();
    for (int i = 0; i < ToneRack::numSlots; ++i)
    {
        Tone loud = defaultTone ("modern-tight");
        loud.values[(size_t) Param::volume] = 1.0f;
        loud.values[(size_t) Param::master] = 1.0f;
        loud.values[(size_t) Param::reverbOn] = 1.0f;
        rack->setTone (i, resolve (loud));
        rack->setFader (i, 4.0f);
    }
    rack->prepare (sr, blockSize);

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

TEST_CASE ("ToneRack: accepts any block size and other sample rates")
{
    auto rack = makeRack();
    rack->setTone (0, resolve (defaultTone ("modern-raw")));
    rack->setTone (1, resolve (cleanWithReverb()));
    rack->prepare (44100.0, 512);

    const auto in = pluck (110.0, 44100.0, 20000, 0.25f);
    std::vector<float> l (in.size()), r (in.size());
    int pos = 0, round = 0;
    for (int size : { 1, 3, 64, 255, 256, 257, 1000, 4096, 14068 })
    {
        rack->selectSlot (round++ % 2);
        rack->process (in.data() + pos, l.data() + pos, r.data() + pos, size);
        pos += size;
    }
    CHECK (pos == (int) in.size());
    CHECK (allFinite (l));
    CHECK (rms (l) > 0.001);
}

TEST_CASE ("ToneRack: before prepare the output is silence")
{
    auto rack = makeRack();
    rack->setTone (0, resolve (plainClean()));
    std::vector<float> in (256, 0.5f), l (256, 1.0f), r (256, 1.0f);
    rack->process (in.data(), l.data(), r.data(), 256);
    CHECK (peak (l) == 0.0f);
    CHECK (peak (r) == 0.0f);
}

TEST_CASE ("Performance: four loaded tones cost about the same as one amp")
{
    auto rack = makeRack();
    const char* const amps[] = { "modern-raw", "modern-tight", "boogie-recto", "clean-twin" };

    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < ToneRack::numSlots; ++i)
        rack->setTone (i, resolve (defaultTone (amps[i])));
    rack->prepare (sr, blockSize);
    const double prepareSeconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();
    std::printf ("    preparing the rack took %.2f s\n", prepareSeconds);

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
        const double seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - begin).count();
        return 100.0 * seconds / 4.0;
    };

    const double steady = time (0);
    std::printf ("    one tone live, three asleep    %4.1f%% of one core\n", steady);
    CHECK (rack->awakeSlots() == 1);

    const double busy = time (8);
    std::printf ("    switching tone 8 times a second %4.1f%% of one core\n", busy);

    CHECK (steady < 50.0);
    CHECK (busy < 80.0);
}
