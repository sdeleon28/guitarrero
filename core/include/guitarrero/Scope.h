#pragma once

#include <array>
#include <atomic>
#include <vector>

namespace guitarrero
{

/// What one block of a chain is doing to the guitar, for the interface to draw: the
/// samples that go into the block and the ones that come out, set aside by the audio
/// thread for one reader to collect. Nobody waits for anybody: when the reader falls
/// behind, the samples that do not fit are left out.
class ScopeTap
{
public:
    static constexpr int capacity = 16384;      // a third of a second at 48 kHz

    /// Audio thread.
    void write (const float* in, const float* out, int numSamples) noexcept;

    /// The reader's thread. Takes up to maxSamples pairs, oldest first, and returns how many.
    int read (float* in, float* out, int maxSamples) noexcept;

    /// The reader's thread. Forgets whatever has not been read.
    void clear() noexcept;

private:
    std::array<float, (size_t) capacity> ins {}, outs {};
    std::atomic<int> writePos { 0 }, readPos { 0 };
};

/// How loud a stretch of signal is at each pitch, for a display with the octaves evenly
/// spaced. A sine reads its peak level in dBFS in the band it falls in. Not real-time
/// safe: it belongs to the interface.
class SpectrumAnalyser
{
public:
    /// Looks at 2^order samples at a time.
    explicit SpectrumAnalyser (int order = 12);

    int size() const noexcept { return (int) window.size(); }

    /// samples holds size() of them. Fills numBands levels, the first at lowHz and the last at highHz.
    void analyse (const float* samples, double sampleRate, double lowHz, double highHz, float* bandsDb, int numBands);

private:
    std::vector<float> window, real, imag, magnitude;
};

} // namespace guitarrero
