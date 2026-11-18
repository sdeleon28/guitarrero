#include "guitarrero/Scope.h"

#include <algorithm>
#include <cmath>

namespace guitarrero
{

// --- ScopeTap -----------------------------------------------------------------

void ScopeTap::write (const float* in, const float* out, int numSamples) noexcept
{
    const int at = writePos.load (std::memory_order_relaxed);
    const int taken = readPos.load (std::memory_order_acquire);
    const int room = capacity - 1 - ((at - taken + capacity) % capacity);
    const int n = std::min (numSamples, room);
    for (int i = 0; i < n; ++i)
    {
        const auto index = (size_t) ((at + i) % capacity);
        ins[index] = in[i];
        outs[index] = out[i];
    }
    writePos.store ((at + n) % capacity, std::memory_order_release);
}

int ScopeTap::read (float* in, float* out, int maxSamples) noexcept
{
    const int from = readPos.load (std::memory_order_relaxed);
    const int written = writePos.load (std::memory_order_acquire);
    const int n = std::min (maxSamples, (written - from + capacity) % capacity);
    for (int i = 0; i < n; ++i)
    {
        const auto index = (size_t) ((from + i) % capacity);
        in[i] = ins[index];
        out[i] = outs[index];
    }
    readPos.store ((from + n) % capacity, std::memory_order_release);
    return n;
}

void ScopeTap::clear() noexcept
{
    readPos.store (writePos.load (std::memory_order_acquire), std::memory_order_release);
}

// --- SpectrumAnalyser --------------------------------------------------------------

SpectrumAnalyser::SpectrumAnalyser (int order)
{
    const int size = 1 << std::clamp (order, 6, 16);
    window.resize ((size_t) size);
    for (int i = 0; i < size; ++i)
        window[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * 3.14159265358979323846 * (double) i / (double) size));
    real.resize ((size_t) size);
    imag.resize ((size_t) size);
    magnitude.resize ((size_t) size / 2);
}

void SpectrumAnalyser::analyse (const float* samples, double sampleRate, double lowHz, double highHz, float* bandsDb, int numBands)
{
    const int n = size();
    for (int i = 0; i < n; ++i)
    {
        real[(size_t) i] = samples[i] * window[(size_t) i];
        imag[(size_t) i] = 0.0f;
    }

    // A radix-2 transform in place: reorder, then butterflies of doubling width.
    for (int i = 1, j = 0; i < n; ++i)
    {
        int bit = n >> 1;
        for (; (j & bit) != 0; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
        {
            std::swap (real[(size_t) i], real[(size_t) j]);
            std::swap (imag[(size_t) i], imag[(size_t) j]);
        }
    }
    for (int width = 2; width <= n; width <<= 1)
    {
        const double angle = -2.0 * 3.14159265358979323846 / (double) width;
        const float stepR = (float) std::cos (angle), stepI = (float) std::sin (angle);
        for (int start = 0; start < n; start += width)
        {
            float turnR = 1.0f, turnI = 0.0f;
            for (int k = 0; k < width / 2; ++k)
            {
                const auto a = (size_t) (start + k), b = (size_t) (start + k + width / 2);
                const float r = real[b] * turnR - imag[b] * turnI;
                const float im = real[b] * turnI + imag[b] * turnR;
                real[b] = real[a] - r;
                imag[b] = imag[a] - im;
                real[a] += r;
                imag[a] += im;
                const float next = turnR * stepR - turnI * stepI;
                turnI = turnR * stepI + turnI * stepR;
                turnR = next;
            }
        }
    }

    // Scaled so that a sine reads its own amplitude through the window.
    const float scale = 4.0f / (float) n;
    for (int k = 0; k < n / 2; ++k)
        magnitude[(size_t) k] = scale * std::sqrt (real[(size_t) k] * real[(size_t) k] + imag[(size_t) k] * imag[(size_t) k]);

    // Each band takes the loudest of the transform's lines that fall in it. Low down the
    // bands are narrower than the lines are apart, and read between the two nearest.
    const double binHz = sampleRate / (double) n;
    const double ratio = numBands > 1 ? std::pow (highHz / lowHz, 1.0 / (double) (numBands - 1)) : 1.0;
    const double half = std::sqrt (ratio);
    const int last = n / 2 - 1;
    for (int b = 0; b < numBands; ++b)
    {
        const double centre = lowHz * std::pow (ratio, (double) b);
        const int from = (int) std::ceil (centre / half / binHz), to = (int) std::floor (centre * half / binHz);
        float level = 0.0f;
        if (to >= from)
        {
            for (int k = std::max (0, from); k <= std::min (last, to); ++k)
                level = std::max (level, magnitude[(size_t) k]);
        }
        else
        {
            const double at = std::clamp (centre / binHz, 0.0, (double) last);
            const int below = std::min ((int) at, last - 1);
            const auto mix = (float) (at - (double) below);
            level = magnitude[(size_t) below] + mix * (magnitude[(size_t) below + 1] - magnitude[(size_t) below]);
        }
        bandsDb[b] = 20.0f * std::log10 (std::max (level, 1.0e-6f));
    }
}

} // namespace guitarrero
