#include "TestFramework.h"
#include "TestHelpers.h"

#include <map>
#include <memory>

#include "guitarrero/Session.h"

using namespace guitarrero;
using namespace helpers;

namespace
{
    constexpr double sr = 48000.0;
    constexpr int blockSize = 128;
    constexpr int beat = 24000;   // samples per beat at 120 bpm

    double db (double linear) { return 20.0 * std::log10 (linear + 1.0e-12); }

    /// A small tone library: "clean" is audible, "quiet" is the same a good deal
    /// lower, "silent" has its volume at zero, "driven" is a high gain amp.
    const std::map<std::string, Tone>& library()
    {
        static const std::map<std::string, Tone> tones = []
        {
            std::map<std::string, Tone> t;

            // A clean amp with a volume and a switched-off delay after it, so there is something to automate.
            Tone clean = defaultTone ("clean-glass");
            clean.set ("gate.on", 0.0f);
            clean.chain.push_back (makeBlock (*findBlockType ("delay"), clean));
            clean.set ("delay.on", 0.0f);
            clean.chain.push_back (makeBlock (*findBlockType ("volume"), clean));
            t["clean"] = clean;

            Tone quiet = clean;
            quiet.set ("volume.level", 0.25f);
            t["quiet"] = quiet;

            Tone silent = clean;
            silent.set ("volume.level", 0.0f);
            t["silent"] = silent;

            t["driven"] = defaultTone ("modern-raw");
            return t;
        }();
        return tones;
    }

    const Tone* findTone (const std::string& id)
    {
        const auto it = library().find (id);
        return it != library().end() ? &it->second : nullptr;
    }

    /// Builds a new chain for every slot of every song.
    ChainSource chains() { return freshChains (resources(), sr); }

    Song makeSong (double lengthBeats = 64.0)
    {
        Song song;
        song.id = "test-song";
        song.title = "Test Song";
        song.bpm = 120.0;
        song.lengthBeats = lengthBeats;
        song.sections.push_back ({ "All", 0.0, 0x808080 });
        return song;
    }

    SongUserData withSlots (std::initializer_list<const char*> toneIds)
    {
        SongUserData data;
        for (const char* id : toneIds)
            data.slots.push_back ({ id, 1.0f });
        return data;
    }

    std::unique_ptr<Session> makeSession()
    {
        auto session = std::make_unique<Session>();
        session->prepare (sr, blockSize);
        return session;
    }

    struct Stereo { std::vector<float> l, r; };

    Stereo run (Session& session, const std::vector<float>& in)
    {
        Stereo out { std::vector<float> (in.size()), std::vector<float> (in.size()) };
        for (int pos = 0; pos < (int) in.size(); pos += blockSize)
        {
            const int n = std::min (blockSize, (int) in.size() - pos);
            session.process (in.data() + pos, out.l.data() + pos, out.r.data() + pos, n);
        }
        return out;
    }

    Stereo runSilence (Session& session, int numSamples)
    {
        return run (session, std::vector<float> ((size_t) numSamples, 0.0f));
    }

    std::shared_ptr<AudioClip> flatStem (double seconds, float value)
    {
        auto clip = std::make_shared<AudioClip>();
        clip->sampleRate = sr;
        clip->pcm16.assign ((size_t) (seconds * sr), (std::int16_t) std::lround (value * 32768.0f));
        return clip;
    }

    std::shared_ptr<const StemSet> stemSet (std::vector<std::shared_ptr<const AudioClip>> clips)
    {
        auto set = std::make_shared<StemSet>();
        set->clips = std::move (clips);
        set->bpm = 120.0;
        return set;
    }

    std::shared_ptr<AudioClip> emptyTake (double seconds)
    {
        auto clip = std::make_shared<AudioClip>();
        clip->sampleRate = sr;
        clip->pcmFloat.assign ((size_t) (seconds * sr), 0.0f);
        return clip;
    }

    /// An input in which every sample says where it is, so recordings can be checked exactly.
    std::vector<float> signature (int numSamples, int offset = 0)
    {
        std::vector<float> out ((size_t) numSamples);
        for (int i = 0; i < numSamples; ++i)
            out[(size_t) i] = 1.0e-5f * (float) (offset + i + 1);
        return out;
    }
}

// --- Preparing songs ----------------------------------------------------------

TEST_CASE ("Session: preparing a song builds its tones and looks its automation up in them")
{
    SongUserData data = withSlots ({ "clean", "does-not-exist", "driven" });
    data.slots[2].fader = 0.5f;
    data.switches = { { 16.0, 2 }, { 8.0, 1 } };
    data.lanes.push_back ({ 0, "volume.level", { { 4.0, 0.9f } } });
    data.lanes.push_back ({ 0, "delay.on", { { 4.0, 1.0f } } });
    data.lanes.push_back ({ 0, "amp.tubeSag", { { 4.0, 0.5f } } });     // a control this version does not know
    data.lanes.push_back ({ 0, "shimmer.depth", { { 4.0, 0.5f } } });   // a block the tone does not have
    data.lanes.push_back ({ 1, "amp.gain", { { 4.0, 0.5f } } });        // a slot whose tone is missing
    data.lanes.push_back ({ 2, "delay.mix", { { 4.0, 0.5f } } });       // this tone has no delay

    const auto prepared = prepareSong (makeSong(), data, findTone, chains());
    REQUIRE (prepared != nullptr);
    CHECK (prepared->id == "test-song");
    CHECK_NEAR (prepared->bpm, 120.0, 1e-9);
    CHECK_NEAR (prepared->beatsPerBar, 4.0, 1e-9);
    CHECK_NEAR (prepared->lengthBeats, 64.0, 1e-9);

    REQUIRE (prepared->chains[0] != nullptr);
    CHECK (prepared->chains[1] == nullptr);
    REQUIRE (prepared->chains[2] != nullptr);
    CHECK (prepared->chains[3] == nullptr);
    CHECK (prepared->chains[2]->findBlock ("boost") >= 0);              // the driven tone's own chain
    CHECK_NEAR (prepared->faders[2], 0.5, 1e-6);    // its own level; the group's is the rack's
    CHECK_NEAR (prepared->faders[0], 1.0, 1e-6);

    REQUIRE (prepared->automation != nullptr);
    REQUIRE (prepared->automation->switches.size() == 2);
    CHECK_NEAR (prepared->automation->switches[0].beat, 8.0, 1e-9);

    REQUIRE (prepared->automation->lanes.size() == 2);
    const auto& volume = prepared->automation->lanes[0];
    int block = 0, param = 0;
    REQUIRE (prepared->chains[0]->resolve ("volume.level", block, param));
    CHECK (volume.slot == 0);
    CHECK (volume.block == block);
    CHECK (volume.param == param);
    CHECK (! volume.isSwitch);
    CHECK_NEAR (volume.base, 0.5, 1e-6);

    const auto& delaySwitch = prepared->automation->lanes[1];
    CHECK (delaySwitch.param == Chain::switchIndex);
    CHECK (delaySwitch.isSwitch);
    CHECK_NEAR (delaySwitch.base, 0.0, 1e-6);
}

