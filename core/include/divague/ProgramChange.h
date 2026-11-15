#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

namespace divague
{

/// Which song of the active setlist a MIDI program change launches.
///
/// explicitPrograms holds, for every song of the setlist in order, the program
/// change it was given (1..127) or 0 when it has none. A song with a program of
/// its own answers only to that; a song without one answers to its position in
/// the setlist, the first song being program 1. When two songs share a program
/// the earlier one wins. Returns the song's position, or -1 when nothing
/// answers. Program 0 never launches a song: it means stop.
int songForProgram (const std::vector<int>& explicitPrograms, int program) noexcept;

/// Whether a MIDI channel (1..16) is one the app listens to for program
/// changes. channelMask has bit 0 for channel 1 and so on; 0 means every channel.
bool listensToChannel (std::uint32_t channelMask, int channel) noexcept;

/// Measures how a program change lines up with the band's click.
///
/// The rig that sends the program change plays a click. Fed into a spare
/// interface input, the click tells the app where the beat really is: the meter
/// listens to it all the time, finds the run of clicks a program change
/// belongs to, fits a grid to that run, and reports how long after the run's
/// first click the program change arrived. A program change sent together
/// with the first click arrives a little late, and that lateness is the number
/// to move it earlier by in the master session, or for the app to make up for.
///
/// Because the meter is already listening when the program change arrives, it
/// can tell "late by 160 ms" from "440 ms early" at 100 bpm, which the gap to
/// the next click alone cannot.
///
/// arm() may be called from any thread (the MIDI callback); process() runs on
/// the audio thread and is real-time safe.
class ClickLatencyMeter
{
public:
    struct Measurement
    {
        bool valid = false;
        double lateMs = 0.0;        // how long after the first click the program change arrived; negative when it came before
        double bpm = 0.0;           // tempo of the click, from the fitted grid
        int clicks = 0;             // how many clicks the grid was fitted to
        bool fromStart = false;     // true when the click started around the program change; false when it had
                                    // been running for a while, and lateMs is then measured from the click before it
    };

    /// Not real-time safe. Call before the audio starts and when the device changes.
    void prepare (double sampleRate) noexcept;

    /// A program change arrived. It is timed from the start of the next audio
    /// block, which is when a song launched by it would start.
    void arm() noexcept { armRequested.store (true, std::memory_order_relaxed); }

    /// Feed with the input channel that carries the click, always, not only while measuring.
    void process (const float* clickInput, int numSamples) noexcept;

    /// True while clicks are being gathered after a program change.
    bool isWaiting() const noexcept { return waiting.load (std::memory_order_relaxed); }

    /// How many clicks have been heard for the measurement in progress.
    int clicksSoFar() const noexcept { return heard.load (std::memory_order_relaxed); }

    /// How many measurements have succeeded since prepare().
    int measurementCount() const noexcept { return count.load (std::memory_order_relaxed); }

    /// How many program changes have been timed since prepare(), whether or not a click followed.
    int attemptCount() const noexcept { return attempts.load (std::memory_order_relaxed); }

    /// The outcome of the latest attempt; not valid before the first, or when too few clicks were heard.
    Measurement last() const noexcept;

    /// The quietest sample that can count as a click (linear, default 0.02).
    void setThreshold (float level) noexcept { threshold.store (level, std::memory_order_relaxed); }

    /// How long to wait for clicks before giving up, in seconds (default 10).
    void setTimeout (double seconds) noexcept { timeoutSeconds.store (seconds, std::memory_order_relaxed); }

    static constexpr int clicksWanted = 8;      // a measurement finishes once it has this many
    static constexpr int clicksNeeded = 3;      // and is not attempted with fewer

private:
    static constexpr int historySize = 32;

    void noteOnset (std::int64_t sample) noexcept;
    bool finish() noexcept;

    std::atomic<bool> armRequested { false }, waiting { false };
    std::atomic<int> count { 0 }, attempts { 0 }, heard { 0 };
    std::atomic<double> timeoutSeconds { 10.0 };
    std::atomic<float> threshold { 0.02f };

    // The latest measurement
    std::atomic<double> resultLateMs { 0.0 }, resultBpm { 0.0 };
    std::atomic<int> resultClicks { 0 };
    std::atomic<bool> resultFromStart { false }, resultValid { false };

    // Audio thread state
    double sampleRate = 48000.0;
    std::int64_t now = 0;                               // samples since prepare()
    std::int64_t onsets[historySize] = {};              // when recent clicks began, oldest first
    int numOnsets = 0;
    std::int64_t quietUntil = 0;                        // a click is one onset however long it rings
    bool collecting = false;
    std::int64_t armedAt = 0;
    float floorLevel = 0.0f, floorCoeff = 0.0f;
};

} // namespace divague
