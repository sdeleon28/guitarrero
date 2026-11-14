#pragma once

#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace helpers
{

inline std::string assetPath (const std::string& relative) { return std::string (DIVAGUE_ASSET_DIR) + "/" + relative; }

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

inline float peak (const std::vector<float>& v)
{
    float p = 0.0f;
    for (float s : v)
        p = std::fmax (p, std::fabs (s));
    return p;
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
