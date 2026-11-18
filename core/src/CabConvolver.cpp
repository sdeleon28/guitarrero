#include "guitarrero/CabConvolver.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(__APPLE__)
 #include <Accelerate/Accelerate.h>
#endif

namespace guitarrero
{

void CabConvolver::setImpulseResponse (const float* ir, int numSamples, double irSampleRate)
{
    sourceIr.assign (ir, ir + std::max (0, numSamples));
    sourceRate = irSampleRate;
    rebuild();
}

void CabConvolver::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate;
    blockSize = maxBlockSize;
    rebuild();
}

void CabConvolver::rebuild()
{
    std::vector<float> ir;

    if (sourceIr.empty())
    {
        ir = { 1.0f };
    }
    else if (std::fabs (sourceRate - sr) < 1.0)
    {
        ir = sourceIr;
    }
    else
    {
        // Fallback for devices that cannot run at the IR's rate: linear
        // interpolation, gain compensated so the passband level is unchanged.
        const double ratio = sourceRate / sr;
        const int n = (int) std::floor ((double) (sourceIr.size() - 1) / ratio) + 1;
        ir.resize ((size_t) std::max (1, n));
        for (size_t i = 0; i < ir.size(); ++i)
        {
            const double pos = (double) i * ratio;
            const auto i0 = (size_t) pos;
            const auto i1 = std::min (i0 + 1, sourceIr.size() - 1);
            const float frac = (float) (pos - (double) i0);
            ir[i] = (sourceIr[i0] + frac * (sourceIr[i1] - sourceIr[i0])) * (float) ratio;
        }
    }

    if ((int) ir.size() > maxTaps)
    {
        ir.resize ((size_t) maxTaps);
        const int fade = 256;
        for (int i = 0; i < fade; ++i)
            ir[(size_t) (maxTaps - fade + i)] *= 0.5f * (1.0f + std::cos (3.14159265f * (float) i / (float) fade));
    }

    taps.assign (ir.rbegin(), ir.rend());
    history.assign (taps.size() - 1 + (size_t) std::max (1, blockSize), 0.0f);
}

void CabConvolver::reset() noexcept
{
    std::fill (history.begin(), history.end(), 0.0f);
}

void CabConvolver::convolveReference (const float* history, const float* reversedTaps, int numTaps,
                                      float* output, int numSamples) noexcept
{
    for (int i = 0; i < numSamples; ++i)
    {
        float acc = 0.0f;
        for (int k = 0; k < numTaps; ++k)
            acc += history[i + k] * reversedTaps[k];
        output[i] = acc;
    }
}

void CabConvolver::process (float* data, int numSamples) noexcept
{
    const int n = (int) taps.size();
    const int past = n - 1;
    if (numSamples <= 0 || numSamples > blockSize)
        return;

    std::memcpy (history.data() + past, data, (size_t) numSamples * sizeof (float));

   #if defined(__APPLE__)
    vDSP_conv (history.data(), 1, taps.data(), 1, data, 1, (vDSP_Length) numSamples, (vDSP_Length) n);
   #else
    convolveReference (history.data(), taps.data(), n, data, numSamples);
   #endif

    if (past > 0)
        std::memmove (history.data(), history.data() + numSamples, (size_t) past * sizeof (float));
}

} // namespace guitarrero
