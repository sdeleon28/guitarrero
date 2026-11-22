#include "guitarrero/TakePeaks.h"

#include <algorithm>
#include <cmath>

namespace guitarrero
{

TakePeaks::TakePeaks (std::int64_t numFrames, double sampleRate)
    : frames (std::max<std::int64_t> (0, numFrames)),
      count ((frames + framesPerPeak - 1) / framesPerPeak),
      rate (sampleRate > 0.0 ? sampleRate : 48000.0),
      peaks (std::make_unique<std::atomic<float>[]> ((size_t) std::max<std::int64_t> (1, count)))
{
    for (std::int64_t i = 0; i < count; ++i)
        peaks[(size_t) i].store (0.0f, std::memory_order_relaxed);
}

std::shared_ptr<TakePeaks> TakePeaks::of (const AudioClip& clip)
{
    if (clip.channels != 1 || ! clip.isFloat())
        return std::make_shared<TakePeaks> (0, clip.sampleRate);
    auto result = std::make_shared<TakePeaks> ((std::int64_t) clip.pcmFloat.size(), clip.sampleRate);
    result->wrote (0, clip.pcmFloat.data(), (int) std::min<size_t> (clip.pcmFloat.size(), (size_t) 0x7fffffff));
    return result;
}

void TakePeaks::wrote (std::int64_t firstFrame, const float* samples, int numSamples) noexcept
{
    const std::int64_t from = std::max<std::int64_t> (0, firstFrame);
    const std::int64_t to = std::min (frames, firstFrame + numSamples);
    if (to <= from)
        return;

    for (std::int64_t frame = from; frame < to;)
    {
        // One peak at a time: the frames of the run that fall in it.
        const std::int64_t index = frame / framesPerPeak;
        const std::int64_t end = std::min (to, (index + 1) * framesPerPeak);
        float loudest = 0.0f;
        for (std::int64_t f = frame; f < end; ++f)
            loudest = std::max (loudest, std::fabs (samples[f - firstFrame]));

        auto& peak = peaks[(size_t) index];
        if (frame % framesPerPeak == 0)
            peak.store (loudest, std::memory_order_relaxed);
        else if (loudest > peak.load (std::memory_order_relaxed))
            peak.store (loudest, std::memory_order_relaxed);
        frame = end;
    }
    writes.fetch_add (1, std::memory_order_relaxed);
}

float TakePeaks::peakBetween (std::int64_t fromFrame, std::int64_t toFrame) const noexcept
{
    const std::int64_t first = std::max<std::int64_t> (0, fromFrame / framesPerPeak);
    const std::int64_t last = std::min (count, (std::max<std::int64_t> (fromFrame + 1, toFrame) + framesPerPeak - 1) / framesPerPeak);
    float loudest = 0.0f;
    for (std::int64_t i = first; i < last; ++i)
        loudest = std::max (loudest, peaks[(size_t) i].load (std::memory_order_relaxed));
    return loudest;
}

} // namespace guitarrero
