#include "TestFramework.h"
#include "TestHelpers.h"

#include <memory>
#include <vector>

#include "guitarrero/Session.h"
#include "guitarrero/Takes.h"

using namespace guitarrero;

namespace
{
    constexpr double sr = 48000.0;
    constexpr int beat = 24000;     // frames per beat at 120 bpm

    /// An input in which every sample says where it is.
    std::vector<float> signature (int numSamples, int offset = 0)
    {
        std::vector<float> out ((size_t) numSamples);
        for (int i = 0; i < numSamples; ++i)
            out[(size_t) i] = 1.0e-6f * (float) (offset + i + 1);
        return out;
    }

    std::shared_ptr<const AudioClip> flat (int frames, float value)
    {
        auto clip = std::make_shared<AudioClip>();
        clip->sampleRate = sr;
        clip->pcmFloat.assign ((size_t) frames, value);
        return clip;
    }

    TakeGroup groupOf (BeatRange range, int takes)
    {
        SongTakes song;
        song.addTakes (range, takes);
        return song.groups.front();
    }
}

// --- LoopRecording -------------------------------------------------------------------------

TEST_CASE ("LoopRecording: each time round the loop the guitar goes into a take of its own")
{
    // A loop of 1000 frames starting at song frame 5000, written as the session would: a run-up, then round twice and a bit.
    LoopRecording loop ({ 1.0, 2.0 }, 5000, 1000, sr, 4);
    const auto in = signature (10000);

    loop.write (4000, in.data(), 1000, 0);          // the count-in, before the loop: kept nowhere
    CHECK (loop.currentPass() == 0);
    loop.write (5000, in.data() + 1000, 1000, 0);   // the first pass
    loop.jumped();
    CHECK (loop.currentPass() == 1);
    loop.write (5000, in.data() + 2000, 1000, 0);   // the second
    loop.jumped();
    loop.write (5000, in.data() + 3000, 400, 0);    // a third, stopped partway
    CHECK (loop.currentPass() == 2);

    CHECK (loop.isComplete (0));
    CHECK (loop.isComplete (1));
    CHECK (! loop.isComplete (2));
    CHECK (! loop.isComplete (3));
    CHECK ((loop.completePasses() == std::vector<int> { 0, 1 }));

    const auto second = loop.takeOf (1);
    REQUIRE (second != nullptr);
    CHECK (second->numFrames() == 1000);
    CHECK (second->sampleRate == sr);
    CHECK (second->pcmFloat[0] == in[2000]);
    CHECK (second->pcmFloat[999] == in[2999]);
    CHECK (loop.takeOf (0)->pcmFloat[0] == in[1000]);

    // Each pass's waveform is there while it records.
    CHECK_NEAR (loop.peaksOf (2)->peakBetween (0, 400), in[3399], 1e-9);
    CHECK (loop.peaksOf (2)->peakBetween (512, 1000) == 0.0f);
    CHECK (loop.peaksOf (9) == nullptr);
}

TEST_CASE ("LoopRecording: the end of a pass that arrives late, after the playhead came round, still belongs to it")
{
    LoopRecording loop ({ 1.0, 2.0 }, 5000, 1000, sr, 4);
    const auto in = signature (3000);
    constexpr int late = 30;

    // Round-trip latency: the playhead's frame minus the latency is where the guitar belongs.
    loop.write (5000 - late, in.data(), 1000, late);            // the pass but its last 30 frames
    CHECK (! loop.isComplete (0));
    loop.jumped();
    loop.write (5000 - late, in.data() + 1000, 1000, late);     // its last 30 frames, and the next pass
    CHECK (loop.isComplete (0));
    CHECK (loop.takeOf (0)->pcmFloat[0] == in[late]);
    CHECK (loop.takeOf (0)->pcmFloat[999] == in[1000 + late - 1]);
    CHECK (loop.takeOf (1)->pcmFloat[0] == in[1000 + late]);
}

TEST_CASE ("LoopRecording: a pass started partway round, or past the last one there is room for, is not kept")
{
    LoopRecording loop ({ 1.0, 2.0 }, 5000, 1000, sr, 2);
    const auto in = signature (1000);
    loop.write (5500, in.data(), 500, 0);       // recording turned on halfway round
    loop.jumped();
    loop.write (5000, in.data(), 1000, 0);
    loop.jumped();
    CHECK (loop.currentPass() == 2);
    loop.write (5000, in.data(), 1000, 0);      // no room: dropped
    loop.jumped();
    CHECK (loop.currentPass() == 2);
    CHECK (loop.completePasses() == std::vector<int> { 1 });

    // A jump before anything went into a pass does not use one up.
    LoopRecording fresh ({ 1.0, 2.0 }, 5000, 1000, sr, 2);
    fresh.jumped();
    CHECK (fresh.currentPass() == 0);
}