TEST_CASE ("Session: the opening slot is the song's first tone")
{
    // No switches: the first slot that has a tone.
    CHECK (prepareSong (makeSong(), withSlots ({ "clean", "driven" }), findTone, chains())->openingSlot() == 0);
    CHECK (prepareSong (makeSong(), withSlots ({ "missing", "driven" }), findTone, chains())->openingSlot() == 1);
    CHECK (prepareSong (makeSong(), withSlots ({}), findTone, chains())->openingSlot() == ToneRack::noSlot);
    CHECK (prepareSong (makeSong(), withSlots ({ "clean" }), nullptr, chains())->openingSlot() == ToneRack::noSlot);

    // A switch right on beat 0 decides.
    SongUserData data = withSlots ({ "clean", "driven", "quiet" });
    data.switches = { { 0.0, 2 }, { 8.0, 1 } };
    CHECK (prepareSong (makeSong(), data, findTone, chains())->openingSlot() == 2);

    // ...unless it points at a slot with no tone.
    data.slots[2].tone = "missing";
    CHECK (prepareSong (makeSong(), data, findTone, chains())->openingSlot() == 0);
}

// --- Loading ------------------------------------------------------------------

TEST_CASE ("Session: loading a song sets up the tones and stops at its start")
{
    auto session = makeSession();
    CHECK (session->song() == nullptr);

    SongUserData first = withSlots ({ "clean", "driven", "quiet" });
    first.slots[1].fader = 0.5f;
    session->loadSong (prepareSong (makeSong(), first, findTone, chains()));
    session->transport().play (8.0);
    session->stems().setStems (stemSet ({ flatStem (1.0, 0.1f) }));
    session->setTake (emptyTake (1.0));
    session->setTakeRecording (true);
    runSilence (*session, 4800);

    CHECK (session->rack().isSlotUsed (0));
    CHECK (session->rack().isSlotUsed (2));
    CHECK (! session->rack().isSlotUsed (3));
    CHECK_NEAR (session->rack().fader (1), 0.5, 1e-6);
    CHECK (session->rack().liveSlot() == 0);
    CHECK (session->transport().isPlaying());
    CHECK (session->song() != nullptr);

    // The next song has fewer tones, another tempo, and starts on its second slot.
    Song next = makeSong (32.0);
    next.id = "next";
    next.bpm = 90.0;
    SongUserData second = withSlots ({ "missing", "quiet" });
    session->loadSong (prepareSong (next, second, findTone, chains()));
    runSilence (*session, 512);

    CHECK (! session->rack().isSlotUsed (0));
    CHECK (session->rack().isSlotUsed (1));
    CHECK (! session->rack().isSlotUsed (2));
    CHECK (session->rack().liveSlot() == 1);
    CHECK (! session->transport().isPlaying());
    CHECK_NEAR (session->transport().position(), 0.0, 1e-9);
    CHECK_NEAR (session->transport().bpm(), 90.0, 1e-9);
    CHECK (session->song()->id == "next");

    // What belonged to the previous song is gone.
    CHECK (session->stems().stems() == nullptr);
    CHECK (session->take() == nullptr);
    CHECK (! session->isTakeRecording());

    // Loading nothing changes nothing.
    session->loadSong (nullptr);
    CHECK (session->song()->id == "next");
}

// --- Tone switching -----------------------------------------------------------

TEST_CASE ("Session: a recorded tone switch lands on its exact sample")
{
    auto session = makeSession();
    SongUserData data = withSlots ({ "silent", "clean" });
    data.switches = { { 1.0, 1 } };
    session->loadSong (prepareSong (makeSong(), data, findTone, chains()));
    session->transport().play (0.0);

    const auto out = run (*session, sine (220.0, sr, 2 * beat, 0.1f));

    // Silent right up to beat 1...
    CHECK (db (peak (std::vector<float> (out.l.begin(), out.l.begin() + beat))) < -80.0);

    // ...and the new tone starts within the 5 ms switch fade of it.
    int firstAudible = -1;
    for (int i = 0; i < (int) out.l.size() && firstAudible < 0; ++i)
        if (std::fabs (out.l[(size_t) i]) > 1.0e-3f)
            firstAudible = i;
    CHECK (firstAudible >= beat);
    CHECK (firstAudible < beat + 300);
    CHECK (db (rms (out.l.data() + beat + 480, 4800)) > -50.0);
    CHECK (session->rack().liveSlot() == 1);
}

