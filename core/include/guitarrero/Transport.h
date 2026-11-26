#pragma once

#include <atomic>
#include <limits>

#include "CommandQueue.h"
#include "SongGrid.h"
#include "Tempo.h"

namespace guitarrero
{

/// The playhead of the current song.
///
/// Control methods may be called from any thread and take effect at the start
/// of the audio thread's next block. The audio thread asks for the timeline in
/// spans: each span is a stretch of consecutive samples with no jump inside it,
/// so whoever renders audio never has to deal with a seek in the middle.
class Transport
{
public:
    /// Not real-time safe. Call before the audio starts and when the device changes.
    void prepare (double sampleRate) noexcept;

    // --- control, any thread ---------------------------------------------

    /// Loads a song's timing. Stops, returns to the start and clears the loop.
    void setSong (double bpm, double beatsPerBar, double lengthBeats) noexcept;

    /// Changes how long the song is without stopping it or moving the playhead, for a
    /// song laid out again while it plays. The loop and a waiting seek are kept inside it.
    void setLength (double lengthBeats) noexcept;

    /// Starts playing from a beat. A negative beat gives a silent run-up, which
    /// is how a song launched by an early program change lands on its downbeat.
    void play (double fromBeat) noexcept;

    /// Starts playing from where the playhead is.
    void play() noexcept;

    void stop() noexcept;

    /// Moves the playhead. While stopped it moves at once; while playing the
    /// jump waits for the next bar line so the band's count is never broken.
    /// A newer seek replaces one that is still waiting.
    void seek (double beat) noexcept;

    /// Sets the loop. While it is enabled, reaching its end from inside jumps
    /// back to its start. An empty range disables it.
    void setLoop (BeatRange range) noexcept;
    void setLoopEnabled (bool enabled) noexcept;

    // --- state, any thread -------------------------------------------------

    bool isPlaying() const noexcept { return playingNow.load (std::memory_order_relaxed); }
    double position() const noexcept { return positionNow.load (std::memory_order_relaxed); }

    /// Beat a waiting seek will jump to, or NaN when none is waiting.
    double pendingSeek() const noexcept { return pendingNow.load (std::memory_order_relaxed); }
    bool hasPendingSeek() const noexcept { return pendingSeek() == pendingSeek(); }

    BeatRange loop() const noexcept { return { loopStartNow.load (std::memory_order_relaxed), loopEndNow.load (std::memory_order_relaxed) }; }
    bool isLoopEnabled() const noexcept { return loopEnabledNow.load (std::memory_order_relaxed); }

    /// Counts the times a song played through to its end, so a listener can tell.
    int finishedCount() const noexcept { return finishedNow.load (std::memory_order_relaxed); }

    double bpm() const noexcept { return bpmNow.load (std::memory_order_relaxed); }

    // --- audio thread ------------------------------------------------------

    struct Span
    {
        int numSamples = 0;
        bool playing = false;
        double startBeat = 0.0;        // position of the first sample
        double beatsPerSample = 0.0;   // 0 while stopped
        bool discontinuity = false;    // this span does not follow on from the previous one
    };

    /// Applies queued commands. Call once at the start of each audio block.
    void beginBlock() noexcept;

    /// Returns the next span of at most maxSamples and moves the playhead past
    /// it. Call repeatedly until the block is covered. A span also ends at
    /// splitAtBeat when that beat lies ahead, so the caller can change something
    /// exactly there (a tone switch, say); pass NaN for no split. Real-time safe.
    Span advance (int maxSamples, double splitAtBeat = std::numeric_limits<double>::quiet_NaN()) noexcept;

    /// Where the playhead is right now, for the audio thread between spans.
    double audioPosition() const noexcept { return pos; }
    bool audioIsPlaying() const noexcept { return playing; }
    double audioBeatsPerSample() const noexcept { return tempo / (60.0 * sampleRate); }
    double audioBeatsPerBar() const noexcept { return barBeats; }

private:
    struct Command
    {
        enum class Type { setSong, setLength, play, playHere, stop, seek, setLoop, setLoopEnabled } type;
        double a = 0.0, b = 0.0, c = 0.0;
    };

    void apply (const Command& command) noexcept;
    void publish() noexcept;
    void jumpTo (double beat) noexcept;
    double clampToSong (double beat) const noexcept;
    bool loopActive() const noexcept { return loopEnabled && loopEnd > loopStart; }

    CommandQueue<Command> commands;

    // Audio thread state
    double sampleRate = 48000.0;
    double tempo = defaultTempo, barBeats = 4.0, lengthBeats = 0.0;
    double pos = 0.0;
    bool playing = false;
    bool pendingJump = false;       // the next span starts after a jump
    bool seekWaiting = false;
    double seekTarget = 0.0, seekAt = 0.0;
    double loopStart = 0.0, loopEnd = 0.0;
    bool loopEnabled = false;
    int finished = 0;

    // Published copies for other threads
    std::atomic<bool> playingNow { false }, loopEnabledNow { false };
    std::atomic<double> positionNow { 0.0 }, bpmNow { defaultTempo };
    std::atomic<double> pendingNow { std::numeric_limits<double>::quiet_NaN() };
    std::atomic<double> loopStartNow { 0.0 }, loopEndNow { 0.0 };
    std::atomic<int> finishedNow { 0 };
};

} // namespace guitarrero
