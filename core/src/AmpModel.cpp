#include "guitarrero/AmpModel.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "NAM/container.h"
#include "NAM/convnet.h"
#include "NAM/dsp.h"
#include "NAM/get_dsp.h"
#include "NAM/linear.h"
#include "NAM/lstm.h"
#include "NAM/sequential.h"
#include "NAM/slimmable.h"
#include "NAM/wavenet/model.h"

namespace guitarrero
{

namespace
{
    // The engine registers each network architecture from a static initialiser
    // in its own source file. When it is linked from a static library those
    // files are dropped unless something refers to them, so refer to them here.
    using ConfigParser = std::unique_ptr<nam::ModelConfig> (*) (const nlohmann::json&, double);
    [[gnu::used]] const ConfigParser linkedArchitectures[] = {
        &nam::container::create_config, &nam::convnet::create_config, &nam::linear::create_config,
        &nam::lstm::create_config,      &nam::sequential::create_config, &nam::wavenet::create_config,
    };

    constexpr float referenceLoudnessDb = -18.0f;

    /// Deterministic test signal with the spectrum and dynamics of picked
    /// notes: guitar-band noise in decaying bursts, peaking near -10 dBFS.
    /// Measuring with realistic dynamics matters because a high gain amp
    /// compresses the decay of a note while a clean amp does not.
    std::vector<float> makeCalibrationSignal (double sampleRate, int numSamples)
    {
        std::vector<float> signal ((size_t) numSamples);
        unsigned int seed = 0x1234567u;
        const float lpCoeff = (float) (1.0 - std::exp (-2.0 * 3.14159265358979323846 * 1200.0 / sampleRate));
        const float hpCoeff = (float) (1.0 - std::exp (-2.0 * 3.14159265358979323846 * 90.0 / sampleRate));
        const int burstLength = (int) (sampleRate * 0.25);
        const float decay = (float) std::exp (-1.0 / (0.07 * sampleRate));
        float lp = 0.0f, hp = 0.0f, envelope = 1.0f, peak = 0.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            if (i % burstLength == 0)
                envelope = 1.0f;
            seed = seed * 1664525u + 1013904223u;
            const float white = (float) (seed >> 8) / 8388608.0f - 1.0f;
            lp += lpCoeff * (white - lp);
            hp += hpCoeff * (lp - hp);
            signal[(size_t) i] = (lp - hp) * envelope;
            envelope *= decay;
            peak = std::max (peak, std::fabs (signal[(size_t) i]));
        }

        const float scale = 0.3f / (peak + 1.0e-20f);
        for (auto& s : signal)
            s *= scale;
        return signal;
    }
}

struct AmpModel::Impl
{
    std::unique_ptr<nam::DSP> dsp;
    double expectedRate = 48000.0;
};

AmpModel::AmpModel() : impl (std::make_unique<Impl>()) {}
AmpModel::~AmpModel() = default;
AmpModel::AmpModel (AmpModel&&) noexcept = default;
AmpModel& AmpModel::operator= (AmpModel&&) noexcept = default;

bool AmpModel::load (const char* data, std::size_t size, std::string* errorMessage)
{
    try
    {
        const auto json = nlohmann::json::parse (data, data + size);
        auto dsp = nam::get_dsp (json);

        if (dsp == nullptr || dsp->NumInputChannels() != 1 || dsp->NumOutputChannels() != 1)
            throw std::runtime_error ("only mono captures are supported");

        // Multi-size captures default to their smallest network; always use the best one.
        if (auto* slimmable = dynamic_cast<nam::SlimmableModel*> (dsp.get()))
            slimmable->SetSlimmableSize (1.0);

        const double rate = dsp->GetExpectedSampleRate();
        impl->expectedRate = rate > 0.0 ? rate : 48000.0;
        impl->dsp = std::move (dsp);
        calibratedRate = 0.0;
        return true;
    }
    catch (const std::exception& e)
    {
        if (errorMessage != nullptr)
            *errorMessage = e.what();
        impl->dsp.reset();
        return false;
    }
}

bool AmpModel::isLoaded() const noexcept { return impl->dsp != nullptr; }
double AmpModel::expectedSampleRate() const noexcept { return impl->expectedRate; }

void AmpModel::prepare (double sampleRate, int maxBlockSize)
{
    if (! isLoaded())
        return;

    impl->dsp->Reset (sampleRate, maxBlockSize);
    if (auto* slimmable = dynamic_cast<nam::SlimmableModel*> (impl->dsp.get()))
        slimmable->SetSlimmableSize (1.0);

    std::vector<float> out ((size_t) maxBlockSize);
    const int skip = (int) (sampleRate * 0.25);
    idleOffset = 0.0f;

    // The level measurement only depends on the sample rate, so a device
    // restart at the same rate (for example a buffer size change) skips it.
    if (calibratedRate != sampleRate)
    {
        calibratedRate = sampleRate;

        // Measure the capture's loudness with a fixed test signal. File metadata is
        // not used because many community captures do not carry it.
        const int total = (int) (sampleRate * 1.25);
        const auto signal = makeCalibrationSignal (sampleRate, total);
        double sumSquares = 0.0;
        int counted = 0;
        normGain = 1.0f;

        for (int pos = 0; pos < total; pos += maxBlockSize)
        {
            const int n = std::min (maxBlockSize, total - pos);
            process (signal.data() + pos, out.data(), n);
            for (int i = 0; i < n; ++i)
            {
                if (pos + i >= skip)
                {
                    sumSquares += (double) out[(size_t) i] * out[(size_t) i];
                    ++counted;
                }
            }
        }

        const double rms = std::sqrt (sumSquares / std::max (1, counted));
        const double target = std::pow (10.0, referenceLoudnessDb / 20.0);
        normGain = rms > 1.0e-6 ? (float) std::clamp (target / rms, 0.01, 100.0) : 1.0f;
    }

    // Let the network settle on silence so the first notes are clean, and note
    // what it puts out when idle. A capture rarely idles at exactly zero, and
    // that offset would otherwise thump through the filters after it every time
    // the capture is switched in.
    const float gain = normGain;
    normGain = 1.0f;
    std::vector<float> silence ((size_t) maxBlockSize, 0.0f);
    for (int pos = 0; pos < skip; pos += maxBlockSize)
        process (silence.data(), out.data(), maxBlockSize);

    double idle = 0.0;
    for (float sample : out)
        idle += sample;
    idleOffset = (float) (idle / (double) out.size());
    normGain = gain;
}

void AmpModel::process (const float* input, float* output, int numSamples) noexcept
{
    if (! isLoaded())
    {
        std::copy (input, input + numSamples, output);
        return;
    }

    float* in = const_cast<float*> (input);
    impl->dsp->process (&in, &output, numSamples);

    const float g = normGain, offset = idleOffset;
    for (int i = 0; i < numSamples; ++i)
    {
        const float y = (output[i] - offset) * g;
        output[i] = std::isfinite (y) ? y : 0.0f;
    }
}

} // namespace guitarrero