TEST_CASE ("Session: a switch lands on its sample whatever the block size")
{
    for (int size : { 1, 64, 100, 512, 4096 })
    {
        auto session = makeSession();
        SongUserData data = withSlots ({ "silent", "clean" });
        data.switches = { { 0.25, 1 } };
        session->loadSong (prepareSong (makeSong(), data, findTone, chains()));
        session->transport().play (0.0);

        const auto in = sine (220.0, sr, beat, 0.1f);
        std::vector<float> l (in.size()), r (in.size());
        for (int pos = 0; pos < (int) in.size(); pos += size)
            session->process (in.data() + pos, l.data() + pos, r.data() + pos, std::min (size, (int) in.size() - pos));

        int firstAudible = -1;
        for (int i = 0; i < (int) l.size() && firstAudible < 0; ++i)
            if (std::fabs (l[(size_t) i]) > 1.0e-3f)
                firstAudible = i;
        CHECK (firstAudible >= 6000);
        CHECK (firstAudible < 6300);
    }
}

TEST_CASE ("Session: a stretch the song leaves with no tone is silent, and the tone after it comes back")
{
    auto session = makeSession();
    SongUserData data = withSlots ({ "clean" });
    data.switches = { { 1.0, silentSlot }, { 2.0, 0 } };
    session->loadSong (prepareSong (makeSong(), data, findTone, chains()));
    session->transport().play (0.0);

    const auto out = run (*session, sine (220.0, sr, 3 * beat, 0.1f));
    CHECK (db (rms (out.l.data() + beat / 2, beat / 4)) > -50.0);
    CHECK (db (rms (out.l.data() + beat + beat / 2, beat / 4)) < -70.0);
    CHECK (db (rms (out.l.data() + 2 * beat + beat / 2, beat / 4)) > -50.0);
    CHECK (session->rack().liveSlot() == 0);
}

TEST_CASE ("Session: a song that opens silent starts with the guitar silent, and stays so through an edit")
{
    auto session = makeSession();
    SongUserData data = withSlots ({ "clean", "quiet" });
    data.switches = { { 0.0, silentSlot }, { 8.0, 1 } };
    session->loadSong (prepareSong (makeSong(), data, findTone, chains()));
    CHECK (session->rack().liveSlot() == ToneRack::noSlot);

    session->transport().play (0.0);
    runSilence (*session, beat);
    CHECK (session->rack().liveSlot() == ToneRack::noSlot);

    // The song is changed while it plays the silent stretch: it does not start sounding.
    data.slots[1].fader = 0.5f;
    session->replaceSong (prepareSong (makeSong(), data, findTone, chains()));
    runSilence (*session, beat);
    CHECK (session->rack().liveSlot() == ToneRack::noSlot);

    // A jump while playing lands on the next bar line, and there the next tone comes in.
    session->transport().seek (8.0);
    runSilence (*session, 3 * beat);
    CHECK (session->transport().position() > 8.0);
    CHECK (session->rack().liveSlot() == 1);
}

TEST_CASE ("Session: a tone chosen by hand holds until the next recorded switch")
{
    auto session = makeSession();
    SongUserData data = withSlots ({ "clean", "quiet", "driven" });
    data.switches = { { 2.0, 1 } };
    session->loadSong (prepareSong (makeSong(), data, findTone, chains()));
    session->transport().play (0.0);

    runSilence (*session, beat / 2);
    CHECK (session->rack().liveSlot() == 0);

    session->selectSlot (2);
    runSilence (*session, beat);
    CHECK (session->rack().liveSlot() == 2);   // automation does not snatch it back

    runSilence (*session, beat);               // now past beat 2
    CHECK (session->rack().liveSlot() == 1);
}

TEST_CASE ("Session: a song with no recorded switches leaves the tone to the player")
{
    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "clean", "quiet", "driven" }), findTone, chains()));
    session->selectSlot (2);
    session->transport().play (0.0);
    runSilence (*session, beat);
    CHECK (session->rack().liveSlot() == 2);

    session->transport().seek (16.0);
    runSilence (*session, 4 * beat);
    CHECK (session->rack().liveSlot() == 2);
}

TEST_CASE ("Session: starting or jumping puts the song's tone for that point live")
{
    auto session = makeSession();
    SongUserData data = withSlots ({ "clean", "quiet", "driven" });
    data.switches = { { 8.0, 1 }, { 16.0, 2 } };
    session->loadSong (prepareSong (makeSong(), data, findTone, chains()));

    session->selectSlot (2);
    session->transport().play (10.0);
    runSilence (*session, 1024);
    CHECK (session->rack().liveSlot() == 1);

    // Seek back while playing: at the bar line the earlier tone returns.
    session->transport().seek (0.0);
    runSilence (*session, 2 * beat + 1024);
    CHECK (session->transport().position() < 2.0);
    CHECK (session->rack().liveSlot() == 0);
}

TEST_CASE ("Session: recorded switches can be ignored while a pass is being recorded")
{
    auto session = makeSession();
    SongUserData data = withSlots ({ "clean", "quiet" });
    data.switches = { { 1.0, 1 } };
    session->loadSong (prepareSong (makeSong(), data, findTone, chains()));
    session->setSwitchPlayback (false);
    session->transport().play (0.0);
    runSilence (*session, 2 * beat);
    CHECK (session->rack().liveSlot() == 0);

    session->setSwitchPlayback (true);
    runSilence (*session, 1024);
    CHECK (session->rack().liveSlot() == 1);
}

// --- Parameter automation -------------------------------------------------------

TEST_CASE ("Session: a lane moves its control as the song plays")
{
    auto session = makeSession();
    SongUserData data = withSlots ({ "quiet", "clean" });
    data.lanes.push_back ({ 0, "volume.level", { { 2.0, 0.5f }, { 4.0, 1.0f } } });
    data.lanes.push_back ({ 1, "delay.on", { { 3.0, 1.0f } } });
    session->loadSong (prepareSong (makeSong(), data, findTone, chains()));
    session->transport().play (0.0);

    runSilence (*session, beat);                      // beat 1: before the lane, the tone's own value
    CHECK_NEAR (session->rack().chain (0)->get ("volume.level"), 0.25, 1e-6);
    CHECK_NEAR (session->rack().chain (1)->get ("delay.on"), 0.0, 1e-6);

    runSilence (*session, 2 * beat + 512);            // just past beat 3: half way up the ramp
    CHECK_NEAR (session->rack().chain (0)->get ("volume.level"), 0.75, 0.01);
    CHECK_NEAR (session->rack().chain (1)->get ("delay.on"), 1.0, 1e-6);   // slots that are not live are automated too

    runSilence (*session, 2 * beat);                  // past beat 5: holding the last value
    CHECK_NEAR (session->rack().chain (0)->get ("volume.level"), 1.0, 1e-6);
}