TEST_CASE ("Session: going round a loop while recording fills a take per pass and leaves the reference take alone")
{
    Session session;
    session.prepare (sr, 128);
    Song song;
    song.id = "s";
    song.bpm = 120.0;
    song.lengthBeats = 32.0;
    song.sections.push_back ({ "All", 0.0, 0x808080 });
    session.loadSong (prepareSong (song, {}, [] (const std::string&) -> const Tone* { return nullptr; }, nullptr));

    auto reference = std::make_shared<AudioClip>();
    reference->pcmFloat.assign ((size_t) (8 * beat), 0.25f);
    session.setTake (reference);

    auto loop = std::make_shared<LoopRecording> (BeatRange { 2.0, 4.0 }, 2 * beat, 2 * beat, sr, 8);
    session.setLoopRecording (loop);
    session.setTakeRecording (true);
    session.transport().setLoop ({ 2.0, 4.0 });
    session.transport().setLoopEnabled (true);
    session.transport().play (0.0);

    // Two beats of run-up, then round the two-beat loop three times and a half.
    const int total = 2 * beat + 7 * beat;
    const auto in = signature (total);
    std::vector<float> l ((size_t) total), r ((size_t) total);
    for (int pos = 0; pos < total; pos += 128)
        session.process (in.data() + pos, l.data() + pos, r.data() + pos, std::min (128, total - pos));

    session.setTakeRecording (false);
    session.setLoopRecording (nullptr);
    CHECK ((loop->completePasses() == std::vector<int> { 0, 1, 2 }));
    CHECK (loop->takeOf (0)->pcmFloat[0] == in[(size_t) (2 * beat)]);
    CHECK (loop->takeOf (1)->pcmFloat[0] == in[(size_t) (4 * beat)]);
    CHECK (loop->takeOf (2)->pcmFloat[(size_t) beat] == in[(size_t) (7 * beat)]);

    bool untouched = true;
    for (float s : reference->pcmFloat)
        untouched = untouched && s == 0.25f;
    CHECK (untouched);
}

// --- Take groups ----------------------------------------------------------------------------

TEST_CASE ("Takes: a loop's takes make a group, and the newest plays across it")
{
    SongTakes song;
    CHECK ((song.addTakes ({ 8.0, 16.0 }, 3) == 0));
    const auto& group = song.groups[0];
    CHECK (group.id == "loop-1");
    CHECK ((group.takes == std::vector<std::string> { "loop-1-1.flac", "loop-1-2.flac", "loop-1-3.flac" }));
    CHECK (group.takeAt (8.0) == 2);
    CHECK (group.takeAt (15.9) == 2);
    CHECK (group.takeAt (16.0) == -1);

    // The same loop again: more takes in the same group, the newest playing.
    CHECK ((song.addTakes ({ 8.0, 16.0 }, 2) == 0));
    CHECK (song.groups[0].takes.size() == 5);
    CHECK (song.groups[0].takes.back() == "loop-1-5.flac");
    CHECK (song.groups[0].takeAt (12.0) == 4);

    // Another loop is another group.
    CHECK ((song.addTakes ({ 24.0, 32.0 }, 1) == 1));
    CHECK (song.groups[1].id == "loop-2");
    CHECK (song.groupAt (10.0) == 0);
    CHECK (song.groupAt (25.0) == 1);
    CHECK (song.groupAt (20.0) == -1);
    CHECK ((song.groupsOverlapping ({ 0.0, 32.0 }) == std::vector<int> { 1, 0 }));
    CHECK ((song.groupsOverlapping ({ 16.0, 24.0 }).empty()));
    CHECK ((song.groupsOverlapping ({ 15.0, 17.0 }) == std::vector<int> { 0 }));
}

TEST_CASE ("Takes: choosing a take for a stretch keeps the rest of the comp, and neighbours that match join up")
{
    auto group = groupOf ({ 0.0, 16.0 }, 3);
    group.choose ({ 4.0, 8.0 }, 0);
    CHECK ((group.takesIn ({ 0.0, 16.0 }) == std::vector<int> { 2, 0, 2 }));
    CHECK (group.takeAt (3.9) == 2);
    CHECK (group.takeAt (4.0) == 0);
    CHECK (group.takeAt (8.0) == 2);

    group.choose ({ 8.0, 12.0 }, 0);
    REQUIRE (group.comp.size() == 3);
    CHECK (group.comp[1].start == 4.0);
    CHECK (group.comp[1].end == 12.0);

    // The whole range at once, a stretch cut to the range, and choices that make no sense.
    group.choose ({ -4.0, 2.0 }, 1);
    CHECK (group.takeAt (0.0) == 1);
    CHECK (group.takeAt (2.0) == 2);
    group.choose ({ 0.0, 16.0 }, 1);
    REQUIRE (group.comp.size() == 1);
    CHECK (group.takeAt (10.0) == 1);
    group.choose ({ 0.0, 4.0 }, 7);
    group.choose ({ 20.0, 24.0 }, 0);
    CHECK (group.comp.size() == 1);
}

