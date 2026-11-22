#pragma once

#include <atomic>
#include <cstdint>
#include <memory>

#include "AudioClip.h"

namespace guitarrero
{

/// A guitar take boiled down to its loudest sample in every run of
/// framesPerPeak frames, for drawing its waveform.
///
/// The audio thread notes the samples it writes as it records, so the waveform
/// grows while the take is being made; any thread may read it at the same time.
class TakePeaks
{
public:
    static constexpr int framesPerPeak = 256;

    /// Silent peaks for a take of a number of frames. Not real-time safe.
    explicit TakePeaks (std::int64_t frames = 0, double sampleRate = 48000.0);

    /// The peaks of a whole mono clip. Not real-time safe.
    static std::shared_ptr<TakePeaks> of (const AudioClip& clip);

    std::int64_t numFrames() const noexcept { return frames; }
    double sampleRate() const noexcept { return rate; }

    /// A run of samples was written to the take from a frame on, replacing what
    /// was there. A run that starts a peak's frames starts it again, so a take
    /// recorded over shows the new playing rather than the louder of the two.
    /// Real-time safe.
    void wrote (std::int64_t firstFrame, const float* samples, int numSamples) noexcept;

    /// The loudest sample from one frame up to another, 0 outside the take.
    float peakBetween (std::int64_t fromFrame, std::int64_t toFrame) const noexcept;

    /// Changes every time something is written, so a reader can tell when to redraw.
    std::uint32_t version() const noexcept { return writes.load (std::memory_order_relaxed); }

private:
    std::int64_t frames = 0, count = 0;
    double rate = 48000.0;
    std::unique_ptr<std::atomic<float>[]> peaks;
    std::atomic<std::uint32_t> writes { 0 };
};

} // namespace guitarrero
