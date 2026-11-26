#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "AudioClip.h"
#include "SongGrid.h"
#include "TakePeaks.h"

namespace guitarrero
{

// --- Recording a loop --------------------------------------------------------------

/// Room for the passes of a loop being recorded: every time round the loop the
/// guitar goes into a take of its own, the length of the loop, with frame 0 on
/// the loop's first beat.
///
/// Made on the interface thread with room for a number of passes (a pass past
/// the last one is not kept), filled by the audio thread, and read on the
/// interface thread once the audio thread has let go of it. How many passes
/// have started, and each one's waveform, can be read while it records.
class LoopRecording
{
public:
    /// startFrame and frames are where the loop lies in the song, in frames at sampleRate.
    LoopRecording (BeatRange loop, std::int64_t startFrame, std::int64_t frames, double sampleRate, int maxPasses);

    BeatRange loop() const noexcept { return range; }
    std::int64_t numFrames() const noexcept { return frames; }
    int maxPasses() const noexcept { return capacity; }

    // --- audio thread ------------------------------------------------------

    /// The guitar arrived for a run of song frames. Frames inside the loop go to
    /// the current pass; frames a little before its start, at most lateBy, are
    /// the end of the previous pass arriving late (after the playhead came round)
    /// and go there. Real-time safe.
    void write (std::int64_t songFirstFrame, const float* samples, int numSamples, int lateBy) noexcept;

    /// The playhead jumped (round the loop, or anywhere else): the pass being
    /// recorded, if anything went into it, is over and the next one begins.
    void jumped() noexcept;

    // --- any thread ----------------------------------------------------------

    /// The pass being recorded now: 0 for the first. Can be maxPasses() once they are all used.
    int currentPass() const noexcept { return current.load (std::memory_order_relaxed); }

    /// A pass's waveform as it records.
    std::shared_ptr<const TakePeaks> peaksOf (int pass) const;

    // --- interface thread, once the audio thread has let go ---------------------

    /// Whether a pass went all the way round the loop, from its first frame to its last.
    bool isComplete (int pass) const noexcept;

    /// The passes that went all the way round, in order.
    std::vector<int> completePasses() const;

    /// A pass as a take of its own.
    std::shared_ptr<AudioClip> takeOf (int pass) const;

private:
    BeatRange range;
    std::int64_t start = 0, frames = 0;
    double rate = 48000.0;
    int capacity = 0;
    std::vector<float> audio;                         // capacity passes of frames each
    std::vector<std::shared_ptr<TakePeaks>> peaks;
    std::unique_ptr<std::atomic<std::int64_t>[]> first, last;   // per pass: the first and last frame written, -1 for none
    std::atomic<int> current { 0 };
};

// --- Takes to choose from ----------------------------------------------------------

/// A stretch of a take group played from one of its takes.
struct TakeSegment
{
    double start = 0.0, end = 0.0;
    int take = 0;
};

/// The takes recorded going round a loop, and which of them plays where: the
/// comp. The comp covers the whole range, in order, and is what the song's
/// reference take has in that range until the group is committed.
struct TakeGroup
{
    std::string id;                     // names its files: <id>-<n>.flac
    BeatRange range;
    std::vector<std::string> takes;     // the takes' files, in the order they were recorded
    std::vector<TakeSegment> comp;

    /// The take that plays at a beat of the range, or -1 outside it.
    int takeAt (double beat) const noexcept;

    /// The takes heard across a stretch, in the order they come.
    std::vector<int> takesIn (BeatRange stretch) const;

    /// Plays a take across a stretch (cut to the range); the rest of the comp is kept.
    void choose (BeatRange stretch, int take);
};

/// A song's take groups, kept as takes/takes.json beside its reference take.
struct SongTakes
{
    std::vector<TakeGroup> groups;
    int nextGroup = 1;                  // numbers the next group's id

    /// The group whose range a beat lies in, or -1.
    int groupAt (double beat) const noexcept;

    /// The groups whose range overlaps a stretch, from last to first.
    std::vector<int> groupsOverlapping (BeatRange stretch) const;

    /// Adds the takes of a loop recorded over a range: to the group with that very
    /// range if there is one, else to a new group. The newest take plays across the
    /// whole range. Returns the group's index.
    int addTakes (BeatRange range, int count);
};

std::string toJson (const SongTakes& takes);
bool parseSongTakes (const std::string& text, SongTakes& takes);

/// Writes a group's comp into the song's reference take, from its takes (each
/// with frame 0 on the range's first beat, at the take's own sample rate).
/// Where the comp goes from one take to the next, and at the ends of the range
/// where it meets the rest of the song, they are crossfaded over a few
/// milliseconds. A take that is missing, or at another sample rate, leaves its
/// stretches as they were. Returns false when nothing could be written.
bool renderComp (AudioClip& reference, const TakeGroup& group,
                 const std::vector<std::shared_ptr<const AudioClip>>& takes, double framesPerBeat);

/// Copies what the song's reference take (frame 0 on beat 0) holds across a stretch
/// onto another of the same length that starts at beat `to`, crossfaded over a few
/// milliseconds into what is there at either end. The two may overlap. Past the end
/// of the take the stretch is silence; a take too short for the copy grows to fit it.
/// Returns false when nothing could be written.
bool copyTakeStretch (AudioClip& reference, BeatRange from, double to, double framesPerBeat);

/// Silences a stretch of the song's reference take (frame 0 on beat 0), faded out
/// and back in over a few milliseconds at its ends. Returns false when the take
/// holds nothing there or is not a mono float one.
bool clearTakeStretch (AudioClip& reference, BeatRange stretch, double framesPerBeat);

} // namespace guitarrero