TEST_CASE ("Takes: the groups survive being written and read back, and bad entries are dropped")
{
    SongTakes song;
    song.addTakes ({ 8.0, 16.0 }, 3);
    song.groups[0].choose ({ 12.0, 16.0 }, 0);
    song.addTakes ({ 20.0, 24.0 }, 1);

    SongTakes back;
    REQUIRE (parseSongTakes (toJson (song), back));
    CHECK (back.nextGroup == 3);
    REQUIRE (back.groups.size() == 2);
    CHECK (back.groups[0].id == "loop-1");
    CHECK (back.groups[0].range.start == 8.0);
    CHECK (back.groups[0].takes.size() == 3);
    CHECK ((back.groups[0].takesIn ({ 8.0, 16.0 }) == std::vector<int> { 2, 0 }));
    CHECK (back.groups[1].takeAt (21.0) == 0);

    SongTakes odd;
    REQUIRE (parseSongTakes (R"({ "groups": [
        { "id": "a", "start": 4, "end": 2, "takes": ["a-1.flac"] },
        { "id": "b", "start": 0, "end": 4, "takes": [] },
        { "id": "c", "start": 0, "end": 4, "takes": ["c-1.flac", "c-2.flac"], "comp": [[0, 2, 9], [2, 4, 0], "nonsense"] }
    ] })", odd));
    REQUIRE (odd.groups.size() == 1);
    CHECK (odd.groups[0].takeAt (1.0) == 1);        // a take that is not there leaves the newest
    CHECK (odd.groups[0].takeAt (3.0) == 0);
    CHECK (! parseSongTakes ("not json", odd));
}

// --- Rendering -------------------------------------------------------------------------------

TEST_CASE ("Takes: a comp is written into the reference take, crossfaded where takes meet and at its ends")
{
    AudioClip reference;
    reference.pcmFloat.assign ((size_t) (8 * beat), 0.5f);
    auto group = groupOf ({ 2.0, 6.0 }, 2);
    group.choose ({ 4.0, 6.0 }, 0);                 // take 2 for beats 2 to 4, take 1 for 4 to 6
    const std::vector<std::shared_ptr<const AudioClip>> takes { flat (4 * beat, 0.1f), flat (4 * beat, 0.9f) };
    REQUIRE (renderComp (reference, group, takes, beat));
    const auto& t = reference.pcmFloat;
    constexpr int fade = 240;

    // Outside the range, the song as it was; inside, each take where the comp has it.
    CHECK (t[(size_t) (2 * beat - 1)] == 0.5f);
    CHECK (t[(size_t) (6 * beat)] == 0.5f);
    CHECK (t[(size_t) (3 * beat)] == 0.9f);
    CHECK (t[(size_t) (5 * beat)] == 0.1f);

    // At the ends, from the song into the take and back; where they meet, from one take to the other.
    CHECK (t[(size_t) (2 * beat)] > 0.5f);
    CHECK (t[(size_t) (2 * beat)] < 0.52f);
    CHECK (t[(size_t) (2 * beat + fade)] == 0.9f);
    CHECK_NEAR (t[(size_t) (4 * beat)], 0.5, 0.01);
    CHECK (t[(size_t) (4 * beat - fade / 2 - 1)] == 0.9f);
    CHECK (t[(size_t) (4 * beat + fade / 2)] == 0.1f);
    CHECK (t[(size_t) (6 * beat - 1)] > 0.48f);

    // A take that is missing, or at another rate, leaves its stretches alone; with none usable nothing is written.
    AudioClip again;
    again.pcmFloat.assign ((size_t) (8 * beat), 0.5f);
    auto other = std::make_shared<AudioClip>();
    other->sampleRate = 44100.0;
    other->pcmFloat.assign ((size_t) (4 * beat), 0.3f);
    REQUIRE (renderComp (again, group, { nullptr, flat (4 * beat, 0.9f) }, beat));
    CHECK (again.pcmFloat[(size_t) (5 * beat)] == 0.5f);
    CHECK ((! renderComp (again, group, { other, nullptr }, beat)));

    // A reference take too short for the range grows to fit it.
    AudioClip shorter;
    shorter.pcmFloat.assign ((size_t) beat, 0.0f);
    REQUIRE (renderComp (shorter, group, takes, beat));
    CHECK (shorter.pcmFloat.size() == (size_t) (6 * beat));
    CHECK (shorter.pcmFloat[(size_t) (3 * beat)] == 0.9f);
}

