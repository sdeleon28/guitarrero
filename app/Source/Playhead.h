#pragma once

#include <juce_events/juce_events.h>

#include "guitarrero/TakeRecorder.h"

#include "AudioHost.h"
#include "SongDocument.h"

/// Where the current song is played from: the transport, the range the player picked and
/// the loop round it, and recording the reference take as it plays.
///
/// Used from the message thread. Tells the screens when something changed through screens.
class Playhead final
{
public:
    Playhead (AudioHost& audioHost, SongDocument& document, juce::ChangeBroadcaster& screensToTell);

    // --- the transport ---------------------------------------------------------------------
    bool isPlaying() const noexcept;
    double position() const noexcept;

    /// Plays from where the playhead is, or stops. With a take armed, it counts in first: see play().
    void togglePlay();

    /// Plays from a beat. With a take armed it counts in for two bars first, starting that far
    /// before the beat, so the backing before it is heard and a click counts the beats before
    /// the song's start. What is recorded is the range if there is one (Play starts at the
    /// range then), or else the song from that beat on.
    void play (double fromBeat);
    void stop();

    static constexpr int countInBars = guitarrero::TakeRecorder::countInBars;

    /// A pad was tapped: starts playing from there, or while playing jumps there at the next bar line.
    void padTapped (double beat);

    // --- the range and the loop ----------------------------------------------------------------

    /// The stretch of the song the player picked: what holding a tone or a fade acts on, what a
    /// recording punches in and out of, and what the loop goes round. Empty for none. A new song
    /// starts with none.
    guitarrero::BeatRange range() const noexcept { return currentRange; }
    bool hasRange() const noexcept { return ! currentRange.isEmpty(); }

    /// Picks a stretch; an empty one clears it, and with it the loop. Picking another leaves
    /// the loop on or off as it was.
    void setRange (guitarrero::BeatRange range);

    /// Whether playback goes round the range. Only with a range.
    bool isLoopEnabled() const noexcept { return loopOn; }
    void setLoopEnabled (bool enabled);

    /// Moves the range its own length on or back, a bar at the least and in whole bars, to work
    /// through a song phrase by phrase. Cut short at the end of the song.
    bool stepRange (int direction);

    // --- recording the reference take ----------------------------------------------------------

    /// Arms recording the take: the guitar is written into it while the song plays, inside the
    /// take window, and the take is kept when the song stops or recording is turned off. Only
    /// while recording is allowed. Turned on while the song plays, it punches in at once (or at
    /// the range); see play() for starting from stopped.
    bool isTakeRecording() const noexcept { return takes.isArmed(); }
    void setTakeRecording (bool shouldRecord);

    /// Where the take is being written: the range punched into, or the song from where
    /// recording started. Only meaningful while recording.
    guitarrero::BeatRange takeWindow() const noexcept { return takes.window(); }

    /// The loop being recorded now, to draw its passes as they come; null when none is.
    std::shared_ptr<const guitarrero::LoopRecording> loopBeingRecorded() const noexcept { return takes.loopBeingRecorded(); }

    /// Recording is only allowed in playback: turned off, a recording under way is finished.
    void allowRecording (bool allowed);

    /// Finishes a recording under way, keeping what was recorded.
    void finishTake();

    guitarrero::TakeRecorder& recorder() noexcept { return takes; }

    // --- the song ---------------------------------------------------------------------------------

    /// A song was loaded into the session, which cleared the transport's loop: no range.
    void songLoaded() noexcept;

    /// The song was laid out again: the range is kept within it.
    void songLaidOut();

    /// Follows the transport; call regularly. A take is finished when the song stops.
    void tick();

private:
    void startTakeFrom (double beat);
    void rearmTake();
    void changed() { screens.sendChangeMessage(); }

    AudioHost& host;
    SongDocument& doc;
    juce::ChangeBroadcaster& screens;
    guitarrero::TakeRecorder takes;

    guitarrero::BeatRange currentRange;
    bool loopOn = false, recordingAllowed = false, wasPlaying = false;
};