TEST_CASE ("Session: a control that is one of a few choices steps from point to point")
{
    auto session = makeSession();
    SongUserData data = withSlots ({ "clean" });
    data.lanes.push_back ({ 0, "delay.time", { { 0.0, 0.0f }, { 4.0, 1.0f } } });
    const auto prepared = prepareSong (makeSong(), data, findTone, chains());
    REQUIRE (prepared->automation->lanes.size() == 1);
    CHECK (prepared->automation->lanes[0].isSwitch);

    session->loadSong (prepared);
    session->transport().play (0.0);
    runSilence (*session, 2 * beat);                  // half way between the points: still the first choice
    CHECK_NEAR (session->rack().chain (0)->get ("delay.time"), 0.0, 1e-6);
}

TEST_CASE ("Session: automation is heard, not just set")
{
    auto session = makeSession();
    SongUserData data = withSlots ({ "clean" });
    data.lanes.push_back ({ 0, "volume.level", { { 0.0, 0.5f }, { 1.0, 0.5f }, { 1.0, 0.25f } } });
    session->loadSong (prepareSong (makeSong(), data, findTone, chains()));
    session->transport().play (0.0);

    const auto out = run (*session, sine (220.0, sr, 2 * beat, 0.02f));
    const double before = db (rms (out.l.data() + beat - 9600, 4800));
    const double after = db (rms (out.l.data() + beat + 9600, 4800));
    CHECK_NEAR (after, before - 12.04, 0.5);
}

TEST_CASE ("Session: the guitar's volume fades it as the song plays, whichever tone is live, and leaves the faders alone")
{
    auto session = makeSession();
    SongUserData data = withSlots ({ "clean", "clean" });
    data.switches = { { 2.0, 1 } };
    data.volume = fadeStretch ({}, { 1.0, 3.0 }, 1.0f, 0.0f);      // a fade out over beats 1 to 3, across the switch
    session->loadSong (prepareSong (makeSong(), data, findTone, chains()));
    session->transport().play (0.0);

    const auto out = run (*session, sine (220.0, sr, 4 * beat, 0.02f));
    const auto level = [&out] (double at) { return db (rms (out.l.data() + (int) (at * beat) - 1200, 2400)); };
    const double full = level (0.5);
    CHECK (full > -50.0);
    // Most of the way down, after the switch to the other tone; the glide trails the fade by some 20 ms.
    CHECK_NEAR (level (2.25), full + 40.0 * std::log10 (0.375), 1.5);
    CHECK (level (2.9) < full - 24.0);
    CHECK_NEAR (level (3.5), full, 0.3);                      // back to full once the fade is over
    CHECK_NEAR (session->rack().fader (0), 1.0, 1e-6);
    CHECK_NEAR (session->rack().getLevel(), 1.0, 1e-6);
}

TEST_CASE ("Session: stopped inside a fade, the guitar is heard at full")
{
    auto session = makeSession();
    SongUserData data = withSlots ({ "clean" });
    data.volume = fadeStretch ({}, { 0.0, 8.0 }, 0.0f, 1.0f);
    session->loadSong (prepareSong (makeSong(), data, findTone, chains()));
    const auto guitar = sine (220.0, sr, beat, 0.02f);
    const double stoppedLevel = db (rms (run (*session, guitar).l.data() + beat / 2, beat / 4));

    session->transport().play (0.0);
    const double fadingLevel = db (rms (run (*session, guitar).l.data() + beat / 2, beat / 4));
    CHECK (fadingLevel < stoppedLevel - 20.0);

    session->transport().stop();
    run (*session, guitar);
    CHECK_NEAR (db (rms (run (*session, guitar).l.data() + beat / 2, beat / 4)), stoppedLevel, 0.3);
}

TEST_CASE ("Session: a held control is left to the player's hand")
{
    auto session = makeSession();
    SongUserData data = withSlots ({ "clean" });
    data.lanes.push_back ({ 0, "volume.level", { { 0.0, 0.9f } } });
    data.lanes.push_back ({ 0, "amp.gain", { { 0.0, 0.8f } } });
    session->loadSong (prepareSong (makeSong(), data, findTone, chains()));
    const auto chain = session->rack().chain (0);
    int volumeBlock = 0, volumeParam = 0, gainBlock = 0, gainParam = 0;
    REQUIRE (chain->resolve ("volume.level", volumeBlock, volumeParam));
    REQUIRE (chain->resolve ("amp.gain", gainBlock, gainParam));
    chain->setHeld (volumeBlock, volumeParam, true);
    session->rack().chain (0)->set ("volume.level", 0.1f);
    session->transport().play (0.0);
    runSilence (*session, beat);

    CHECK_NEAR (session->rack().chain (0)->get ("volume.level"), 0.1, 1e-6);
    CHECK_NEAR (session->rack().chain (0)->get ("amp.gain"), 0.8, 1e-6);   // other lanes carry on

    chain->setHeld (volumeBlock, volumeParam, false);
    runSilence (*session, 1024);
    CHECK_NEAR (session->rack().chain (0)->get ("volume.level"), 0.9, 1e-6);

    // Releasing everything at once, and nonsense arguments.
    chain->setHeld (gainBlock, gainParam, true);
    chain->setHeld (99, gainParam, true);
    session->rack().chain (0)->set ("amp.gain", 0.2f);
    session->releaseAllControls();
    runSilence (*session, 1024);
    CHECK_NEAR (session->rack().chain (0)->get ("amp.gain"), 0.8, 1e-6);
}

