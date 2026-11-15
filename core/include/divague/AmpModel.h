#pragma once

#include <cstddef>
#include <memory>
#include <string>

namespace divague
{

/// A neural amp capture (.nam file). Wraps the Neural Amp Modeler engine so
/// the rest of the code base never sees its headers.
class AmpModel
{
public:
    AmpModel();
    ~AmpModel();
    AmpModel (AmpModel&&) noexcept;
    AmpModel& operator= (AmpModel&&) noexcept;

    /// Parses a .nam file held in memory. Returns false and fills errorMessage on failure.
    /// Not real-time safe.
    bool load (const char* data, std::size_t size, std::string* errorMessage = nullptr);

    /// Allocates for the given sample rate and block size, measures the output
    /// level so that all captures play at a similar volume, and leaves the
    /// network settled on silence. Not real-time safe.
    void prepare (double sampleRate, int maxBlockSize);

    /// Takes the loudness measurement of another instance of the same capture,
    /// so that prepare() at the same sample rate does not repeat it.
    void adoptCalibration (const AmpModel& other) noexcept
    {
        normGain = other.normGain;
        calibratedRate = other.calibratedRate;
    }

    bool isLoaded() const noexcept;

    /// Sample rate the capture was trained at (48000 when the file does not say).
    double expectedSampleRate() const noexcept;

    /// Linear gain that brings this capture to the common reference loudness.
    float normalisationGain() const noexcept { return normGain; }

    /// Processes mono audio. numSamples must not exceed the prepared block size.
    /// Real-time safe. Output is already loudness normalised.
    void process (const float* input, float* output, int numSamples) noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    float normGain = 1.0f;
    float idleOffset = 0.0f;     // what the capture puts out for silence, removed so that silence stays silence
    double calibratedRate = 0.0;
};

} // namespace divague
