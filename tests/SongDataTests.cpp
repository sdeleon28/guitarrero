#include "TestFramework.h"

#include "guitarrero/SongData.h"

using namespace guitarrero;

namespace
{
    bool sameSwitches (const std::vector<ToneSwitch>& a, const std::vector<ToneSwitch>& expected)
    {
        if (a.size() != expected.size())
            return false;
        size_t i = 0;
        for (const auto& e : expected)
        {
            if (std::fabs (a[i].beat - e.beat) > 1e-9 || a[i].slot != e.slot)
                return false;
            ++i;
        }
        return true;
    }

    std::string describe (const std::vector<ToneSwitch>& switches)
    {
        std::string text;
        for (const auto& s : switches)
            text += "(" + std::to_string (s.beat) + " -> " + std::to_string (s.slot) + ") ";
        return text;
    }

    std::string describe (const std::vector<AutomationPoint>& points)
    {
        std::string text;
        for (const auto& p : points)
            text += "(" + std::to_string (p.beat) + ", " + std::to_string (p.value) + ") ";
        return text;
    }

    float baseHalf (int, const std::string&) { return 0.5f; }

    /// Feeds the recorder the playhead of uninterrupted playback between two beats.
    void play (AutomationRecorder& recorder, double from, double to)
    {
        for (double beat = from; beat <= to + 1.0e-9; beat += 0.5)
            REQUIRE (recorder.tick (beat, true));
    }
}

