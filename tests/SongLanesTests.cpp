#include "TestFramework.h"
#include "TestHelpers.h"

#include "guitarrero/SongLanes.h"

using namespace guitarrero;
using namespace helpers;

namespace
{
    /// A clean tone with two delays, in slot 0; slot 1 is empty.
    struct Fixture
    {
        Fixture()
        {
            tone = defaultTone ("clean-glass");
            tone.id = "clean";
            tone.chain.push_back (makeBlock (*findBlockType ("delay"), tone));
            tone.chain.push_back (makeBlock (*findBlockType ("delay"), tone));
            tone.set ("delay.mix", 0.25f);
            chain = buildChain (tone);
            data.slots.push_back ({ "clean", 1.0f });
        }

        SongLanes lanes() const
        {
            return { data, [this] (int slot) { return slot == 0 ? &tone : nullptr; },
                     [this] (int slot) { return slot == 0 ? chain : nullptr; } };
        }

        Tone tone;
        std::shared_ptr<Chain> chain;
        SongUserData data;
    };

    const LaneRef volume {};
    const LaneRef delayMix { 0, "delay.mix" };
    const LaneRef secondDelayOn { 0, "delay-2.on" };
    const LaneRef delayTime { 0, "delay.time" };
}

TEST_CASE ("SongLanes: a lane is named and read as the control it moves")
{
    const Fixture f;
    const auto lanes = f.lanes();

    CHECK (lanes.name (volume) == "Volume");
    CHECK (lanes.name (delayMix) == "Delay Mix");
    CHECK (lanes.name (secondDelayOn) == "Delay 2 On");
    CHECK (lanes.name ({ 0, "nothing.here" }) == "nothing.here");

    CHECK (lanes.reading (volume, 0.0f) == "Off");
    CHECK (lanes.reading (volume, fullVolume) == "0.0 dB");
    CHECK (lanes.reading (delayMix, 0.32f) == "32%");
    CHECK (lanes.reading (secondDelayOn, 1.0f) == "On");
    CHECK (lanes.reading (secondDelayOn, 0.2f) == "Off");
    CHECK (lanes.reading ({ 1, "delay.mix" }, 0.5f) == "50%");
}

TEST_CASE ("SongLanes: what a lane holds before it is drawn, and how it steps")
{
    const Fixture f;
    const auto lanes = f.lanes();

    CHECK (lanes.base (volume) == fullVolume);
    CHECK (std::abs (lanes.base (delayMix) - 0.25f) < 1.0e-6f);
    CHECK (lanes.base ({ 1, "delay.mix" }) == 0.0f);

    CHECK (lanes.steps (volume) == 0);
    CHECK (lanes.steps (delayMix) == 0);
    CHECK (lanes.steps (secondDelayOn) == 2);
    CHECK (lanes.steps (delayTime) > 2);

    CHECK (lanes.exists (volume));
    CHECK (lanes.exists (delayMix));
    CHECK (! lanes.exists ({ 0, "nothing.here" }));
    CHECK (! lanes.exists ({ 1, "delay.mix" }));
}

TEST_CASE ("SongLanes: the lanes that move in a stretch, and points put in and taken out")
{
    Fixture f;
    const BeatRange first { 0.0, 8.0 }, second { 8.0, 16.0 };
    CHECK (f.lanes().lanesIn (first).empty());

    putLanePoints (f.data, delayMix, { { 2.0, 0.25f }, { 4.0, 0.9f } });
    putLanePoints (f.data, volume, { { 10.0, fullVolume }, { 12.0, 0.0f } });
    putLanePoints (f.data, { 1, "delay.mix" }, { { 2.0, 0.0f }, { 4.0, 1.0f } });     // no tone there: never counts
    CHECK (f.data.lanes.size() == 2);
    CHECK (f.lanes().points (delayMix).size() == 2);
    CHECK (f.lanes().points (volume).size() == 2);
    CHECK (f.lanes().points (delayTime).empty());

    const std::vector<LaneRef> inFirst { delayMix };
    CHECK (f.lanes().lanesIn (first) == inFirst);
    CHECK (f.lanes().anyControlMovesIn (first));
    const std::vector<LaneRef> inSecond { volume };
    CHECK (f.lanes().lanesIn (second) == inSecond);
    CHECK (! f.lanes().anyControlMovesIn (second));

    putLanePoints (f.data, delayMix, {});
    CHECK (f.data.findLane (0, "delay.mix") == nullptr);
    CHECK (f.data.lanes.size() == 1);
}
