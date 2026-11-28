#pragma once

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "Session.h"
#include "SongEdits.h"

namespace guitarrero
{

/// Records the dry guitar into the current song's reference take, or round a loop into
/// takes to choose from, and writes the groups of those takes into the reference take.
///
/// It works on the session and on the edits of the song being played, which it keeps
/// in step: what a recording leaves is one step to undo, the edits are marked as not
/// saved, and the groups a recording went over are settled as they sound. Used from the
/// message thread.
class TakeRecorder
{
public:
    static constexpr int maxLoopTakes = 16;                 // takes kept from one recording round a loop
    static constexpr double loopTakeSeconds = 6.0 * 60.0;   // and at most this much audio among them

    /// The edits are those of whatever song is current, for as long as the recorder is used.
    TakeRecorder (Session& sessionToUse, SongEdits& currentEdits) noexcept : session (sessionToUse), edits (currentEdits) {}

    /// Takes recorded round a loop, by file name, for the caller to write to disk. The
    /// groups that point at them and the reference take wait for the song to be saved.
    using NewClips = std::vector<std::pair<std::string, std::shared_ptr<const AudioClip>>>;
    std::function<void (const NewClips&)> onNewClips;

    bool isArmed() const noexcept { return armed; }

    /// Where the take is being written: the range punched into, or the song from where
    /// recording started. Only meaningful while armed.
    BeatRange window() const noexcept { return recordWindow; }

    /// The loop being recorded now; null when none is.
    std::shared_ptr<const LoopRecording> loopBeingRecorded() const noexcept { return loop; }

    /// Arms recording into a copy of the take, so the take as it was is there to undo to.
    /// With a range it punches into the range, and with the loop on as well each pass goes
    /// into a take of its own; without one it records from the playhead on.
    void arm (const Song& song, double sampleRate, BeatRange range, bool loopOn, double playhead);

    /// Stops recording. What was written is kept as one step to undo; when nothing was,
    /// the take goes back to what it was.
    void finish();

    /// Play was pressed while armed: records the range, or the song from a beat. Returns
    /// the beat to play from, two bars of count-in before it, with a click.
    double startFrom (double beat, const Song& song, BeatRange range);

    /// The playhead was sent back to a beat while recording the song from a point on: the
    /// recording takes in what is played from there too.
    void jumpedBackTo (double beat) noexcept;

    /// The playhead got this far; what is recorded counts up to the furthest it got.
    void reached (double beat) noexcept;

    static constexpr int countInBars = 2;

    // --- groups of takes ---------------------------------------------------------------

    /// Writes a group's comp into a copy of the reference take, which takes its place in the session.
    bool renderGroup (int index, const Song& song, double sampleRate);

    /// Settles a group as it sounds: the reference take keeps what it plays, and the group goes.
    void commitGroup (int index);

    /// Settles the groups that lie in a stretch, except one over keepingRange exactly.
    void commitGroupsOverlapping (BeatRange stretch, BeatRange keepingRange = {});

private:
    SongState stateNow() const;
    void keepLoopTakes (const LoopRecording& recorded);
    void setWindow (BeatRange window) noexcept;

    Session& session;
    SongEdits& edits;

    bool armed = false;
    SongState before;
    std::shared_ptr<LoopRecording> loop;
    BeatRange recordWindow;
    double reach = 0.0;
    Song songRecorded;                      // what a loop's group is written against when it ends
    double rateRecorded = 48000.0;
};

} // namespace guitarrero