TEST_CASE ("Session: automation stays out of the way while stopped")
{
    auto session = makeSession();
    SongUserData data = withSlots ({ "clean" });
    data.lanes.push_back ({ 0, "amp.gain", { { 0.0, 0.8f } } });
    session->loadSong (prepareSong (makeSong(), data, findTone, chains()));
    runSilence (*session, 1024);

    // The player dials in a sound with the song stopped; nothing overrides it.
    session->rack().chain (0)->set ("amp.gain", 0.3f);
    runSilence (*session, 4800);
    CHECK_NEAR (session->rack().chain (0)->get ("amp.gain"), 0.3, 1e-6);
}

TEST_CASE ("Session: new automation takes over without reloading the song")
{
    auto session = makeSession();
    SongUserData data = withSlots ({ "clean", "quiet" });
    session->loadSong (prepareSong (makeSong(), data, findTone, chains()));
    session->transport().play (0.0);
    runSilence (*session, beat);
    CHECK (session->rack().liveSlot() == 0);

    data.switches = { { 0.5, 1 } };
    session->replaceSong (prepareSong (makeSong(), data, findTone, chains()));
    runSilence (*session, 1024);
    CHECK (session->rack().liveSlot() == 1);
    CHECK (session->transport().isPlaying());
}

TEST_CASE ("Session: an edited song replaces the loaded one without interrupting it")
{
    auto session = makeSession();
    SongUserData data = withSlots ({ "clean", "quiet" });
    session->loadSong (prepareSong (makeSong(), data, findTone, chains()));
    session->transport().play (0.0);
    session->selectSlot (1);
    runSilence (*session, beat);

    data.switches = { { 0.0, 1 }, { 2.0, 0 } };
    const auto edited = prepareSong (makeSong(), data, findTone, chains());
    session->replaceSong (edited);
    CHECK (session->song() == edited);
    runSilence (*session, 1024);
    CHECK (session->transport().isPlaying());           // still going
    CHECK (session->transport().position() > 1.0);
    CHECK (session->rack().liveSlot() == 1);            // nothing was reloaded, and the song agrees on the tone

    runSilence (*session, beat);                        // and the new automation is followed
    CHECK (session->rack().liveSlot() == 0);

    session->replaceSong (nullptr);
    CHECK (session->song() == edited);
}

TEST_CASE ("Session: a song laid out longer while it plays goes on past its old end")
{
    auto session = makeSession();
    SongUserData data = withSlots ({ "clean" });
    session->loadSong (prepareSong (makeSong (4.0), data, findTone, chains()));
    session->transport().play (0.0);
    runSilence (*session, 2 * beat);

    session->replaceSong (prepareSong (makeSong (8.0), data, findTone, chains()));
    runSilence (*session, 4 * beat);
    CHECK (session->transport().isPlaying());
    CHECK_NEAR (session->transport().position(), 6.0, 1e-6);

    runSilence (*session, 4 * beat);
    CHECK (! session->transport().isPlaying());         // and it ends at the new end
}

// --- Backing --------------------------------------------------------------------

TEST_CASE ("Session: the backing plays with the song and stops with it")
{
    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "clean" }), findTone, chains()));
    session->stems().setStems (stemSet ({ flatStem (10.0, 0.2f) }));

    CHECK (db (peak (runSilence (*session, 4800).l)) < -80.0);

    session->transport().play (0.0);
    const auto playing = runSilence (*session, 9600);
    CHECK_NEAR (playing.l[9000], 0.2, 0.002);
    CHECK_NEAR (playing.r[9000], 0.2, 0.002);

    session->transport().stop();
    runSilence (*session, 4800);
    CHECK (db (peak (runSilence (*session, 4800).l)) < -80.0);
}

TEST_CASE ("Session: the kill switch silences the guitar and leaves the backing playing")
{
    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "clean" }), findTone, chains()));
    session->stems().setStems (stemSet ({ flatStem (10.0, 0.2f) }));
    const auto guitar = sine (220.0, sr, 9600, 0.1f);
    CHECK (! session->isGuitarMuted());

    // Stopped: the guitar alone, and then nothing at all.
    run (*session, guitar);
    CHECK (db (rms (run (*session, guitar).l.data() + 4800, 4800)) > -50.0);
    session->setGuitarMuted (true);
    CHECK (session->isGuitarMuted());
    run (*session, guitar);                                         // closes in a few milliseconds, without a click
    CHECK (db (peak (run (*session, guitar).l)) < -80.0);

    // Playing: the backing as it is, with no guitar on top of it.
    session->transport().play (0.0);
    run (*session, guitar);
    const auto muted = run (*session, guitar);
    for (int i = 4800; i < 9600; i += 480)
    {
        CHECK_NEAR (muted.l[(size_t) i], 0.2, 0.002);
        CHECK_NEAR (muted.r[(size_t) i], 0.2, 0.002);
    }

    // Open again: the guitar is back on top of the backing.
    session->setGuitarMuted (false);
    run (*session, guitar);
    const auto open = run (*session, guitar);
    float furthest = 0.0f;
    for (int i = 4800; i < 9600; ++i)
        furthest = std::max (furthest, std::fabs (open.l[(size_t) i] - 0.2f));
    CHECK (furthest > 0.01f);
}

TEST_CASE ("Session: live guitar mode sends out the guitar and nothing else")
{
    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "clean" }), findTone, chains()));
    session->stems().setStems (stemSet ({ flatStem (10.0, 0.2f) }));
    session->stems().setLevel (0.0f);
    session->transport().play (0.0);

    runSilence (*session, 9600);
    CHECK (db (peak (runSilence (*session, 4800).l)) < -80.0);    // no backing

    const auto out = run (*session, sine (220.0, sr, 9600, 0.1f));
    CHECK (db (rms (out.l.data() + 4800, 4800)) > -50.0);         // but the guitar is there
}