TEST_CASE ("Takes: a stretch of the reference take is copied onto another, crossfaded at its ends")
{
    const double beat = 4800.0;     // frames per beat at 48 kHz and 600 bpm, to keep things short
    const auto fade = (std::int64_t) std::llround (0.005 * 48000.0);

    // Beats 0-2 hold 0.9, beats 2-8 hold 0.5.
    AudioClip take;
    take.pcmFloat.assign ((size_t) (8 * beat), 0.5f);
    std::fill (take.pcmFloat.begin(), take.pcmFloat.begin() + (std::ptrdiff_t) (2 * beat), 0.9f);

    REQUIRE (copyTakeStretch (take, { 0.0, 2.0 }, 4.0, beat));
    const auto& t = take.pcmFloat;
    CHECK (t.size() == (size_t) (8 * beat));
    CHECK (t[(size_t) (5 * beat)] == 0.9f);                     // the copy
    CHECK (t[(size_t) (1 * beat)] == 0.9f);                     // the source, untouched
    CHECK (t[(size_t) (3 * beat)] == 0.5f);                     // around it as it was
    CHECK (t[(size_t) (7 * beat)] == 0.5f);
    CHECK (t[(size_t) (4 * beat)] > 0.5f);                      // faded in from the song...
    CHECK (t[(size_t) (4 * beat)] < 0.52f);
    CHECK (t[(size_t) (4 * beat + fade)] == 0.9f);
    CHECK (t[(size_t) (6 * beat - 1)] > 0.5f);                  // ...and back out to it
    CHECK (t[(size_t) (6 * beat - 1)] < 0.52f);
    CHECK (t[(size_t) (6 * beat)] == 0.5f);

    // Overlapping its source, the copy reads the source as it was.
    AudioClip ramp;
    for (int i = 0; i < 8; ++i)
        ramp.pcmFloat.insert (ramp.pcmFloat.end(), (size_t) beat, 0.1f * (float) i);
    REQUIRE (copyTakeStretch (ramp, { 0.0, 4.0 }, 2.0, beat));
    CHECK_NEAR (ramp.pcmFloat[(size_t) (3.5 * beat)], 0.1, 1.0e-6);
    CHECK_NEAR (ramp.pcmFloat[(size_t) (5.5 * beat)], 0.3, 1.0e-6);
    CHECK_NEAR (ramp.pcmFloat[(size_t) (6.5 * beat)], 0.6, 1.0e-6);

    // Past the end of the take the copy carries silence, and the take grows to fit it.
    AudioClip shorter;
    shorter.pcmFloat.assign ((size_t) (3 * beat), 0.7f);
    REQUIRE (copyTakeStretch (shorter, { 2.0, 4.0 }, 6.0, beat));
    CHECK (shorter.pcmFloat.size() == (size_t) (8 * beat));
    CHECK (shorter.pcmFloat[(size_t) (6.5 * beat)] == 0.7f);
    CHECK (shorter.pcmFloat[(size_t) (7.5 * beat)] == 0.0f);

    // An empty stretch, or a take that is not a mono float one, is left alone.
    CHECK ((! copyTakeStretch (take, { 3.0, 3.0 }, 5.0, beat)));
    AudioClip stereo;
    stereo.channels = 2;
    stereo.pcmFloat.assign ((size_t) (16 * beat), 0.0f);
    CHECK ((! copyTakeStretch (stereo, { 0.0, 2.0 }, 4.0, beat)));
}

TEST_CASE ("Takes: a stretch of the reference take is cleared, faded out and back in at its ends")
{
    const double beat = 4800.0;
    const auto fade = (std::int64_t) std::llround (0.005 * 48000.0);
    AudioClip take;
    take.pcmFloat.assign ((size_t) (8 * beat), 0.5f);

    REQUIRE (clearTakeStretch (take, { 2.0, 4.0 }, beat));
    const auto& t = take.pcmFloat;
    CHECK (t.size() == (size_t) (8 * beat));
    CHECK (t[(size_t) (3 * beat)] == 0.0f);
    CHECK (t[(size_t) (1 * beat)] == 0.5f);
    CHECK (t[(size_t) (5 * beat)] == 0.5f);
    CHECK (t[(size_t) (2 * beat)] > 0.48f);                      // faded out...
    CHECK (t[(size_t) (2 * beat + fade)] == 0.0f);
    CHECK (t[(size_t) (4 * beat - 1)] > 0.48f);                  // ...and back in
    CHECK (t[(size_t) (4 * beat - 1)] < 0.5f);

    // Past the end of the take there is nothing to clear.
    CHECK ((! clearTakeStretch (take, { 9.0, 10.0 }, beat)));
}
