#pragma once

#include <vector>

namespace guitarrero
{

/// Zero latency speaker cabinet simulation by direct FIR convolution.
/// Cab impulse responses are short enough (a few thousand taps) that a
/// vectorised direct form beats partitioned FFT schemes and adds no delay.
class CabConvolver
{
public:
    static constexpr int maxTaps = 4096;

    /// Sets the impulse response, given at irSampleRate. Not real-time safe.
    void setImpulseResponse (const float* ir, int numSamples, double irSampleRate);

    /// Not real-time safe.
    void prepare (double sampleRate, int maxBlockSize);
    void reset() noexcept;

    int numTaps() const noexcept { return (int) taps.size(); }

    /// In place, real-time safe. numSamples must not exceed the prepared block size.
    void process (float* data, int numSamples) noexcept;

    /// Plain scalar implementation, kept for verifying the optimised path.
    static void convolveReference (const float* history, const float* reversedTaps, int numTaps,
                                   float* output, int numSamples) noexcept;

private:
    void rebuild();

    std::vector<float> sourceIr;
    double sourceRate = 48000.0, sr = 48000.0;
    int blockSize = 0;
    std::vector<float> taps;     // time reversed, so convolution becomes a sliding dot product
    std::vector<float> history;  // numTaps - 1 past samples followed by the current block
};

} // namespace guitarrero
