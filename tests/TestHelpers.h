#pragma once

#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <stdexcept>
#include <vector>

#include "guitarrero/Chain.h"
#include "guitarrero/Tone.h"

namespace helpers
{

inline std::string assetPath (const std::string& relative) { return std::string (GUITARRERO_ASSET_DIR) + "/" + relative; }

inline std::string readFile (const std::string& path)
{
    std::ifstream in (path, std::ios::binary);
    return { std::istreambuf_iterator<char> (in), std::istreambuf_iterator<char>() };
}

inline std::vector<float> readFloats (const std::string& path)
{
    const auto bytes = readFile (path);
    std::vector<float> out (bytes.size() / sizeof (float));
    std::memcpy (out.data(), bytes.data(), out.size() * sizeof (float));
    return out;
}

inline std::vector<float> sine (double freq, double sampleRate, int numSamples, float amplitude)
{
    std::vector<float> out ((size_t) numSamples);
    for (int i = 0; i < numSamples; ++i)
        out[(size_t) i] = amplitude * (float) std::sin (2.0 * 3.14159265358979323846 * freq * i / sampleRate);
    return out;
}

inline double rms (const float* data, int numSamples)
{
    double sum = 0.0;
    for (int i = 0; i < numSamples; ++i)
        sum += (double) data[i] * data[i];
    return std::sqrt (sum / (numSamples > 0 ? numSamples : 1));
}

inline double rms (const std::vector<float>& v) { return rms (v.data(), (int) v.size()); }

inline bool allFinite (const std::vector<float>& v)
{
    for (float s : v)
        if (! std::isfinite (s))
            return false;
    return true;
}

inline float peak (const float* data, int numSamples)
{
    float p = 0.0f;
    for (int i = 0; i < numSamples; ++i)
        p = std::fmax (p, std::fabs (data[i]));
    return p;
}

inline float peak (const std::vector<float>& v) { return peak (v.data(), (int) v.size()); }

/// Every capture and cabinet of the catalogue, loaded once for all tests.
inline const guitarrero::Resources& resources()
{
    static guitarrero::Resources shared;
    static const bool loaded = []
    {
        for (const auto& amp : guitarrero::ampCatalogue())
            shared.addCapture (amp.id, readFile (assetPath (std::string ("models/") + amp.asset + ".nam")));
        for (const auto& cab : guitarrero::cabCatalogue())
            shared.addCabinet (cab.id, readFloats (assetPath (std::string ("cabs/processed/") + cab.asset + ".f32")), 48000.0);
        return true;
    }();
    (void) loaded;
    return shared;
}

/// The chain of a tone, ready to play.
inline std::shared_ptr<guitarrero::Chain> buildChain (const guitarrero::Tone& tone, double sampleRate = 48000.0)
{
    return guitarrero::Chain::build (tone, resources(), sampleRate);
}

/// Runs a signal through a chain in blocks, as the rack does.
inline void runChain (guitarrero::Chain& chain, const std::vector<float>& in, std::vector<float>& left, std::vector<float>& right,
                      double beatsPerSample = 0.0, double startBeat = 0.0)
{
    left.resize (in.size());
    right.resize (in.size());
    for (int pos = 0; pos < (int) in.size(); pos += 128)
    {
        const int n = (int) in.size() - pos < 128 ? (int) in.size() - pos : 128;
        chain.process (in.data() + pos, left.data() + pos, right.data() + pos, n, { startBeat + pos * beatsPerSample, beatsPerSample });
    }
}

/// A plucked-string-like test tone: decaying harmonics, roughly what a palm mute looks like.
inline std::vector<float> pluck (double freq, double sampleRate, int numSamples, float amplitude)
{
    std::vector<float> out ((size_t) numSamples, 0.0f);
    for (int h = 1; h <= 8; ++h)
        for (int i = 0; i < numSamples; ++i)
        {
            const double t = i / sampleRate;
            out[(size_t) i] += amplitude / (float) h
                               * (float) (std::sin (2.0 * 3.14159265358979323846 * freq * h * t) * std::exp (-t * (2.0 + h)));
        }
    return out;
}

} // namespace helpers
