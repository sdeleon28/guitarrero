#include "guitarrero/StemPlayer.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace guitarrero
{

void StemPlayer::prepare (double newSampleRate) noexcept
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
    fadeSamples = std::max (16, (int) (0.004 * sampleRate));
    wasPlaying = false;
    tailLeft = fadeInLeft = 0;
    for (int i = 0; i < maxStems; ++i)
        currentGains[(size_t) i] = gains[(size_t) i].load() * level.load();
}

void StemPlayer::setStemGain (int index, float gain) noexcept
{
    if (index >= 0 && index < maxStems)
        gains[(size_t) index].store (std::clamp (gain, 0.0f, 4.0f), std::memory_order_relaxed);
}

float StemPlayer::stemGain (int index) const noexcept
{
    return index >= 0 && index < maxStems ? gains[(size_t) index].load (std::memory_order_relaxed) : 0.0f;
}

void StemPlayer::mixAll (const StemSet& set, std::int64_t position, float envelopeStart, float envelopeStep,
                         bool advanceGains, float* outLeft, float* outRight, int n) noexcept
{
    const float master = level.load (std::memory_order_relaxed);
    const int count = std::min ((int) set.clips.size(), maxStems);

    for (int i = 0; i < count; ++i)
    {
        const float from = currentGains[(size_t) i];
        float to = from;
        if (advanceGains)
        {
            // Glide a quarter of the way to the target per block: a fader move or a
            // mode change settles in a few blocks without any zipper noise.
            const float target = gains[(size_t) i].load (std::memory_order_relaxed) * master;
            to = std::fabs (target - from) < 1.0e-4f ? target : from + 0.25f * (target - from);
            currentGains[(size_t) i] = to;
        }

        const AudioClip* clip = set.clips[(size_t) i].get();
        if (clip == nullptr || (from <= 0.0f && to <= 0.0f))
            continue;

        const double step = clip->sampleRate / sampleRate;
        mixClip (*clip, (double) position * step, step, from, to, envelopeStart, envelopeStep, outLeft, outRight, n);
    }
}

void StemPlayer::render (const Transport::Span& span, float* outLeft, float* outRight, int n) noexcept
{
    const RtShared<const StemSet>::Use set (shared);
    if (! set)
    {
        wasPlaying = false;
        tailLeft = fadeInLeft = 0;
        return;
    }

    bool starting = span.playing && (! wasPlaying || span.discontinuity);
    const bool interrupted = wasPlaying && (! span.playing || span.discontinuity);
    const float fadeStep = 1.0f / (float) fadeSamples;

    if (interrupted)
    {
        // Let what was playing carry on for a moment while it fades out.
        tailCursor = cursor;
        tailLeft = fadeSamples;
    }

    std::int64_t wanted = 0;
    if (span.playing)
    {
        // While playback is continuous the position is counted in whole output
        // samples rather than recomputed from the beat, so rounding can never
        // make a stem skip or repeat a sample. The playhead only sets it afresh
        // at a start or a jump (or if the two ever disagree, which they should not).
        wanted = (std::int64_t) std::llround ((span.startBeat * 60.0 / set->bpm + set->audioOffsetSeconds) * sampleRate);
        if (! starting && std::llabs (wanted - cursor) > (std::int64_t) (0.002 * sampleRate))
            starting = true;
    }
    if (starting)
    {
        cursor = wanted;
        fadeInLeft = fadeSamples;
    }

    if (tailLeft > 0)
    {
        const int m = std::min (n, tailLeft);
        mixAll (*set, tailCursor, (float) tailLeft * fadeStep, -fadeStep, false, outLeft, outRight, m);
        tailCursor += m;
        tailLeft -= m;
    }

    if (span.playing)
    {
        const float envelopeStart = fadeInLeft > 0 ? 1.0f - (float) fadeInLeft * fadeStep : 1.0f;
        mixAll (*set, cursor, envelopeStart, fadeInLeft > 0 ? fadeStep : 0.0f, true, outLeft, outRight, n);
        fadeInLeft = std::max (0, fadeInLeft - n);
        cursor += n;
    }

    wasPlaying = span.playing;
}

} // namespace guitarrero
