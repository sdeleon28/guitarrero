#include "TestFramework.h"
#include "TestHelpers.h"

#include <cmath>

#include "guitarrero/MidiRemote.h"

using namespace guitarrero;
using namespace helpers;

namespace
{
    constexpr double sr = 48000.0;
    constexpr int blockSize = 128;

    /// A clean tone whose mod control is its volume.
    Tone modTone()
    {
        Tone tone = defaultTone ("clean-glass");
        tone.id = "clean";
        tone.chain.push_back (makeBlock (*findBlockType ("volume"), tone));
        tone.mod = { "volume.level", 0.2f, 0.8f };
        return tone;
    }

    std::shared_ptr<const PreparedSong> songCalled (const std::string& id, const Tone& tone)
    {
        Song song;
        song.id = id;
        song.bpm = 120.0;
        song.lengthBeats = 64.0;
        song.sections.push_back ({ "All", 0.0, 0x808080 });
        SongUserData data;
        data.slots.push_back ({ tone.id, 1.0f });
        return prepareSong (song, data, [&tone] (const std::string& wanted) { return wanted == tone.id ? &tone : nullptr; },
                            freshChains (resources(), sr));
    }

    /// Three songs, the second with a number of its own: 7.
    std::shared_ptr<MidiRemote::LaunchList> threeSongs (const Tone& tone)
    {
        auto list = std::make_shared<MidiRemote::LaunchList>();
        for (const char* id : { "one", "two", "three" })
            list->songs.push_back (songCalled (id, tone));
        list->programs = { 0, 7, 0 };
        list->bpms = { 120.0, 120.0, 120.0 };
        return list;
    }

    void runBlock (Session& session)
    {
        std::vector<float> in ((size_t) blockSize, 0.0f), l ((size_t) blockSize), r ((size_t) blockSize);
        session.process (in.data(), l.data(), r.data(), blockSize);
    }
}

TEST_CASE ("MidiRemote: a note launches its song, counting in for the launch delay")
{
    Session session;
    session.prepare (sr, blockSize);
    MidiRemote remote (session);
    const Tone tone = modTone();
    remote.setLaunchList (threeSongs (tone));
    remote.setLaunchDelayMs (500.0);       // a beat at 120 bpm

    CHECK (remote.launch (16, 7) == 1);
    CHECK (remote.lastLaunchBeat() == -1.0);
    REQUIRE (session.song() != nullptr);
    CHECK (session.song()->id == "two");
    runBlock (session);
    CHECK (session.transport().isPlaying());
    CHECK (std::abs (session.transport().position() - (-1.0 + blockSize / sr * 2.0)) < 1.0e-6);

    // A song without a program of its own answers to its place; one claimed elsewhere answers to nothing.
    CHECK (remote.launch (16, 3) == 2);
    CHECK (session.song()->id == "three");
    CHECK (remote.launch (16, 2) == -1);
    CHECK (remote.launch (16, 0) == -1);      // 0 launches nothing, and stops nothing either
    CHECK (session.song()->id == "three");
    CHECK (remote.lastNote() == 0);
}

TEST_CASE ("MidiRemote: only the channels listened to launch songs, and without a list nothing does")
{
    Session session;
    session.prepare (sr, blockSize);
    MidiRemote remote (session);
    CHECK (remote.launch (16, 1) == -1);
    CHECK (remote.lastNote() == 1);

    const Tone tone = modTone();
    remote.setLaunchList (threeSongs (tone));
    CHECK (remote.channels() == (1u << 15));    // channel 16 by default
    remote.setChannels (1u << 9);       // channel 10
    CHECK (remote.launch (16, 1) == -1);
    CHECK (session.song() == nullptr);
    CHECK (remote.launch (10, 1) == 0);
    CHECK (remote.lastChannel() == 10);
}

TEST_CASE ("MidiRemote: each song of the list is told which note launches it")
{
    Session session;
    MidiRemote remote (session);
    CHECK (remote.programFor (0) == 0);

    const Tone tone = modTone();
    auto list = threeSongs (tone);
    list->programs = { 0, 1, 0 };       // the second song claims program 1
    remote.setLaunchList (list);
    CHECK (remote.programFor (0) == 0);
    CHECK (remote.programFor (1) == 1);
    CHECK (remote.programFor (2) == 3);
    CHECK (remote.programFor (3) == 0);

    remote.setLaunchDelayMs (99999.0);
    CHECK (remote.launchDelayMs() == 10000.0);
}

TEST_CASE ("MidiRemote: the expression pedal moves the live tone's mod control over its range")
{
    Session session;
    session.prepare (sr, blockSize);
    MidiRemote remote (session);
    const Tone tone = modTone();
    const auto song = songCalled ("one", tone);
    session.loadSong (song);
    const auto chain = song->chains[0];
    REQUIRE (chain != nullptr);

    MidiRemote::ModTargets targets;
    targets[0] = MidiRemote::targetFor (&tone, chain);
    remote.setModTargets (targets);
    CHECK (remote.mod (0).available);
    CHECK (remote.mod (0).name == "Volume Level");
    CHECK (! remote.mod (1).available);

    remote.controller (11, 127);
    CHECK (std::abs (chain->get ("volume.level") - 0.8f) < 1.0e-6f);
    CHECK (std::abs (remote.mod (0).position - 1.0f) < 1.0e-6f);
    remote.controller (11, 0);
    CHECK (std::abs (chain->get ("volume.level") - 0.2f) < 1.0e-6f);

    // Another controller is only noted.
    remote.controller (1, 127);
    CHECK (std::abs (chain->get ("volume.level") - 0.2f) < 1.0e-6f);
    CHECK (remote.lastController() == 1);

    remote.setExpressionController (1);
    remote.controller (1, 127);
    CHECK (std::abs (chain->get ("volume.level") - 0.8f) < 1.0e-6f);

    // The strip moves it too.
    remote.setModPosition (0, 0.5f);
    CHECK (std::abs (chain->get ("volume.level") - 0.5f) < 1.0e-6f);
}

TEST_CASE ("MidiRemote: a tone without a mod control, or one its chain lacks, has no target")
{
    Tone tone = modTone();
    const auto chain = buildChain (tone);
    CHECK (MidiRemote::targetFor (&tone, chain).chain != nullptr);
    CHECK (MidiRemote::targetFor (nullptr, chain).chain == nullptr);
    CHECK (MidiRemote::targetFor (&tone, nullptr).chain == nullptr);

    tone.mod.control = "nothing.here";
    CHECK (MidiRemote::targetFor (&tone, chain).chain == nullptr);
    tone.mod.control = "volume.on";     // a switch is not a mod control
    CHECK (MidiRemote::targetFor (&tone, chain).chain == nullptr);
    tone.mod.control.clear();
    CHECK (MidiRemote::targetFor (&tone, chain).chain == nullptr);
}
