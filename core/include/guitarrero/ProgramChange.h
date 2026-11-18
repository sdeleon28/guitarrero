#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

namespace guitarrero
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
/// The rig that sends the program change plays a click, and sends the program
/// change on a beat of it. Fed into a spare interface input, the click tells
/// the app where the beat really is: the meter listens to it all the time,
/// finds the grid the clicks around a program change sit on, and reports the
/// smallest shift that puts the program change on a line of that grid. That is
/// the number to move it earlier by in the master session, or for the app to
/// make up for.
///
/// Only the grid matters, not which click was the first, so a count-in that
/// leaves beats out (1, 3, 1, 2, 3, 4) or a click that was already going reads
/// the same as a plain one. The price is that the lateness is known up to a
/// whole beat, and is taken to be less than three quarters of one: the last
/// quarter before a beat is read as that much early, which is where a program
/// change that has already been moved lands when it comes in a touch soon.
///
/// arm() may be called from any thread (the MIDI callback); process() runs on
/// the audio thread and is real-time safe.
class ClickLatencyMeter
{
public:
    struct Measurement
    {
        bool valid = false;
        double lateMs = 0.0;        // how long after a beat of the click the program change arrived, from minus
                                    // a quarter of a beat (early) to three quarters of one
        double bpm = 0.0;           // tempo of the click, from the fitted grid
        int clicks = 0;             // how many clicks the grid was fitted to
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

    struct Grid
    {
        double origin = 0.0, beat = 0.0;    // a line at origin, and one every beat from there, in samples
        int clicks = 0;                     // how many clicks sit on it
    };

    void noteOnset (std::int64_t sample) noexcept;
    bool finish() noexcept;
    static bool fitGrid (const std::int64_t* times, int count, int start, double roughBeat, Grid& grid) noexcept;

    std::atomic<bool> armRequested { false }, waiting { false };
    std::atomic<int> count { 0 }, attempts { 0 }, heard { 0 };
    std::atomic<double> timeoutSeconds { 10.0 };
    std::atomic<float> threshold { 0.02f };

    // The latest measurement
    std::atomic<double> resultLateMs { 0.0 }, resultBpm { 0.0 };
    std::atomic<int> resultClicks { 0 };
    std::atomic<bool> resultValid { false };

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

} // namespace guitarrero