TEST_CASE ("Session: guitar and backing together never exceed full scale")
{
    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "driven" }), findTone, chains()));
    session->rack().setFader (0, 4.0f);
    session->stems().setStems (stemSet ({ flatStem (10.0, 0.9f), flatStem (10.0, 0.9f), flatStem (10.0, 0.9f) }));
    session->transport().play (0.0);

    const auto out = run (*session, sine (110.0, sr, 24000, 0.9f));
    CHECK (allFinite (out.l));
    CHECK (peak (out.l) < 1.0f);
    CHECK (peak (out.r) < 1.0f);
    const float reported = session->readOutputPeak();
    CHECK (reported > 0.9f);
    CHECK (reported < 1.0f);
}

TEST_CASE ("Session: the master level moves everything that goes out, guitar and backing together")
{
    const auto play = [] (float master)
    {
        auto session = makeSession();
        session->loadSong (prepareSong (makeSong(), withSlots ({ "clean" }), findTone, chains()));
        session->stems().setStems (stemSet ({ flatStem (10.0, 0.05f) }));
        session->setMasterLevel (master);
        session->transport().play (0.0);
        const auto out = run (*session, sine (220.0, sr, 19200, 0.02f));
        return rms (out.l.data() + 9600, 9600);
    };

    const double unity = play (1.0f);
    CHECK (unity > 0.001);
    CHECK_NEAR (db (play (0.5f)) - db (unity), -6.02, 0.3);
    CHECK_NEAR (db (play (2.0f)) - db (unity), 6.02, 0.5);
    CHECK (db (play (0.0f)) < -100.0);
}

TEST_CASE ("Session: the master level keeps to its range")
{
    auto session = makeSession();
    session->setMasterLevel (9.0f);
    CHECK_NEAR (session->masterLevel(), 4.0, 1e-6);
    session->setMasterLevel (-1.0f);
    CHECK_NEAR (session->masterLevel(), 0.0, 1e-6);
}

TEST_CASE ("Session: the output can be written over the input")
{
    const auto in = pluck (110.0, sr, 9600, 0.25f);

    auto apart = makeSession();
    apart->loadSong (prepareSong (makeSong(), withSlots ({ "driven" }), findTone, chains()));
    const auto expected = run (*apart, in);

    auto inPlace = makeSession();
    inPlace->loadSong (prepareSong (makeSong(), withSlots ({ "driven" }), findTone, chains()));
    std::vector<float> buffer = in, right (in.size());
    for (int pos = 0; pos < (int) in.size(); pos += blockSize)
        inPlace->process (buffer.data() + pos, buffer.data() + pos, right.data() + pos, blockSize);

    CHECK (rms (expected.l) > 0.01);
    double worst = 0.0;
    for (size_t i = 0; i < in.size(); ++i)
        worst = std::max (worst, (double) std::fabs (buffer[i] - expected.l[i]));
    CHECK (worst < 1.0e-6);
}

// --- Reference take ---------------------------------------------------------------

TEST_CASE ("Session: the dry guitar is recorded against the song")
{
    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "clean" }), findTone, chains()));
    auto take = emptyTake (4.0);
    session->setTake (take);
    session->setTakeRecording (true);
    CHECK (session->isTakeRecording());
    CHECK (session->take() == take);

    // Nothing is written while the song is stopped.
    run (*session, signature (4800));
    CHECK (! session->takeWasWritten());
    CHECK (peak (take->pcmFloat) == 0.0f);

    // Playing from beat 1: the input lands at beat 1 of the take, sample for sample.
    session->transport().play (1.0);
    const auto in = signature (9600, 100000);
    run (*session, in);
    CHECK (session->takeWasWritten());
    CHECK (! session->takeWasWritten());

    CHECK (take->pcmFloat[(size_t) beat - 1] == 0.0f);
    for (int i = 0; i < 9600; i += 97)
        CHECK (take->pcmFloat[(size_t) (beat + i)] == in[(size_t) i]);
    CHECK (take->pcmFloat[(size_t) beat + 9600] == 0.0f);

    // Its waveform grows with it.
    const auto peaks = session->takePeaks();
    REQUIRE (peaks != nullptr);
    CHECK (peaks->numFrames() == (std::int64_t) take->pcmFloat.size());
    CHECK (peaks->peakBetween (0, beat - TakePeaks::framesPerPeak) == 0.0f);
    CHECK_NEAR (peaks->peakBetween (beat, beat + 9600), in.back(), 1e-6);
    CHECK (peaks->peakBetween (beat + 9600 + TakePeaks::framesPerPeak, 4 * beat) == 0.0f);

    // With recording off the take is left alone.
    session->setTakeRecording (false);
    run (*session, signature (4800, 500000));
    CHECK (! session->takeWasWritten());
    CHECK (take->pcmFloat[(size_t) beat + 9600] == 0.0f);
}

TEST_CASE ("Session: the take is shifted earlier by the round-trip latency")
{
    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "clean" }), findTone, chains()));
    auto take = emptyTake (2.0);
    session->setTake (take);
    session->setTakeRecording (true);
    session->setRecordLatencySamples (300);
    session->transport().play (0.0);

    const auto in = signature (9600);
    run (*session, in);

    // What was played at sample 300 was meant for sample 0.
    for (int i = 0; i < 9000; i += 89)
        CHECK (take->pcmFloat[(size_t) i] == in[(size_t) (i + 300)]);
}

TEST_CASE ("Session: nothing is recorded during the count-in, and recording stops at the end of the take")
{
    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "clean" }), findTone, chains()));
    auto take = emptyTake (0.25);   // 12000 frames, shorter than what will be played
    session->setTake (take);
    session->setTakeRecording (true);
    session->transport().play (-0.5);

    const auto in = signature (36000);
    run (*session, in);

    // Beat 0 is 12000 samples in; that is frame 0 of the take.
    CHECK (take->pcmFloat[0] == in[12000]);
    CHECK (take->pcmFloat[11999] == in[23999]);
    CHECK (take->pcmFloat.size() == 12000);
}

