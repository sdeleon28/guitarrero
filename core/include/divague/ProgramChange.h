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

/// Measures how long after a program change the band's click starts.
///
/// The rig that sends the program change starts its own song a moment later.
/// Feeding its click into a spare interface input lets the app measure that
/// moment once; the result is then used as the count-in when a program change
/// launches a song, so the song's first beat falls on the first click.
///
/// arm() may be called from any thread (the MIDI callback); process() runs on
/// the audio thread and is real-time safe.
class ClickLatencyMeter
{
public:
    /// Not real-time safe. Call before the audio starts and when the device changes.
    void prepare (double sampleRate) noexcept;

    /// A program change arrived: time from the start of the next audio block,
    /// which is when a song launched by it would start.
    void arm() noexcept { armRequested.store (true, std::memory_order_relaxed); }

    /// Feed with the input channel that carries the click.
    void process (const float* clickInput, int numSamples) noexcept;

    /// True while waiting for the click after a program change.
    bool isWaiting() const noexcept { return waiting.load (std::memory_order_relaxed); }

    /// How many measurements have completed since prepare().
    int measurementCount() const noexcept { return count.load (std::memory_order_relaxed); }

    /// The latest measurement in milliseconds, or a negative number before the first.
    double lastMilliseconds() const noexcept { return lastMs.load (std::memory_order_relaxed); }

    /// The quietest sample that can count as a click (linear, default 0.02).
    void setThreshold (float level) noexcept { threshold.store (level, std::memory_order_relaxed); }

    /// How long to wait for a click before giving up, in seconds (default 10).
    void setTimeout (double seconds) noexcept { timeoutSeconds.store (seconds, std::memory_order_relaxed); }

private:
    std::atomic<bool> armRequested { false }, waiting { false };
    std::atomic<int> count { 0 };
    std::atomic<double> lastMs { -1.0 }, timeoutSeconds { 10.0 };
    std::atomic<float> threshold { 0.02f };

    // Audio thread state
    double sampleRate = 48000.0;
    bool counting = false;
    std::int64_t elapsed = 0;
    float floorLevel = 0.0f, floorCoeff = 0.0f;
};

} // namespace divague