#define CHECK_SWITCHES(actual, ...) \
    do { const auto& switchesToCheck = (actual); \
         test::report (sameSwitches (switchesToCheck, __VA_ARGS__), #actual, __FILE__, __LINE__, "got " + describe (switchesToCheck)); } while (false)

// --- Document -----------------------------------------------------------------

TEST_CASE ("SongData: a user.json is read in full")
{
    SongUserData data;
    REQUIRE (parseSongUserData (R"({
        "format": 1,
        "programChange": 3,
        "slots": [ { "tone": "rhythm-5150", "fader": 0.8, "color": "#e0352b" }, { "tone": "lead", "fader": 1.0 } ],
        "guitars": { "fader": 0.7, "color": "#f0d000" },
        "switches": [ { "beat": 64.0, "slot": 1 }, { "beat": 0.0, "slot": 0 }, { "beat": 96.0, "slot": 0 } ],
        "automation": [ { "slot": 1, "param": "delay.mix", "points": [ [72.0, 0.4], [64.0, 0.0] ] } ],
        "stems": { "drums.flac": { "gain": 0.8, "mute": false, "color": "#2f6fe6" }, "guitar.flac": { "mute": true } }
    })", data));

    CHECK (data.programChange == 3);
    REQUIRE (data.slots.size() == 2);
    CHECK (data.slots[0].tone == "rhythm-5150");
    CHECK_NEAR (data.slots[0].fader, 0.8, 1e-6);
    CHECK (data.slots[1].tone == "lead");
    CHECK (toJson (data).find ("\"fader\": 0.7") == std::string::npos);  // a song's own group level is from before setlists kept it

    // The colours the player gave the mixer's faders; the rest keep the ones they come with.
    CHECK (data.slots[0].colour == 0xe0352b);
    CHECK (data.slots[1].colour == noColour);
    CHECK (data.guitarColour == 0xf0d000);
    CHECK (data.stemMix ("drums.flac").colour == 0x2f6fe6);
    CHECK (data.stemMix ("guitar.flac").colour == noColour);
    CHECK (data.stemMix ("never-saved.flac").colour == noColour);

    // Sorted, and the opening "slot 0" switch says nothing so it is gone.
    CHECK_SWITCHES (data.switches, { { 64.0, 1 }, { 96.0, 0 } });

    REQUIRE (data.lanes.size() == 1);
    CHECK (data.lanes[0].slot == 1);
    CHECK (data.lanes[0].param == "delay.mix");
    REQUIRE (data.lanes[0].points.size() == 2);
    CHECK_NEAR (data.lanes[0].points[0].beat, 64.0, 1e-9);
    CHECK_NEAR (data.lanes[0].points[1].value, 0.4, 1e-6);
    CHECK (data.findLane (1, "delay.mix") == &data.lanes[0]);
    CHECK (data.findLane (0, "delay.mix") == nullptr);
    CHECK (data.findLane (1, "amp.gain") == nullptr);

    CHECK_NEAR (data.stemMix ("drums.flac").gain, 0.8, 1e-6);
    CHECK (! data.stemMix ("drums.flac").mute);
    CHECK (data.stemMix ("guitar.flac").mute);
    CHECK_NEAR (data.stemMix ("guitar.flac").gain, 1.0, 1e-6);
    CHECK_NEAR (data.stemMix ("never-saved.flac").gain, 1.0, 1e-6);
    CHECK (! data.stemMix ("never-saved.flac").mute);
}

TEST_CASE ("SongData: an empty document is an empty song")
{
    SongUserData data;
    REQUIRE (parseSongUserData ("{}", data));
    CHECK (data.programChange == 0);
    CHECK (data.slots.empty());
    CHECK (toJson (data).find ("guitars") == std::string::npos);    // nothing to say about a group left as it comes
    CHECK (toJson (data).find ("backing") == std::string::npos);
    CHECK (data.switches.empty());
    CHECK (data.lanes.empty());
    CHECK (data.volume.empty());
    CHECK (toJson (data).find ("volume") == std::string::npos);     // a guitar at full throughout says nothing
    CHECK (data.stems.empty());
}

TEST_CASE ("SongData: the guitar's volume is read in range, without the points that change nothing")
{
    SongUserData data;
    REQUIRE (parseSongUserData (R"({ "volume": [ [16, 1.4], [8, 1], [24, -0.5], [32, 0], "junk", [40] ] })", data));

    // Sorted, brought into range, and the first point, full like the song before it, dropped.
    REQUIRE (data.volume.size() == 2);
    CHECK_NEAR (data.volume[0].beat, 16.0, 1e-9);
    CHECK_NEAR (data.volume[0].value, 1.0, 1e-6);
    CHECK_NEAR (data.volume[1].beat, 24.0, 1e-9);
    CHECK_NEAR (data.volume[1].value, 0.0, 1e-6);
}

TEST_CASE ("SongData: writing and reading back gives the same data")
{
    SongUserData data;
    data.programChange = 12;
    data.slots = { { "a", 0.5f }, { "", 1.0f }, { "c", 2.0f } };
    data.slots[2].colour = 0x00e0d6;
    data.guitarColour = 0x000000;                   // black is a colour like any other
    data.backingColour = 0x3aa655;
    data.switches = { { 16.0, 2 }, { 32.5, 0 } };
    data.lanes = { { 0, "volume.level", { { 0.0, 0.5f }, { 8.0, 0.75f } } }, { 2, "reverb.on", { { 16.0, 1.0f } } } };
    data.volume = { { 8.0, 0.0f }, { 16.0, 1.0f } };
    data.stems["drums.flac"] = { 0.25f, true };
    data.stems["keys.flac"].colour = 0x7ab8ff;

    SongUserData again;
    REQUIRE (parseSongUserData (toJson (data), again));
    CHECK (again.programChange == 12);
    REQUIRE (again.slots.size() == 3);
    CHECK (again.slots[1].tone.empty());
    CHECK_NEAR (again.slots[2].fader, 2.0, 1e-6);
    CHECK (again.slots[0].colour == noColour);
    CHECK (again.slots[2].colour == 0x00e0d6);
    CHECK (again.guitarColour == 0x000000);
    CHECK (again.backingColour == 0x3aa655);
    CHECK (again.stemMix ("drums.flac").colour == noColour);
    CHECK (again.stemMix ("keys.flac").colour == 0x7ab8ff);
    CHECK_NEAR (again.stemMix ("keys.flac").gain, 1.0, 1e-6);
    CHECK_SWITCHES (again.switches, { { 16.0, 2 }, { 32.5, 0 } });
    REQUIRE (again.lanes.size() == 2);
    CHECK (again.lanes[1].param == "reverb.on");
    CHECK_NEAR (again.lanes[0].points[1].value, 0.75, 1e-6);
    REQUIRE (again.volume.size() == 2);
    CHECK_NEAR (again.volume[0].beat, 8.0, 1e-9);
    CHECK_NEAR (again.volume[1].value, 1.0, 1e-6);
    CHECK (again.stemMix ("drums.flac").mute);
    CHECK_NEAR (again.stemMix ("drums.flac").gain, 0.25, 1e-6);
}

TEST_CASE ("SongData: bad values are dropped or brought into range")
{
    SongUserData data;
    REQUIRE (parseSongUserData (R"({
        "programChange": 900,
        "slots": [ {"tone":"a","fader":-2,"color":"red"}, "junk", {"tone":"c"}, {"tone":"d"}, {"tone":"e"}, {"tone":"f"} ],
        "guitars": { "fader": 99, "color": 7 },
        "switches": [ { "beat": 8, "slot": 9 }, { "beat": -4, "slot": 1 }, { "slot": 2 }, "junk", { "beat": 4, "slot": 2 } ],
        "automation": [
            { "slot": 7, "param": "gain", "points": [[0, 0.5]] },
            { "slot": 0, "param": "", "points": [[0, 0.5]] },
            { "slot": 0, "param": "gain", "points": [] },
            { "slot": 0, "param": "gain", "points": [[4, 7.0], [2, -1.0], ["x", 1], [1]] },
            { "slot": 0, "param": "gain", "points": [[0, 0.1]] }
        ],
        "stems": { "a.flac": { "gain": 99, "color": "#12345" }, "b.flac": "junk" }
    })", data));

    CHECK (data.programChange == 0);
    REQUIRE (data.slots.size() == 4);
    CHECK_NEAR (data.slots[0].fader, 0.0, 1e-6);
    CHECK (data.slots[1].tone.empty());
    CHECK (data.slots[0].colour == noColour);
    CHECK (data.guitarColour == noColour);
    CHECK (data.stemMix ("a.flac").colour == noColour);
    CHECK_SWITCHES (data.switches, { { 0.0, 1 }, { 4.0, 2 } });

    REQUIRE (data.lanes.size() == 1); // the first usable gain lane; the duplicate is ignored
    REQUIRE (data.lanes[0].points.size() == 2);
    CHECK_NEAR (data.lanes[0].points[0].beat, 2.0, 1e-9);
    CHECK_NEAR (data.lanes[0].points[0].value, 0.0, 1e-6);
    CHECK_NEAR (data.lanes[0].points[1].value, 1.0, 1e-6);

    CHECK_NEAR (data.stemMix ("a.flac").gain, 4.0, 1e-6);
    CHECK (data.stems.count ("b.flac") == 0);
}

TEST_CASE ("SongData: keys and parameters from a newer version survive a load and save")
{
    SongUserData data;
    REQUIRE (parseSongUserData (R"({ "format": 1, "slots": [], "lyrics": "la la la",
        "automation": [ { "slot": 0, "param": "tubeSag", "points": [[0, 0.3]] } ] })", data));
    REQUIRE (data.lanes.size() == 1);

    const std::string written = toJson (data);
    CHECK (written.find ("la la la") != std::string::npos);
    CHECK (written.find ("tubeSag") != std::string::npos);
}

TEST_CASE ("SongData: unusable documents are rejected")
{
    SongUserData data;
    data.programChange = 5;
    std::string error;
    CHECK (! parseSongUserData ("nope", data, &error));
    CHECK (! error.empty());
    CHECK (! parseSongUserData ("[]", data));
    CHECK (data.programChange == 5);
}

TEST_CASE ("SongData: a song's program change is the player's, or else the one it was imported with")
{
    Song song;
    SongUserData data;
    CHECK (programChangeOf (song, data) == 0);

    song.programChange = 9;
    CHECK (programChangeOf (song, data) == 9);

    data.programChange = 4;
    CHECK (programChangeOf (song, data) == 4);

    song.programChange = 0;
    CHECK (programChangeOf (song, data) == 4);
}

// --- Reading ------------------------------------------------------------------

TEST_CASE ("Automation: the live slot follows the switches")
{
    const std::vector<ToneSwitch> switches = { { 16.0, 1 }, { 32.0, 3 }, { 48.0, 0 } };
    CHECK (slotAt (switches, -1.0) == 0);
    CHECK (slotAt (switches, 0.0) == 0);
    CHECK (slotAt (switches, 15.99) == 0);
    CHECK (slotAt (switches, 16.0) == 1);
    CHECK (slotAt (switches, 40.0) == 3);
    CHECK (slotAt (switches, 1000.0) == 0);
    CHECK (slotAt ({}, 10.0) == 0);

    CHECK_NEAR (nextSwitchAfter (switches, -5.0), 16.0, 1e-9);
    CHECK_NEAR (nextSwitchAfter (switches, 16.0), 32.0, 1e-9);
    CHECK_NEAR (nextSwitchAfter (switches, 31.9), 32.0, 1e-9);
    CHECK (nextSwitchAfter (switches, 48.0) < 0.0);
    CHECK (nextSwitchAfter ({}, 0.0) < 0.0);
}

TEST_CASE ("Automation: the slots heard across a stretch are listed in the order they come")
{
    const std::vector<ToneSwitch> switches = { { 16.0, 1 }, { 18.0, 2 }, { 20.0, 1 }, { 32.0, 3 } };
    auto check = [&] (BeatRange range, std::vector<int> expected) { CHECK (slotsIn (switches, range) == expected); };

    check ({ 0.0, 16.0 }, { 0 });           // a switch on the end belongs to the next stretch
    check ({ 12.0, 20.0 }, { 0, 1, 2 });
    check ({ 16.0, 24.0 }, { 1, 2 });       // slot 1 comes back but is listed once
    check ({ 20.0, 32.0 }, { 1 });
    check ({ 24.0, 40.0 }, { 1, 3 });
    CHECK (slotsIn ({}, { 0.0, 4.0 }) == std::vector<int> { 0 });
}

TEST_CASE ("Automation: a lane glides between points and holds outside them")
{
    const std::vector<AutomationPoint> points = { { 8.0, 0.2f }, { 16.0, 0.6f }, { 24.0, 0.6f }, { 28.0, 0.0f } };

    CHECK_NEAR (valueAt (points, 0.0, 0.9f, false), 0.9, 1e-6);   // the tone's own value before the lane starts
    CHECK_NEAR (valueAt (points, 7.99, 0.9f, false), 0.9, 1e-6);
    CHECK_NEAR (valueAt (points, 8.0, 0.9f, false), 0.2, 1e-6);
    CHECK_NEAR (valueAt (points, 12.0, 0.9f, false), 0.4, 1e-6);
    CHECK_NEAR (valueAt (points, 16.0, 0.9f, false), 0.6, 1e-6);
    CHECK_NEAR (valueAt (points, 20.0, 0.9f, false), 0.6, 1e-6);
    CHECK_NEAR (valueAt (points, 26.0, 0.9f, false), 0.3, 1e-6);
    CHECK_NEAR (valueAt (points, 28.0, 0.9f, false), 0.0, 1e-6);
    CHECK_NEAR (valueAt (points, 500.0, 0.9f, false), 0.0, 1e-6);
    CHECK_NEAR (valueAt ({}, 10.0, 0.9f, false), 0.9, 1e-6);
}

TEST_CASE ("Automation: a switch-type lane steps")
{
    const std::vector<AutomationPoint> points = { { 8.0, 1.0f }, { 16.0, 0.0f } };
    CHECK_NEAR (valueAt (points, 4.0, 0.0f, true), 0.0, 1e-6);
    CHECK_NEAR (valueAt (points, 8.0, 0.0f, true), 1.0, 1e-6);
    CHECK_NEAR (valueAt (points, 15.99, 0.0f, true), 1.0, 1e-6);
    CHECK_NEAR (valueAt (points, 16.0, 0.0f, true), 0.0, 1e-6);
}

TEST_CASE ("Automation: two points on one beat make a jump")
{
    const std::vector<AutomationPoint> points = { { 0.0, 0.2f }, { 8.0, 0.2f }, { 8.0, 0.8f }, { 16.0, 0.8f } };
    CHECK_NEAR (valueAt (points, 7.999, 0.5f, false), 0.2, 1e-3);
    CHECK_NEAR (valueAt (points, 8.0, 0.5f, false), 0.8, 1e-6);
    CHECK_NEAR (valueAt (points, 8.001, 0.5f, false), 0.8, 1e-6);
}

// --- Editing -------------------------------------------------------------------

TEST_CASE ("Automation: beats snap to the nearest grid line")
{
    CHECK_NEAR (quantizeBeat (3.4, 1.0), 3.0, 1e-9);
    CHECK_NEAR (quantizeBeat (3.5, 1.0), 4.0, 1e-9);
    CHECK_NEAR (quantizeBeat (3.6, 1.0), 4.0, 1e-9);
    CHECK_NEAR (quantizeBeat (5.9, 4.0), 4.0, 1e-9);
    CHECK_NEAR (quantizeBeat (6.1, 4.0), 8.0, 1e-9);
    CHECK_NEAR (quantizeBeat (3.4, 0.25), 3.5, 1e-9);
    CHECK_NEAR (quantizeBeat (3.37, 0.0), 3.37, 1e-9);
    CHECK_NEAR (quantizeBeat (3.37, -1.0), 3.37, 1e-9);
}

TEST_CASE ("Automation: tidying switches sorts them and drops the ones that change nothing")
{
    std::vector<ToneSwitch> switches = { { 32.0, 1 }, { 8.0, 1 }, { 16.0, 1 }, { 0.0, 0 }, { 24.0, 2 }, { 24.0, 0 }, { 40.0, 1 } };
    tidy (switches);
    // 0->0 at the start says nothing; 16 repeats slot 1; of the two on beat 24 the later (slot 0) wins.
    CHECK_SWITCHES (switches, { { 8.0, 1 }, { 24.0, 0 }, { 32.0, 1 } });
}

TEST_CASE ("Automation: tidying points sorts them and keeps a jump as two points")
{
    std::vector<AutomationPoint> points = { { 8.0, 0.1f }, { 4.0, 0.5f }, { 8.0, 0.2f }, { 8.0, 0.9f }, { 2.0, 3.0f }, { 12.0, 0.3f }, { 12.0, 0.3f } };
    tidy (points);
    REQUIRE (points.size() == 5);
    CHECK_NEAR (points[0].beat, 2.0, 1e-9);
    CHECK_NEAR (points[0].value, 1.0, 1e-6);
    CHECK_NEAR (points[2].beat, 8.0, 1e-9);
    CHECK_NEAR (points[2].value, 0.1, 1e-6);
    CHECK_NEAR (points[3].beat, 8.0, 1e-9);
    CHECK_NEAR (points[3].value, 0.9, 1e-6);
    CHECK_NEAR (points[4].beat, 12.0, 1e-9); // two equal points on one beat are one
}

TEST_CASE ("Automation: a switch pass replaces its stretch and leaves the rest of the song alone")
{
    const std::vector<ToneSwitch> existing = { { 8.0, 1 }, { 20.0, 2 }, { 28.0, 3 }, { 40.0, 0 }, { 64.0, 1 } };

    // Record from beat 16 to 48 starting on slot 1, switching to 0 at 24 and 1 at 32.
    const auto result = commitSwitchPass (existing, { 16.0, 48.0 }, 1, { { 24.0, 0 }, { 32.0, 1 } });

    // Before 16 untouched; 20 and 28 and 40 replaced by the pass; at 48 the song
    // returns to what it was doing there (slot 0 since beat 40); 64 untouched.
    CHECK_SWITCHES (result, { { 8.0, 1 }, { 24.0, 0 }, { 32.0, 1 }, { 48.0, 0 }, { 64.0, 1 } });

    // The rest of the song is exactly as it was.
    for (double beat : { 0.0, 8.0, 15.9, 48.0, 60.0, 64.0, 100.0 })
        CHECK (slotAt (result, beat) == slotAt (existing, beat));
}

TEST_CASE ("Automation: a pass that plays through without switching wipes its stretch")
{
    const std::vector<ToneSwitch> existing = { { 8.0, 1 }, { 20.0, 2 }, { 40.0, 3 } };
    const auto result = commitSwitchPass (existing, { 16.0, 32.0 }, 1, {});
    CHECK_SWITCHES (result, { { 8.0, 1 }, { 32.0, 2 }, { 40.0, 3 } });
}

TEST_CASE ("Automation: the slot live at the start of a pass is written at its start")
{
    // The song says slot 0 at beat 16, but the player had switched to slot 2 by hand before recording.
    const auto result = commitSwitchPass ({}, { 16.0, 32.0 }, 2, { { 24.0, 1 } });
    CHECK_SWITCHES (result, { { 16.0, 2 }, { 24.0, 1 }, { 32.0, 0 } });
}

TEST_CASE ("Automation: a first pass on an empty song")
{
    const auto result = commitSwitchPass ({}, { 0.0, 64.0 }, 0, { { 16.0, 1 }, { 32.0, 0 }, { 48.0, 2 } });
    CHECK_SWITCHES (result, { { 16.0, 1 }, { 32.0, 0 }, { 48.0, 2 }, { 64.0, 0 } });
}

TEST_CASE ("Automation: a switch that snaps past the end of the pass is kept")
{
    const std::vector<ToneSwitch> existing = { { 40.0, 3 } };
    // Stopped at 31.8 having tapped slot 1 at 31.7, which snapped to 32.
    const auto result = commitSwitchPass (existing, { 16.0, 31.8 }, 0, { { 32.0, 1 } });
    CHECK_SWITCHES (result, { { 32.0, 1 }, { 40.0, 3 } });
}

TEST_CASE ("Automation: a stretch given to one slot plays it throughout and the song carries on after it")
{
    const std::vector<ToneSwitch> existing = { { 8.0, 1 }, { 20.0, 2 }, { 28.0, 3 }, { 40.0, 0 } };
    const auto result = giveStretchTo (existing, { 16.0, 32.0 }, 2);
    CHECK_SWITCHES (result, { { 8.0, 1 }, { 16.0, 2 }, { 32.0, 3 }, { 40.0, 0 } });

    // On a song with no switches, a stretch on another slot returns to the first slot after it.
    CHECK_SWITCHES (giveStretchTo ({}, { 16.0, 32.0 }, 1), { { 16.0, 1 }, { 32.0, 0 } });

    // Giving a stretch the slot it already has changes nothing; an empty stretch is ignored.
    CHECK_SWITCHES (giveStretchTo (existing, { 20.0, 28.0 }, 2), existing);
    CHECK_SWITCHES (giveStretchTo (existing, { 16.0, 16.0 }, 3), existing);
}

TEST_CASE ("Slots: swapping two slots takes their tones, levels, automation and switches along")
{
    SongUserData data;
    data.slots = { { "clean", 0.5f }, { "lead", 1.5f, 0x2f6fe6 } };
    data.switches = { { 16.0, 1 }, { 32.0, 0 } };
    data.lanes = { { 1, "delay.mix", { { 16.0, 0.3f } } } };

    swapSlots (data, 0, 1);
    REQUIRE (data.slots.size() == 2);
    CHECK (data.slots[0].tone == "lead");
    CHECK_NEAR (data.slots[0].fader, 1.5, 1e-6);
    CHECK (data.slots[0].colour == 0x2f6fe6);
    CHECK (data.slots[1].tone == "clean");
    CHECK (data.lanes[0].slot == 0);

    // The song plays the same tones at the same beats, the opening included.
    CHECK_SWITCHES (data.switches, { { 0.0, 1 }, { 16.0, 0 }, { 32.0, 1 } });
    for (double beat : { 0.0, 8.0, 16.0, 31.0, 40.0 })
        CHECK (data.slots[(size_t) slotAt (data.switches, beat)].tone == (beat >= 16.0 && beat < 32.0 ? "lead" : "clean"));
}

TEST_CASE ("Slots: swapping with an empty slot moves a tone there")
{
    SongUserData data;
    data.slots = { { "clean" }, { "lead" } };
    data.switches = { { 8.0, 1 } };

    swapSlots (data, 1, 3);
    REQUIRE (data.slots.size() == 4);
    CHECK (data.slots[1].tone.empty());
    CHECK (data.slots[3].tone == "lead");
    CHECK_SWITCHES (data.switches, { { 8.0, 3 } });

    // Moving the last tone back drops the empty slots after it.
    swapSlots (data, 3, 1);
    CHECK (data.slots.size() == 2);
    swapSlots (data, 1, 1);
    swapSlots (data, 1, 9);
    CHECK (data.slots.size() == 2);
}

TEST_CASE ("Slots: a copied slot gets its own tone with the original's level and automation")
{
    SongUserData data;
    data.slots = { { "clean", 0.5f, 0xe0352b }, { "lead" }, { "crunch" } };
    data.switches = { { 8.0, 2 } };
    data.lanes = { { 0, "delay.mix", { { 0.0, 0.3f } } }, { 2, "amp.gain", { { 0.0, 0.9f } } } };

    copySlot (data, 0, 2, "clean-copy");
    REQUIRE (data.slots.size() == 3);
    CHECK (data.slots[0].tone == "clean");
    CHECK (data.slots[2].tone == "clean-copy");
    CHECK_NEAR (data.slots[2].fader, 0.5, 1e-6);
    CHECK (data.slots[2].colour == 0xe0352b);
    CHECK_SWITCHES (data.switches, { { 8.0, 2 } });
    REQUIRE (data.lanes.size() == 2);
    CHECK (data.findLane (2, "delay.mix") != nullptr);
    CHECK (data.findLane (2, "amp.gain") == nullptr);   // the replaced tone's automation went with it
    CHECK (data.findLane (0, "delay.mix") != nullptr);

    copySlot (data, 0, 3, "clean-again");
    CHECK (data.slots.size() == 4);
    copySlot (data, 3, 3, "x");
    copySlot (data, 5, 1, "x");
    CHECK (data.slots[1].tone == "lead");
}

TEST_CASE ("Switches: a stretch can be left with no tone, and the song carries on after it")
{
    std::vector<ToneSwitch> switches = { { 8.0, 1 }, { 24.0, 0 } };
    switches = giveStretchTo (switches, { 12.0, 20.0 }, silentSlot);
    CHECK_SWITCHES (switches, { { 8.0, 1 }, { 12.0, silentSlot }, { 20.0, 1 }, { 24.0, 0 } });
    CHECK (slotAt (switches, 16.0) == silentSlot);
    CHECK (slotAt (switches, 20.0) == 1);
    CHECK (slotsIn (switches, { 10.0, 22.0 }) == std::vector<int> ({ 1, silentSlot }));

    // A silence is kept by tidying and through user.json; a slot that is neither a tone's nor silence is not.
    auto withStray = switches;
    withStray.push_back ({ 30.0, 7 });
    tidy (withStray);
    CHECK_SWITCHES (withStray, { { 8.0, 1 }, { 12.0, silentSlot }, { 20.0, 1 }, { 24.0, 0 } });
    SongUserData data, again;
    data.slots = { { "clean" }, { "lead" } };
    data.switches = switches;
    REQUIRE (parseSongUserData (toJson (data), again));
    CHECK_SWITCHES (again.switches, { { 8.0, 1 }, { 12.0, silentSlot }, { 20.0, 1 }, { 24.0, 0 } });

    // Given back to a tone, the silence is gone.
    CHECK_SWITCHES (giveStretchTo (switches, { 12.0, 20.0 }, 1), { { 8.0, 1 }, { 24.0, 0 } });
}

TEST_CASE ("Slots: a tone taken out of a song leaves its bars silent and the other tones as they were")
{
    SongUserData data;
    data.slots = { { "clean", 0.5f }, { "lead", 1.5f, 0x2f6fe6 }, { "crunch" } };
    data.switches = { { 16.0, 1 }, { 32.0, 2 }, { 48.0, 1 } };
    data.lanes = { { 1, "delay.mix", { { 16.0, 0.3f } } }, { 2, "amp.gain", { { 32.0, 0.6f } } } };

    clearSlot (data, 1);
    REQUIRE (data.slots.size() == 3);
    CHECK (data.slots[1].tone.empty());
    CHECK_NEAR (data.slots[1].fader, 1.0, 1e-6);
    CHECK (data.slots[1].colour == noColour);
    CHECK (data.slots[0].tone == "clean");
    CHECK (data.slots[2].tone == "crunch");
    REQUIRE (data.lanes.size() == 1);
    CHECK (data.lanes[0].slot == 2);
    CHECK_SWITCHES (data.switches, { { 16.0, silentSlot }, { 32.0, 2 }, { 48.0, silentSlot } });
}

TEST_CASE ("Slots: taking out the first tone silences the song's opening, and taking out the last drops the empty slots")
{
    SongUserData data;
    data.slots = { { "clean" }, { "lead" } };
    data.switches = { { 8.0, 1 } };

    clearSlot (data, 0);
    CHECK (data.slots.size() == 2);
    CHECK_SWITCHES (data.switches, { { 0.0, silentSlot }, { 8.0, 1 } });
    CHECK (slotAt (data.switches, 4.0) == silentSlot);

    clearSlot (data, 1);
    CHECK (data.slots.empty());
    CHECK_SWITCHES (data.switches, { { 0.0, silentSlot } });

    // A slot with nothing in it, or that is not one, is left alone.
    SongUserData other;
    other.slots = { { "clean" } };
    for (int slot : { 2, -1, 9 })
        clearSlot (other, slot);
    CHECK (other.slots.size() == 1);
}

TEST_CASE ("Volume: a pedal position's gain is silent at the heel, unity at the toe and -12 dB halfway")
{
    CHECK_NEAR (volumeGain (0.0f), 0.0, 1e-9);
    CHECK_NEAR (volumeGain (1.0f), 1.0, 1e-9);
    CHECK_NEAR (20.0 * std::log10 (volumeGain (0.5f)), -12.04, 0.01);
    CHECK_NEAR (volumeGain (-1.0f), 0.0, 1e-9);
    CHECK_NEAR (volumeGain (2.0f), 1.0, 1e-9);
}

TEST_CASE ("Volume: a fade in rises across its stretch, with the song as it was on either side")
{
    const auto lane = fadeStretch ({}, { 8.0, 16.0 }, 0.0f, 1.0f);
    std::printf ("    %s\n", describe (lane).c_str());
    CHECK_NEAR (valueAt (lane, 7.99, fullVolume, false), 1.0, 1e-6);
    CHECK_NEAR (valueAt (lane, 8.0, fullVolume, false), 0.0, 1e-6);
    CHECK_NEAR (valueAt (lane, 10.0, fullVolume, false), 0.25, 1e-6);
    CHECK_NEAR (valueAt (lane, 15.999, fullVolume, false), 1.0, 1e-3);
    CHECK_NEAR (valueAt (lane, 40.0, fullVolume, false), 1.0, 1e-6);
    CHECK (lane.size() == 2);
    CHECK (fadesAcross (lane, { 8.0, 16.0 }, 0.0f, 1.0f));
    CHECK (! fadesAcross (lane, { 8.0, 16.0 }, 1.0f, 0.0f));
    CHECK (! fadesAcross (lane, { 8.0, 12.0 }, 0.0f, 1.0f));
    CHECK (! fadesAcross (lane, { 4.0, 16.0 }, 0.0f, 1.0f));
}

TEST_CASE ("Volume: a fade out falls across its stretch, and the guitar is back at full after it")
{
    const auto lane = fadeStretch ({}, { 8.0, 16.0 }, 1.0f, 0.0f);
    std::printf ("    %s\n", describe (lane).c_str());
    CHECK_NEAR (valueAt (lane, 4.0, fullVolume, false), 1.0, 1e-6);
    CHECK_NEAR (valueAt (lane, 12.0, fullVolume, false), 0.5, 1e-6);
    CHECK_NEAR (valueAt (lane, 15.999, fullVolume, false), 0.0, 1e-3);
    CHECK_NEAR (valueAt (lane, 16.0, fullVolume, false), 1.0, 1e-6);
    CHECK (fadesAcross (lane, { 8.0, 16.0 }, 1.0f, 0.0f));
}

TEST_CASE ("Volume: fading one stretch leaves the fades of others as they were")
{
    auto lane = fadeStretch ({}, { 0.0, 16.0 }, 0.0f, 1.0f);
    lane = fadeStretch (lane, { 48.0, 64.0 }, 1.0f, 0.0f);
    lane = fadeStretch (lane, { 24.0, 32.0 }, 1.0f, 0.0f);
    std::printf ("    %s\n", describe (lane).c_str());

    CHECK (fadesAcross (lane, { 0.0, 16.0 }, 0.0f, 1.0f));
    CHECK (fadesAcross (lane, { 24.0, 32.0 }, 1.0f, 0.0f));
    CHECK (fadesAcross (lane, { 48.0, 64.0 }, 1.0f, 0.0f));
    for (double b : { 16.0, 20.0, 23.99, 32.0, 40.0, 47.99, 64.0, 80.0 })
        CHECK_NEAR (valueAt (lane, b, fullVolume, false), 1.0, 1e-3);   // full between them, with no glide
}

TEST_CASE ("Volume: a fade drawn over a longer one cuts into it, and the rest of the longer one carries on")
{
    auto lane = fadeStretch ({}, { 0.0, 32.0 }, 1.0f, 0.0f);
    lane = fadeStretch (lane, { 8.0, 16.0 }, 0.0f, 1.0f);
    std::printf ("    %s\n", describe (lane).c_str());

    CHECK_NEAR (valueAt (lane, 4.0, fullVolume, false), 0.875, 1e-6);   // the long fade, as it was
    CHECK_NEAR (valueAt (lane, 8.0, fullVolume, false), 0.0, 1e-6);
    CHECK_NEAR (valueAt (lane, 12.0, fullVolume, false), 0.5, 1e-6);
    CHECK_NEAR (valueAt (lane, 16.0, fullVolume, false), 0.5, 1e-6);    // and on from where it had got to
    CHECK_NEAR (valueAt (lane, 24.0, fullVolume, false), 0.25, 1e-6);
    CHECK_NEAR (valueAt (lane, 40.0, fullVolume, false), 1.0, 1e-6);
}

TEST_CASE ("Volume: a stretch put back to full takes its fade off, and the last fade gone leaves no lane")
{
    auto lane = fadeStretch ({}, { 8.0, 16.0 }, 0.0f, 1.0f);
    lane = fadeStretch (lane, { 32.0, 48.0 }, 1.0f, 0.0f);
    lane = fadeStretch (lane, { 8.0, 16.0 }, 1.0f, 1.0f);
    CHECK (fadesAcross (lane, { 8.0, 16.0 }, 1.0f, 1.0f));
    CHECK (fadesAcross (lane, { 32.0, 48.0 }, 1.0f, 0.0f));

    lane = fadeStretch (lane, { 32.0, 48.0 }, 1.0f, 1.0f);
    CHECK (lane.empty());
    CHECK (fadesAcross (lane, { 0.0, 64.0 }, 1.0f, 1.0f));
}

TEST_CASE ("Volume: fading a stretch the same way twice changes nothing, and an empty stretch is no fade")
{
    auto lane = fadeStretch ({}, { 4.0, 12.0 }, 1.0f, 0.0f);
    lane = fadeStretch (lane, { 12.0, 20.0 }, 0.0f, 1.0f);
    const auto again = fadeStretch (lane, { 12.0, 20.0 }, 0.0f, 1.0f);
    REQUIRE (again.size() == lane.size());
    for (size_t i = 0; i < lane.size(); ++i)
    {
        CHECK_NEAR (again[i].beat, lane[i].beat, 1e-9);
        CHECK_NEAR (again[i].value, lane[i].value, 1e-6);
    }

    CHECK (fadeStretch (lane, { 8.0, 8.0 }, 0.0f, 1.0f).size() == lane.size());
    CHECK (! fadesAcross (lane, { 8.0, 8.0 }, 1.0f, 1.0f));
}

TEST_CASE ("Automation: switches performed before the start of the pass land on its start")
{
    const auto result = commitSwitchPass ({}, { 16.0, 32.0 }, 0, { { 15.0, 2 } });
    CHECK_SWITCHES (result, { { 16.0, 2 }, { 32.0, 0 } });
}

TEST_CASE ("Automation: a lane pass replaces its stretch and returns to the old value after it")
{
    const std::vector<AutomationPoint> existing = { { 0.0, 0.2f }, { 64.0, 0.2f }, { 64.0, 0.9f }, { 96.0, 0.9f } };

    // Touch the control at beat 16, ride it up to 0.7 by beat 24, stop at 32.
    const auto result = commitLanePass (existing, { 16.0, 32.0 }, { { 16.0, 0.5f }, { 24.0, 0.7f } }, 0.5f, false);

    std::printf ("    %s\n", describe (result).c_str());
    CHECK_NEAR (valueAt (result, 8.0, 0.5f, false), 0.2, 1e-6);     // untouched before
    CHECK_NEAR (valueAt (result, 15.99, 0.5f, false), 0.2, 1e-3);   // no glide into the pass
    CHECK_NEAR (valueAt (result, 16.0, 0.5f, false), 0.5, 1e-6);
    CHECK_NEAR (valueAt (result, 20.0, 0.5f, false), 0.6, 1e-6);
    CHECK_NEAR (valueAt (result, 24.0, 0.5f, false), 0.7, 1e-6);
    CHECK_NEAR (valueAt (result, 30.0, 0.5f, false), 0.7, 1e-6);    // held to the end of the pass
    CHECK_NEAR (valueAt (result, 32.0, 0.5f, false), 0.2, 1e-6);    // then back to what it was
    CHECK_NEAR (valueAt (result, 50.0, 0.5f, false), 0.2, 1e-6);
    CHECK_NEAR (valueAt (result, 64.0, 0.5f, false), 0.9, 1e-6);    // later automation untouched
    CHECK_NEAR (valueAt (result, 96.0, 0.5f, false), 0.9, 1e-6);
}

TEST_CASE ("Automation: the first pass on a control starts a lane and leaves the song before it on the tone's value")
{
    const auto result = commitLanePass ({}, { 16.0, 32.0 }, { { 16.0, 0.8f }, { 20.0, 0.9f } }, 0.5f, false);
    REQUIRE (! result.empty());
    CHECK_NEAR (result.front().beat, 16.0, 1e-9);

    // A different base shows that nothing is written before the pass.
    CHECK_NEAR (valueAt (result, 8.0, 0.33f, false), 0.33, 1e-6);
    CHECK_NEAR (valueAt (result, 18.0, 0.33f, false), 0.85, 1e-6);
    CHECK_NEAR (valueAt (result, 32.0, 0.33f, false), 0.5, 1e-6);   // back to the tone's value as it was when recorded
}

TEST_CASE ("Automation: a pass in which the control was not moved changes nothing")
{
    const std::vector<AutomationPoint> existing = { { 0.0, 0.2f }, { 64.0, 0.9f } };
    const auto result = commitLanePass (existing, { 16.0, 32.0 }, {}, 0.5f, false);
    REQUIRE (result.size() == existing.size());
    CHECK_NEAR (result[1].value, 0.9, 1e-6);
}

TEST_CASE ("Automation: a switch-type lane pass steps on and back off")
{
    // Delay off in the tone; switch it on at beat 16, record until 32.
    const auto result = commitLanePass ({}, { 16.0, 32.0 }, { { 16.0, 1.0f } }, 0.0f, true);
    CHECK_NEAR (valueAt (result, 8.0, 0.0f, true), 0.0, 1e-6);
    CHECK_NEAR (valueAt (result, 16.0, 0.0f, true), 1.0, 1e-6);
    CHECK_NEAR (valueAt (result, 31.9, 0.0f, true), 1.0, 1e-6);
    CHECK_NEAR (valueAt (result, 32.0, 0.0f, true), 0.0, 1e-6);
}

// --- Recorder ------------------------------------------------------------------

TEST_CASE ("Recorder: tone switches snap to the grid and are merged when the pass ends")
{
    SongUserData data;
    AutomationRecorder recorder;
    recorder.setGrid (1.0);
    CHECK (! recorder.isRecording());

    recorder.start (0.0, 0);
    CHECK (recorder.isRecording());
    play (recorder, 0.0, 15.5);
    recorder.switchedTo (1, 15.8);    // a little early
    play (recorder, 16.0, 32.0);
    recorder.switchedTo (2, 32.3);    // a little late
    play (recorder, 32.5, 33.0);
    CHECK (! recorder.tick (33.0, false));  // stopped

    CHECK (recorder.finish (data, baseHalf));
    CHECK (! recorder.isRecording());
    CHECK_SWITCHES (data.switches, { { 16.0, 1 }, { 32.0, 2 }, { 33.0, 0 } });
}

TEST_CASE ("Recorder: with the grid off switches stay where they were played")
{
    SongUserData data;
    AutomationRecorder recorder;
    recorder.setGrid (0.0);
    recorder.start (0.0, 0);
    play (recorder, 0.0, 15.5);
    recorder.switchedTo (1, 15.8);
    play (recorder, 16.0, 17.0);
    recorder.tick (17.0, false);
    recorder.finish (data, baseHalf);
    REQUIRE (data.switches.size() == 2);
    CHECK_NEAR (data.switches[0].beat, 15.8, 1e-9);
    CHECK_NEAR (data.switches[1].beat, 17.0, 1e-9);
}

TEST_CASE ("Recorder: a bar grid puts switches on bar lines")
{
    SongUserData data;
    AutomationRecorder recorder;
    recorder.setGrid (4.0);
    CHECK_NEAR (recorder.getGrid(), 4.0, 1e-9);
    recorder.start (0.0, 0);
    play (recorder, 0.0, 14.5);
    recorder.switchedTo (3, 14.5);
    play (recorder, 15.0, 19.0);
    recorder.tick (19.0, false);
    recorder.finish (data, baseHalf);
    CHECK_SWITCHES (data.switches, { { 16.0, 3 }, { 19.0, 0 } });
}

TEST_CASE ("Recorder: the pass ends when playback jumps")
{
    AutomationRecorder recorder;
    recorder.start (8.0, 0);
    CHECK (recorder.tick (8.5, true));
    CHECK (recorder.tick (9.0, true));
    CHECK (! recorder.tick (4.0, true));    // a loop came round

    recorder.start (8.0, 0);
    CHECK (recorder.tick (8.5, true));
    CHECK (! recorder.tick (40.0, true));   // a seek landed
}

TEST_CASE ("Recorder: a pass only overwrites the stretch it covered")
{
    SongUserData data;
    data.switches = { { 8.0, 1 }, { 40.0, 2 }, { 80.0, 3 } };

    AutomationRecorder recorder;
    recorder.setGrid (1.0);
    recorder.start (32.0, slotAt (data.switches, 32.0));
    recorder.tick (33.0, true);
    recorder.switchedTo (0, 36.0);
    for (double beat = 34.0; beat <= 48.0; beat += 1.0)
        recorder.tick (beat, true);
    recorder.tick (48.0, false);
    CHECK (recorder.finish (data, baseHalf));

    CHECK_SWITCHES (data.switches, { { 8.0, 1 }, { 36.0, 0 }, { 48.0, 2 }, { 80.0, 3 } });
}

TEST_CASE ("Recorder: only controls that were touched are written")
{
    SongUserData data;
    data.lanes.push_back ({ 0, "amp.gain", { { 0.0, 0.3f }, { 64.0, 0.3f } } });

    AutomationRecorder recorder;
    recorder.start (0.0, 0);
    recorder.tick (1.0, true);
    CHECK (! recorder.isTouched (1, "volume.level"));

    recorder.paramMoved (1, "volume.level", 0.6f, 16.0);
    CHECK (recorder.isTouched (1, "volume.level"));
    CHECK (! recorder.isTouched (0, "volume.level"));
    CHECK (! recorder.isTouched (1, "amp.gain"));
    for (double beat = 2.0; beat <= 20.0; beat += 1.0)
        recorder.tick (beat, true);
    recorder.paramMoved (1, "volume.level", 0.8f, 20.0);
    for (double beat = 21.0; beat <= 32.0; beat += 1.0)
        recorder.tick (beat, true);
    recorder.tick (32.0, false);
    CHECK (recorder.finish (data, baseHalf));

    REQUIRE (data.lanes.size() == 2);
    const AutomationLane* gain = data.findLane (0, "amp.gain");
    REQUIRE (gain != nullptr);
    CHECK (gain->points.size() == 2);   // left alone

    const AutomationLane* volume = data.findLane (1, "volume.level");
    REQUIRE (volume != nullptr);
    CHECK_NEAR (valueAt (volume->points, 8.0, 0.5f, false), 0.5, 1e-6);    // before the touch: the tone's value
    CHECK_NEAR (valueAt (volume->points, 16.0, 0.5f, false), 0.6, 1e-6);
    CHECK_NEAR (valueAt (volume->points, 18.0, 0.5f, false), 0.7, 1e-6);
    CHECK_NEAR (valueAt (volume->points, 25.0, 0.5f, false), 0.8, 1e-6);
    CHECK_NEAR (valueAt (volume->points, 32.0, 0.5f, false), 0.5, 1e-6);   // back to the tone's value after the pass
}

TEST_CASE ("Recorder: a flurry of moves in one instant is one point")
{
    SongUserData data;
    AutomationRecorder recorder;
    recorder.start (0.0, 0);
    play (recorder, 0.0, 4.0);
    for (int i = 0; i < 50; ++i)
        recorder.paramMoved (0, "amp.gain", 0.2f + 0.01f * (float) i, 4.0 + 0.0001 * i);
    play (recorder, 4.5, 6.0);
    recorder.tick (6.0, false);
    recorder.finish (data, baseHalf);

    const AutomationLane* lane = data.findLane (0, "amp.gain");
    REQUIRE (lane != nullptr);
    CHECK (lane->points.size() <= 3);
    CHECK_NEAR (valueAt (lane->points, 4.5, 0.5f, false), 0.69, 1e-3);   // the last of the flurry
}

TEST_CASE ("Recorder: things that are not controls of a tone are not recorded")
{
    SongUserData data;
    AutomationRecorder recorder;
    recorder.start (0.0, 0);
    recorder.tick (1.0, true);
    recorder.paramMoved (0, "inputTrim", 0.9f, 2.0);
    recorder.paramMoved (0, "", 0.9f, 2.0);
    recorder.paramMoved (7, "amp.gain", 0.9f, 2.0);
    recorder.switchedTo (9, 2.0);
    recorder.switchedTo (-1, 2.0);
    recorder.tick (4.0, true);
    recorder.tick (4.0, false);
    recorder.finish (data, baseHalf);

    CHECK (data.lanes.empty());
    CHECK (data.switches.empty());
}

TEST_CASE ("Recorder: nothing is recorded outside a pass, and a cancelled pass leaves no trace")
{
    SongUserData data;
    data.switches = { { 8.0, 1 } };
    AutomationRecorder recorder;

    recorder.switchedTo (2, 4.0);
    recorder.paramMoved (0, "amp.gain", 0.9f, 4.0);
    CHECK (! recorder.tick (5.0, true));
    CHECK (! recorder.finish (data, baseHalf));
    CHECK_SWITCHES (data.switches, { { 8.0, 1 } });

    recorder.start (0.0, 0);
    recorder.tick (1.0, true);
    recorder.switchedTo (3, 4.0);
    recorder.paramMoved (0, "amp.gain", 0.9f, 4.0);
    recorder.cancel();
    CHECK (! recorder.isRecording());
    CHECK (! recorder.finish (data, baseHalf));
    CHECK_SWITCHES (data.switches, { { 8.0, 1 } });
    CHECK (data.lanes.empty());
}

TEST_CASE ("Recorder: a pass over a stretch that already matches reports no change")
{
    SongUserData data;
    AutomationRecorder recorder;
    recorder.start (0.0, 0);
    recorder.tick (1.0, true);
    recorder.tick (2.0, true);
    recorder.tick (2.0, false);
    CHECK (! recorder.finish (data, baseHalf));
    CHECK (data.switches.empty());
}

TEST_CASE ("SongData: automation recorded before tones became chains is converted")
{
    SongUserData data;
    REQUIRE (parseSongUserData (R"({ "automation": [
        { "slot": 0, "param": "delayMix", "points": [[8, 0.4]] },
        { "slot": 1, "param": "reverbOn", "points": [[8, 1]] },
        { "slot": 2, "param": "volume", "points": [[8, 0.7]] },
        { "slot": 0, "param": "delay-2.mix", "points": [[8, 0.1]] },
        { "slot": 0, "param": "somethingElse", "points": [[8, 0.1]] } ] })", data));

    CHECK (data.findLane (0, "delay.mix") != nullptr);
    CHECK (data.findLane (1, "reverb.on") != nullptr);
    CHECK (data.findLane (2, "volume.level") != nullptr);
    CHECK (data.findLane (0, "delay-2.mix") != nullptr);        // already a key: left as it is
    CHECK (data.findLane (0, "somethingElse") != nullptr);      // unknown: kept, for whoever does know it
    CHECK (data.findLane (0, "delayMix") == nullptr);

    const std::string written = toJson (data);
    CHECK (written.find ("delay.mix") != std::string::npos);
    CHECK (written.find ("delayMix") == std::string::npos);
}
