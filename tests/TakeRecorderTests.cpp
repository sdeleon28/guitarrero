#include "TestFramework.h"
#include "TestHelpers.h"

#include <cmath>

#include "guitarrero/TakeRecorder.h"

using namespace guitarrero;
using namespace helpers;

namespace
{
    constexpr double sr = 48000.0;
    constexpr int blockSize = 128;

    /// A session playing a sixteen beat song at 120 bpm (eight seconds) through a clean tone.
    struct Rig
    {
        Rig()
        {
            tone = defaultTone ("clean-glass");
            tone.id = "clean";
            song.id = "song";
            song.bpm = 120.0;
            song.lengthBeats = 16.0;
            song.sections.push_back ({ "All", 0.0, 0x808080 });
            edits.data.slots.push_back ({ "clean", 1.0f });
            session.prepare (sr, blockSize);
            session.loadSong (prepareSong (song, edits.data, [this] (const std::string&) { return &tone; },
                                           freshChains (resources(), sr)));
        }

        /// Plays the guitar, a steady tone, for a while.
        void play (double seconds)
        {
            std::vector<float> in ((size_t) blockSize), l ((size_t) blockSize), r ((size_t) blockSize);
            for (int b = 0; b < (int) (seconds * sr / blockSize); ++b)
            {
                for (int i = 0; i < blockSize; ++i)
                    in[(size_t) i] = 0.3f * (float) std::sin (0.05 * (b * blockSize + i));
                session.process (in.data(), l.data(), r.data(), blockSize);
                recorder.reached (session.transport().position());
            }
        }

        Tone tone;
        Song song;
        SongEdits edits;
        Session session;
        TakeRecorder recorder { session, edits };
    };

    float level (const AudioClip& clip, double fromSecond, double toSecond)
    {
        float peakLevel = 0.0f;
        for (auto i = (size_t) (fromSecond * clip.sampleRate); i < (size_t) (toSecond * clip.sampleRate) && i < clip.pcmFloat.size(); ++i)
            peakLevel = std::max (peakLevel, std::fabs (clip.pcmFloat[i]));
        return peakLevel;
    }
}

TEST_CASE ("TakeRecorder: what is played is kept in a copy of the take, as one step to undo")
{
    Rig rig;
    const auto before = std::make_shared<AudioClip>();
    before->sampleRate = sr;
    before->pcmFloat.assign ((size_t) (10.0 * sr), 0.0f);
    rig.session.setTake (before);

    rig.recorder.arm (rig.song, sr, {}, false, 0.0);
    CHECK (rig.recorder.isArmed());
    CHECK (rig.session.take() != before);

    // Play counts in for two bars before the beat.
    const double from = rig.recorder.startFrom (4.0, rig.song, {});
    CHECK (from == 4.0 - 2 * rig.song.beatsPerBar());
    CHECK (rig.recorder.window().start == 4.0);
    rig.session.transport().play (from);
    rig.play (6.0);
    rig.recorder.finish();

    CHECK (! rig.recorder.isArmed());
    CHECK (rig.edits.takeAvailable);
    CHECK (rig.edits.takeDirty);
    REQUIRE (rig.edits.history.canUndo());
    CHECK (rig.edits.history.undo ({}).take == before);

    const auto take = rig.session.take();
    REQUIRE (take != nullptr);
    CHECK (level (*take, 0.0, 1.9) == 0.0f);        // before beat 4 nothing was written
    CHECK (level (*take, 2.1, 3.9) > 0.1f);
    CHECK (level (*before, 0.0, 10.0) == 0.0f);     // and the take as it was is untouched
}

TEST_CASE ("TakeRecorder: armed and let go without playing, nothing changes")
{
    Rig rig;
    const auto before = std::make_shared<AudioClip>();
    rig.session.setTake (before);
    rig.recorder.arm (rig.song, sr, {}, false, 0.0);
    rig.recorder.finish();
    CHECK (rig.session.take() == before);
    CHECK (! rig.edits.history.canUndo());
    CHECK (! rig.edits.dirty());
}

TEST_CASE ("TakeRecorder: going back while recording the song from a point records from there too")
{
    Rig rig;
    rig.recorder.arm (rig.song, sr, {}, false, 8.0);
    CHECK (rig.recorder.window().start == 8.0);
    rig.recorder.jumpedBackTo (4.0);
    CHECK (rig.recorder.window().start == 4.0);
    rig.recorder.jumpedBackTo (6.0);
    CHECK (rig.recorder.window().start == 4.0);
    rig.recorder.finish();

    // Punched into a range, the range is what is recorded.
    rig.recorder.arm (rig.song, sr, { 8.0, 12.0 }, false, 0.0);
    rig.recorder.jumpedBackTo (4.0);
    CHECK (rig.recorder.window().start == 8.0);
    CHECK (rig.recorder.window().end == 12.0);
}

TEST_CASE ("TakeRecorder: going round a loop, each full pass is a take of its own, written into the reference take")
{
    Rig rig;
    const BeatRange range { 4.0, 8.0 };     // two seconds
    TakeRecorder::NewClips written;
    rig.recorder.onNewClips = [&written] (const TakeRecorder::NewClips& fresh) { written = fresh; };

    rig.recorder.arm (rig.song, sr, range, true, 0.0);
    REQUIRE (rig.recorder.loopBeingRecorded() != nullptr);
    rig.session.transport().setLoop (range);
    rig.session.transport().setLoopEnabled (true);
    rig.session.transport().play (range.start);
    rig.play (5.0);                         // two passes round, and half of a third
    rig.recorder.finish();

    CHECK (rig.recorder.loopBeingRecorded() == nullptr);
    REQUIRE (rig.edits.takes.groups.size() == 1);
    const auto& group = rig.edits.takes.groups.front();
    CHECK (group.range.start == range.start);
    CHECK (group.takes.size() == 2);
    CHECK (written.size() == 2);
    for (const auto& file : group.takes)
    {
        CHECK (rig.edits.clips.count (file) == 1);
        CHECK (rig.edits.peaks.count (file) == 1);
        CHECK (rig.edits.knownClips.count (file) == 1);
    }
    CHECK (rig.edits.takeDirty);
    CHECK (rig.edits.takesDirty);
    CHECK (rig.edits.history.canUndo());

    // The newest take plays across the range, in the reference take.
    const auto take = rig.session.take();
    REQUIRE (take != nullptr);
    CHECK (level (*take, 2.1, 3.9) > 0.1f);
    CHECK (level (*take, 0.0, 1.9) == 0.0f);
}

TEST_CASE ("TakeRecorder: groups in a stretch are settled, all but one over a range kept")
{
    Rig rig;
    rig.edits.takes.addTakes ({ 0.0, 4.0 }, 1);
    rig.edits.takes.addTakes ({ 4.0, 8.0 }, 1);
    rig.edits.takes.addTakes ({ 12.0, 16.0 }, 1);

    rig.recorder.commitGroupsOverlapping ({ 2.0, 6.0 }, { 4.0, 8.0 });
    REQUIRE (rig.edits.takes.groups.size() == 2);
    CHECK (rig.edits.takes.groups[0].range.start == 4.0);
    CHECK (rig.edits.takesDirty);

    rig.recorder.commitGroup (0);
    CHECK (rig.edits.takes.groups.size() == 1);
    rig.recorder.commitGroup (5);                   // past the end, nothing
    CHECK (rig.edits.takes.groups.size() == 1);
}
