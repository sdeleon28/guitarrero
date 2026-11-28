#include "guitarrero/TakeRecorder.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace guitarrero
{

SongState TakeRecorder::stateNow() const
{
    return { edits.data, session.take(), edits.takeAvailable, edits.takes };
}

void TakeRecorder::setWindow (BeatRange window) noexcept
{
    recordWindow = window;
    reach = window.start;
    session.setTakeWindow (window);
}

void TakeRecorder::arm (const Song& song, double sampleRate, BeatRange range, bool loopOn, double playhead)
{
    if (armed)
        return;

    songRecorded = song;
    rateRecorded = sampleRate;
    const auto needed = (size_t) ((song.secondsAt (song.lengthBeats) + 2.0) * sampleRate);

    // Record over a copy of the existing take where it can be reused, so a section can be
    // redone, and the take as it was is still there to undo to.
    before = stateNow();
    auto take = session.take();
    if (take == nullptr || ! take->isFloat() || take->channels != 1 || std::abs (take->sampleRate - sampleRate) > 0.5)
    {
        take = std::make_shared<AudioClip>();
        take->sampleRate = sampleRate;
        take->pcmFloat.assign (needed, 0.0f);
    }
    else
    {
        take = std::make_shared<AudioClip> (*take);
        if (take->pcmFloat.size() < needed)
            take->pcmFloat.resize (needed, 0.0f);
    }

    // With the loop on, the passes go into takes of their own, as many as there is room for.
    if (loopOn && ! range.isEmpty())
    {
        const double framesPerBeat = sampleRate * 60.0 / song.bpm;
        const auto startFrame = std::llround (range.start * framesPerBeat);
        const auto frames = std::max<std::int64_t> (1, std::llround (range.end * framesPerBeat) - startFrame);
        const int room = std::clamp ((int) (loopTakeSeconds * sampleRate / (double) frames), 1, maxLoopTakes);
        loop = std::make_shared<LoopRecording> (range, startFrame, frames, sampleRate, room);
        session.setLoopRecording (loop);
    }

    // Armed while playing it punches in now, or at the range; from stopped, Play sets where.
    setWindow (! range.isEmpty() ? range : BeatRange { std::max (0.0, playhead), std::numeric_limits<double>::infinity() });
    session.setTake (take);
    session.takeWasWritten();
    session.setTakeRecording (true);
    armed = true;
}

void TakeRecorder::finish()
{
    if (! armed)
        return;
    armed = false;

    session.setTakeRecording (false);
    session.setCountInClick (false);
    const bool written = session.takeWasWritten();

    if (loop != nullptr)
    {
        // Once the session lets go of it (after the block it is in), the passes are ours to read.
        const auto recorded = loop;
        session.setLoopRecording (nullptr);
        loop.reset();
        keepLoopTakes (*recorded);
        return;
    }

    if (! written)
    {
        session.setTake (before.take);      // nothing was recorded into the copy
        before = {};
        return;
    }

    // Groups the recording went over are settled as they sound now, the new playing in them.
    edits.history.push (std::move (before));
    before = {};
    commitGroupsOverlapping ({ recordWindow.start, std::min (recordWindow.end, reach) });
    edits.takeAvailable = true;
    edits.takeDirty = true;
}

void TakeRecorder::keepLoopTakes (const LoopRecording& recorded)
{
    const auto passes = recorded.completePasses();
    if (passes.empty())
    {
        session.setTake (before.take);
        before = {};
        return;
    }
    edits.history.push (std::move (before));
    before = {};

    // A group over another stretch that this loop overlaps is settled first.
    const auto range = recorded.loop();
    commitGroupsOverlapping (range, range);

    const int index = edits.takes.addTakes (range, (int) passes.size());
    const auto& group = edits.takes.groups[(size_t) index];
    const size_t firstNew = group.takes.size() - passes.size();

    NewClips fresh;
    for (size_t i = 0; i < passes.size(); ++i)
    {
        const auto& file = group.takes[firstNew + i];
        const std::shared_ptr<const AudioClip> clip = recorded.takeOf (passes[i]);
        edits.clips[file] = clip;
        edits.peaks[file] = TakePeaks::of (*clip);
        edits.knownClips.insert (file);
        fresh.emplace_back (file, clip);
    }

    renderGroup (index, songRecorded, rateRecorded);
    edits.takeAvailable = true;
    edits.takeDirty = edits.takesDirty = true;

    if (onNewClips)
        onNewClips (fresh);
}

double TakeRecorder::startFrom (double beat, const Song& song, BeatRange range)
{
    beat = std::clamp (beat, 0.0, song.lengthBeats);
    setWindow (! range.isEmpty() ? range : BeatRange { beat, std::numeric_limits<double>::infinity() });
    session.setCountInClick (true);
    return beat - countInBars * song.beatsPerBar();
}

void TakeRecorder::jumpedBackTo (double beat) noexcept
{
    if (armed && std::isinf (recordWindow.end) && beat < recordWindow.start)
        setWindow ({ beat, recordWindow.end });
}

void TakeRecorder::reached (double beat) noexcept
{
    if (armed)
        reach = std::max (reach, beat);
}

// --- groups of takes ---------------------------------------------------------------

bool TakeRecorder::renderGroup (int index, const Song& song, double sampleRate)
{
    if (index < 0 || index >= (int) edits.takes.groups.size())
        return false;
    const auto& group = edits.takes.groups[(size_t) index];

    // Into a copy, which then takes the place of the take being played.
    const auto playing = session.take();
    auto next = std::make_shared<AudioClip>();
    if (playing != nullptr && playing->isFloat() && playing->channels == 1)
    {
        *next = *playing;
    }
    else
    {
        next->sampleRate = sampleRate;
        next->pcmFloat.assign ((size_t) ((song.secondsAt (song.lengthBeats) + 2.0) * next->sampleRate), 0.0f);
    }

    std::vector<std::shared_ptr<const AudioClip>> takes;
    for (const auto& file : group.takes)
    {
        const auto found = edits.clips.find (file);
        takes.push_back (found != edits.clips.end() ? found->second : nullptr);
    }
    if (! renderComp (*next, group, takes, next->sampleRate * 60.0 / song.bpm))
        return false;
    session.setTake (next);
    return true;
}

void TakeRecorder::commitGroup (int index)
{
    if (index < 0 || index >= (int) edits.takes.groups.size())
        return;

    // The reference take already has the chosen takes in it; the rest go when the song is
    // saved, unless the commit is undone first.
    edits.takes.groups.erase (edits.takes.groups.begin() + index);
    edits.takesDirty = true;
}

void TakeRecorder::commitGroupsOverlapping (BeatRange stretch, BeatRange keepingRange)
{
    // From last to first, so the indexes still hold as groups go.
    for (const int index : edits.takes.groupsOverlapping (stretch))
    {
        const auto& range = edits.takes.groups[(size_t) index].range;
        const bool same = std::abs (range.start - keepingRange.start) < 1.0e-6 && std::abs (range.end - keepingRange.end) < 1.0e-6;
        if (! same)
            commitGroup (index);
    }
}

} // namespace guitarrero
