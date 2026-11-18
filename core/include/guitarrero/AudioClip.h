#pragma once

#include <cstdint>
#include <vector>

namespace guitarrero
{

/// A piece of audio held in memory: a backing stem or a recorded guitar take.
///
/// Samples are interleaved and stored either as 16-bit integers (stems, to
/// halve the memory a song needs) or as floats (guitar takes, which are
/// amplified a great deal by a high gain amp and need the extra depth).
/// Exactly one of the two vectors is used.
struct AudioClip
{
    int channels = 1;
    double sampleRate = 48000.0;
    std::vector<std::int16_t> pcm16;
    std::vector<float> pcmFloat;

    bool isFloat() const noexcept { return ! pcmFloat.empty() || pcm16.empty(); }

    std::int64_t numFrames() const noexcept
    {
        const auto samples = (std::int64_t) (isFloat() ? pcmFloat.size() : pcm16.size());
        return channels > 0 ? samples / channels : 0;
    }

    double lengthSeconds() const noexcept { return sampleRate > 0.0 ? (double) numFrames() / sampleRate : 0.0; }
};

/// Adds a stretch of a clip to an output, resampling as it goes.
///
/// Output sample i takes the clip at frame startFrame + i * step (fractional
/// frames are interpolated; anything outside the clip is silence) and scales
/// it by a gain that runs linearly from gainStart to gainEnd across the block,
/// times an envelope that starts at envelopeStart, changes by envelopeStep per
/// sample and is kept within 0..1. A mono clip goes to both outputs; either
/// output may be null. Real-time safe.
void mixClip (const AudioClip& clip, double startFrame, double step,
              float gainStart, float gainEnd, float envelopeStart, float envelopeStep,
              float* outLeft, float* outRight, int numSamples) noexcept;

} // namespace guitarrero
