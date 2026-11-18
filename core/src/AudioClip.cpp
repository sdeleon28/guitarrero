#include "guitarrero/AudioClip.h"

#include <algorithm>
#include <cmath>

namespace guitarrero
{

namespace
{
    /// Four-point Catmull-Rom interpolation between y1 and y2.
    inline float hermite (float y0, float y1, float y2, float y3, float t) noexcept
    {
        const float c1 = 0.5f * (y2 - y0);
        const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * t + c2) * t + c1) * t + y1;
    }

    template <typename Sample>
    void mix (const Sample* data, std::int64_t numFrames, int channels, float scale,
              double startFrame, double step, float gainStart, float gainEnd, float envelopeStart, float envelopeStep,
              float* outLeft, float* outRight, int n) noexcept
    {
        const int rightChannel = channels > 1 ? 1 : 0;
        const float gainStep = n > 1 ? (gainEnd - gainStart) / (float) n : 0.0f;

        const auto at = [=] (std::int64_t frame, int channel) noexcept -> float
        {
            return frame >= 0 && frame < numFrames ? (float) data[frame * channels + channel] : 0.0f;
        };

        // Same rate: no interpolation, just the nearest frames.
        const bool sameRate = std::fabs (step - 1.0) < 1.0e-9;
        const std::int64_t firstWhole = (std::int64_t) std::llround (startFrame);

        for (int i = 0; i < n; ++i)
        {
            const float envelope = std::clamp (envelopeStart + envelopeStep * (float) i, 0.0f, 1.0f);
            const float gain = scale * (gainStart + gainStep * (float) i) * envelope;
            float left, right;

            if (sameRate)
            {
                const std::int64_t frame = firstWhole + i;
                left = at (frame, 0);
                right = rightChannel != 0 ? at (frame, 1) : left;
            }
            else
            {
                const double position = startFrame + step * (double) i;
                const double whole = std::floor (position);
                const auto frame = (std::int64_t) whole;
                const float t = (float) (position - whole);

                if (frame + 2 < 0 || frame - 1 >= numFrames)
                {
                    left = right = 0.0f;
                }
                else
                {
                    left = hermite (at (frame - 1, 0), at (frame, 0), at (frame + 1, 0), at (frame + 2, 0), t);
                    right = rightChannel != 0
                                ? hermite (at (frame - 1, 1), at (frame, 1), at (frame + 1, 1), at (frame + 2, 1), t)
                                : left;
                }
            }

            if (outLeft != nullptr)  outLeft[i] += gain * left;
            if (outRight != nullptr) outRight[i] += gain * right;
        }
    }
}

void mixClip (const AudioClip& clip, double startFrame, double step,
              float gainStart, float gainEnd, float envelopeStart, float envelopeStep,
              float* outLeft, float* outRight, int numSamples) noexcept
{
    const std::int64_t frames = clip.numFrames();
    if (frames <= 0 || numSamples <= 0 || clip.channels < 1)
        return;

    // Nothing to do when the whole block lies outside the clip.
    const double lastFrame = startFrame + step * (double) (numSamples - 1);
    if (std::max (startFrame, lastFrame) < -2.0 || std::min (startFrame, lastFrame) > (double) frames + 2.0)
        return;

    if (clip.isFloat())
        mix (clip.pcmFloat.data(), frames, clip.channels, 1.0f, startFrame, step,
             gainStart, gainEnd, envelopeStart, envelopeStep, outLeft, outRight, numSamples);
    else
        mix (clip.pcm16.data(), frames, clip.channels, 1.0f / 32768.0f, startFrame, step,
             gainStart, gainEnd, envelopeStart, envelopeStep, outLeft, outRight, numSamples);
}

} // namespace guitarrero