TEST_CASE ("Session: a punch writes the take inside its window only, crossfading at each end")
{
    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "clean" }), findTone, chains()));
    auto take = emptyTake (3.0);
    std::fill (take->pcmFloat.begin(), take->pcmFloat.end(), 0.5f);     // what was recorded before
    session->setTake (take);
    session->setTakeWindow ({ 1.0, 3.0 });
    session->setTakeRecording (true);
    session->transport().play (0.0);

    const auto in = signature (4 * beat);
    run (*session, in);
    const auto& t = take->pcmFloat;
    const int fade = 240;           // 5 ms

    // Before and after the window the old take is untouched.
    CHECK (t[0] == 0.5f);
    CHECK (t[(size_t) beat - 1] == 0.5f);
    CHECK (t[(size_t) (3 * beat)] == 0.5f);
    CHECK (t[(size_t) (3 * beat + 5000)] == 0.5f);

    // Inside, the guitar as it was played, once the crossfade is through.
    for (int i = beat + fade; i < 3 * beat - fade; i += 101)
        CHECK (t[(size_t) i] == in[(size_t) i]);

    // At the ends it goes over from the old take to the guitar and back, a little at a time.
    const auto mix = [] (float from, float to, float w) { return from + w * (to - from); };
    CHECK_NEAR (t[(size_t) beat], mix (0.5f, in[(size_t) beat], 1.0f / fade), 1e-6);
    CHECK_NEAR (t[(size_t) (beat + fade / 2)], mix (0.5f, in[(size_t) (beat + fade / 2)], (fade / 2 + 1.0f) / fade), 1e-6);
    CHECK_NEAR (t[(size_t) (3 * beat - 1)], mix (0.5f, in[(size_t) (3 * beat - 1)], 1.0f / fade), 1e-6);
    CHECK (session->takeWindow().start == 1.0);

    // Cleared, the whole song is written again, with no crossfade at its start.
    session->clearTakeWindow();
    session->transport().play (0.0);
    const auto again = signature (beat, 7000000);
    run (*session, again);
    CHECK (t[0] == again[0]);
}

TEST_CASE ("Session: recording over the take, the player hears themselves inside the window and the take around it")
{
    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "clean" }), findTone, chains()));
    auto take = emptyTake (4.0);
    for (size_t i = 0; i < take->pcmFloat.size(); ++i)
        take->pcmFloat[i] = 0.2f * (float) std::sin (2.0 * 3.14159265358979323846 * 330.0 * (double) i / sr);
    session->setTake (take);
    session->setGuitarSource (Session::GuitarSource::take);
    session->setTakeWindow ({ 2.0, 4.0 });

    // Not recording: only the take is heard, whatever comes in.
    session->transport().play (0.0);
    const auto unplugged = runSilence (*session, 2 * beat);
    CHECK (db (rms (unplugged.l.data() + 4800, beat)) > -50.0);

    // Recording with the guitar silent: the take until beat 2, then silence while the guitar is
    // being recorded, then the take again after the window.
    session->setTakeRecording (true);
    session->transport().play (0.0);
    const auto out = runSilence (*session, 5 * beat);
    CHECK (db (rms (out.l.data() + 4800, beat)) > -50.0);
    CHECK (db (rms (out.l.data() + 2 * beat + 2400, beat)) < -80.0);
    CHECK (db (rms (out.l.data() + 4 * beat + 2400, beat / 2)) > -50.0);

    // Stopped while recording, the guitar can be heard, to get ready by.
    session->transport().stop();
    runSilence (*session, 4800);
    CHECK (db (rms (run (*session, sine (220.0, sr, 9600, 0.2f)).l)) > -50.0);
    session->setTakeRecording (false);
    runSilence (*session, 4800);
    CHECK (db (peak (run (*session, sine (220.0, sr, 9600, 0.2f)).l)) < -80.0);
}

TEST_CASE ("Session: the count-in clicks on each beat before the song, and only when asked to")
{
    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "clean" }), findTone, chains()));
    session->setGuitarMuted (true);     // the click is heard through the kill switch

    // Without it, a run-up is silent.
    session->transport().play (-2.0);
    CHECK (db (peak (runSilence (*session, 2 * beat).l)) < -100.0);

    // With it, a click lands on beat -2 and beat -1, and none on the song's first beat.
    session->setCountInClick (true);
    session->transport().play (-2.0);
    const auto out = runSilence (*session, 3 * beat);
    CHECK (db (peak (out.l.data(), 1200)) > -20.0);
    CHECK (db (peak (out.l.data() + 2400, beat - 2400)) < -100.0);
    CHECK (db (peak (out.l.data() + beat, 1200)) > -20.0);
    CHECK (db (peak (out.l.data() + 2 * beat, beat)) < -100.0);
    CHECK (db (peak (out.r.data() + beat, 1200)) > -20.0);
}

TEST_CASE ("Session: the click sounds on every beat of the song at its level, through the kill switch")
{
    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "clean" }), findTone, chains()));
    session->setGuitarMuted (true);

    // Silent at no level.
    session->transport().play (0.0);
    CHECK (db (peak (runSilence (*session, 2 * beat).l)) < -100.0);

    // On every beat, the song's first among them, with nothing between.
    session->setClickLevel (1.0f);
    session->transport().play (0.0);
    const auto out = runSilence (*session, 3 * beat);
    for (int b = 0; b < 3; ++b)
    {
        CHECK (db (peak (out.l.data() + b * beat, 1200)) > -20.0);
        CHECK (db (peak (out.r.data() + b * beat, 1200)) > -20.0);
        CHECK (db (peak (out.l.data() + b * beat + 2400, beat - 2400)) < -100.0);
    }

    // Its level scales it; stopped, it is quiet.
    session->setClickLevel (0.25f);
    session->transport().play (0.0);
    const auto quieter = runSilence (*session, beat);
    CHECK_NEAR (peak (quieter.l.data(), 1200), 0.25 * peak (out.l.data(), 1200), 0.01);
    session->transport().stop();
    runSilence (*session, 4800);
    CHECK (db (peak (runSilence (*session, 2 * beat).l)) < -100.0);
}

