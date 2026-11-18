#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <vector>

#include "AudioClip.h"
#include "RtShared.h"
#include "Transport.h"

namespace guitarrero
{

/// The backing audio of one song, ready to play.
struct StemSet
{
    std::vector<std::shared_ptr<const AudioClip>> clips;  // in the order of the song's stems; null for one that failed to load
    double bpm = 120.0;
    double audioOffsetSeconds = 0.0;                      // where beat 0 falls inside the clips
};

/// Plays a song's stems in step with the transport.
///
/// Every stem is read from the same position derived from the playhead, so they
/// cannot drift apart, and stems recorded at another sample rate are resampled
/// on the fly. Starts, stops and jumps are faded over a few milliseconds.
/// Control methods may be called from any thread; render() is real-time safe.
class StemPlayer
{
public:
    static constexpr int maxStems = 16;

    /// Not real-time safe. Call before the audio starts and when the device changes.
    void prepare (double sampleRate) noexcept;

    /// Replaces the stems. Pass null for a song without backing audio.
    void setStems (std::shared_ptr<const StemSet> stems) noexcept { shared.set (std::move (stems)); }
    std::shared_ptr<const StemSet> stems() const noexcept { return shared.get(); }

    /// Linear gain of one stem; 0 mutes it.
    void setStemGain (int index, float gain) noexcept;
    float stemGain (int index) const noexcept;

    /// Level of the whole backing. Live guitar mode sets it to 0.
    void setLevel (float gain) noexcept { level.store (gain, std::memory_order_relaxed); }
    float getLevel() const noexcept { return level.load (std::memory_order_relaxed); }

    /// Adds the backing for a span to the outputs. numSamples is the span's length.
    void render (const Transport::Span& span, float* outLeft, float* outRight, int numSamples) noexcept;

private:
    void mixAll (const StemSet& set, std::int64_t position, float envelopeStart, float envelopeStep,
                 bool advanceGains, float* outLeft, float* outRight, int numSamples) noexcept;

    RtShared<const StemSet> shared;
    std::array<std::atomic<float>, (size_t) maxStems> gains;
    std::atomic<float> level { 1.0f };

    // Audio thread state
    double sampleRate = 48000.0;
    int fadeSamples = 256;
    std::array<float, (size_t) maxStems> currentGains {};
    bool wasPlaying = false;
    std::int64_t cursor = 0;        // song position in output samples; counted, so stems never skip or repeat a sample
    std::int64_t tailCursor = 0;    // where the fade-out of interrupted audio is reading from
    int tailLeft = 0, fadeInLeft = 0;

public:
    StemPlayer() noexcept
    {
        for (auto& g : gains)
            g.store (1.0f);
        currentGains.fill (1.0f);
    }
};

} // namespace guitarrero