TEST_CASE ("Session: a take that cannot be recorded into is left alone")
{
    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "clean" }), findTone, chains()));

    auto wrongRate = emptyTake (1.0);
    wrongRate->sampleRate = 44100.0;
    session->setTake (wrongRate);
    session->setTakeRecording (true);
    session->transport().play (0.0);
    run (*session, signature (4800));
    CHECK (peak (wrongRate->pcmFloat) == 0.0f);
    CHECK (! session->takeWasWritten());

    // No take at all.
    session->setTake (nullptr);
    run (*session, signature (4800));
    CHECK (! session->takeWasWritten());
}

TEST_CASE ("Session: playing the take back sounds like the performance it recorded")
{
    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "driven" }), findTone, chains()));
    auto take = emptyTake (2.0);
    session->setTake (take);
    session->setTakeRecording (true);
    session->transport().play (0.0);

    // Perform, recording as we go.
    const auto performance = pluck (110.0, sr, 48000, 0.25f);
    const auto live = run (*session, performance);
    session->setTakeRecording (false);
    session->transport().stop();
    runSilence (*session, 48000);

    // Listen back with the guitar unplugged.
    CHECK (session->getGuitarSource() == Session::GuitarSource::live);
    session->setGuitarSource (Session::GuitarSource::take);
    CHECK (session->getGuitarSource() == Session::GuitarSource::take);
    session->transport().play (0.0);
    const auto played = runSilence (*session, 48000);

    CHECK (db (rms (live.l)) > -40.0);
    CHECK_NEAR (db (rms (played.l.data() + 2400, 40000)), db (rms (live.l.data() + 2400, 40000)), 0.2);
}

TEST_CASE ("Session: with the take as the source the interface input is not heard")
{
    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "clean" }), findTone, chains()));
    session->setGuitarSource (Session::GuitarSource::take);

    // No take loaded, song playing: the live guitar must not leak through.
    session->transport().play (0.0);
    run (*session, sine (220.0, sr, 4800, 0.2f));
    CHECK (db (peak (run (*session, sine (220.0, sr, 9600, 0.2f)).l)) < -80.0);

    // A take is loaded but the song is stopped: silence too.
    auto take = emptyTake (2.0);
    std::fill (take->pcmFloat.begin(), take->pcmFloat.end(), 0.1f);
    session->setTake (take);
    session->transport().stop();
    runSilence (*session, 9600);
    CHECK (db (peak (run (*session, sine (220.0, sr, 9600, 0.2f)).l)) < -80.0);

    // Back to the live input and the guitar returns.
    session->setGuitarSource (Session::GuitarSource::live);
    CHECK (db (rms (run (*session, sine (220.0, sr, 9600, 0.2f)).l)) > -50.0);
}

TEST_CASE ("Session: a take recorded at another sample rate still plays in time")
{
    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "clean" }), findTone, chains()));

    // A take made on a 44.1 kHz interface: silence, then a tone from exactly one second in.
    auto take = std::make_shared<AudioClip>();
    take->sampleRate = 44100.0;
    take->pcmFloat.assign (3 * 44100, 0.0f);
    for (size_t i = 44100; i < take->pcmFloat.size(); ++i)
        take->pcmFloat[i] = 0.1f * (float) std::sin (2.0 * 3.14159265358979323846 * 220.0 * (double) i / 44100.0);
    session->setTake (take);
    session->setGuitarSource (Session::GuitarSource::take);
    session->transport().play (0.0);

    const auto out = runSilence (*session, 2 * 48000);
    CHECK (db (peak (std::vector<float> (out.l.begin(), out.l.begin() + 47900))) < -80.0);
    CHECK (db (rms (out.l.data() + 48000 + 480, 9600)) > -50.0);
}

// --- Tempo-matched effects ----------------------------------------------------------------

TEST_CASE ("Session: the stutter follows the song's beat, wherever playback starts")
{
    Tone chopped = defaultTone ("clean-glass");
    chopped.set ("gate.on", 0.0f);
    chopped.chain.push_back (makeBlock (*findBlockType ("stutter"), chopped));
    chopped.set ("stutter.rate", 0.0f);     // quarter notes: open on the beat, shut on the off-beat
    const auto find = [&chopped] (const std::string&) -> const Tone* { return &chopped; };

    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "chopped" }), find, chains()));

    // Start half way through beat 8, in the shut half: silence until beat 9 comes round.
    session->transport().play (8.5);
    const auto out = run (*session, sine (220.0, sr, beat, 0.1f));
    const double shut = db (rms (out.l.data() + 1000, 9000));
    const double open = db (rms (out.l.data() + beat / 2 + 1000, 9000));
    CHECK (open > -50.0);
    CHECK (shut < open - 40.0);
}

TEST_CASE ("Session: with the song stopped the stutter still ticks at its tempo")
{
    Tone chopped = defaultTone ("clean-glass");
    chopped.set ("gate.on", 0.0f);
    chopped.chain.push_back (makeBlock (*findBlockType ("stutter"), chopped));
    chopped.set ("stutter.rate", 0.0f);
    const auto find = [&chopped] (const std::string&) -> const Tone* { return &chopped; };

    auto session = makeSession();
    session->loadSong (prepareSong (makeSong(), withSlots ({ "chopped" }), find, chains()));

    // Two beats at 120 bpm: about half of it should be chopped away.
    const auto out = run (*session, sine (220.0, sr, 2 * beat, 0.1f));
    int loudBlocks = 0, quietBlocks = 0;
    for (int pos = 0; pos + 1000 <= 2 * beat; pos += 1000)
        (db (rms (out.l.data() + pos, 1000)) > -45.0 ? loudBlocks : quietBlocks)++;
    CHECK (loudBlocks >= 20);
    CHECK (quietBlocks >= 20);
}
