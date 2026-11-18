#pragma once

#include <cmath>

namespace guitarrero
{

/// Transposed direct form II biquad with RBJ cookbook designs.
class Biquad
{
public:
    void reset() noexcept { z1 = z2 = 0.0f; }

    float process (float x) noexcept
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

    void processBlock (float* data, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
            data[i] = process (data[i]);
    }

    void setCoefficients (double nb0, double nb1, double nb2, double na0, double na1, double na2) noexcept
    {
        const double inv = 1.0 / na0;
        b0 = (float) (nb0 * inv);
        b1 = (float) (nb1 * inv);
        b2 = (float) (nb2 * inv);
        a1 = (float) (na1 * inv);
        a2 = (float) (na2 * inv);
    }

    void setBypass() noexcept { b0 = 1.0f; b1 = b2 = a1 = a2 = 0.0f; }

    void setLowPass (double sampleRate, double freq, double q = 0.7071) noexcept
    {
        const auto p = prewarp (sampleRate, freq, q);
        setCoefficients ((1.0 - p.cosw) * 0.5, 1.0 - p.cosw, (1.0 - p.cosw) * 0.5,
                         1.0 + p.alpha, -2.0 * p.cosw, 1.0 - p.alpha);
    }

    void setHighPass (double sampleRate, double freq, double q = 0.7071) noexcept
    {
        const auto p = prewarp (sampleRate, freq, q);
        setCoefficients ((1.0 + p.cosw) * 0.5, -(1.0 + p.cosw), (1.0 + p.cosw) * 0.5,
                         1.0 + p.alpha, -2.0 * p.cosw, 1.0 - p.alpha);
    }

    void setPeak (double sampleRate, double freq, double q, double gainDb) noexcept
    {
        const auto p = prewarp (sampleRate, freq, q);
        const double a = std::pow (10.0, gainDb / 40.0);
        setCoefficients (1.0 + p.alpha * a, -2.0 * p.cosw, 1.0 - p.alpha * a,
                         1.0 + p.alpha / a, -2.0 * p.cosw, 1.0 - p.alpha / a);
    }

    void setLowShelf (double sampleRate, double freq, double q, double gainDb) noexcept
    {
        const auto p = prewarp (sampleRate, freq, q);
        const double a = std::pow (10.0, gainDb / 40.0);
        const double s = 2.0 * std::sqrt (a) * p.alpha;
        setCoefficients (a * ((a + 1.0) - (a - 1.0) * p.cosw + s),
                         2.0 * a * ((a - 1.0) - (a + 1.0) * p.cosw),
                         a * ((a + 1.0) - (a - 1.0) * p.cosw - s),
                         (a + 1.0) + (a - 1.0) * p.cosw + s,
                         -2.0 * ((a - 1.0) + (a + 1.0) * p.cosw),
                         (a + 1.0) + (a - 1.0) * p.cosw - s);
    }

    void setHighShelf (double sampleRate, double freq, double q, double gainDb) noexcept
    {
        const auto p = prewarp (sampleRate, freq, q);
        const double a = std::pow (10.0, gainDb / 40.0);
        const double s = 2.0 * std::sqrt (a) * p.alpha;
        setCoefficients (a * ((a + 1.0) + (a - 1.0) * p.cosw + s),
                         -2.0 * a * ((a - 1.0) + (a + 1.0) * p.cosw),
                         a * ((a + 1.0) + (a - 1.0) * p.cosw - s),
                         (a + 1.0) - (a - 1.0) * p.cosw + s,
                         2.0 * ((a - 1.0) - (a + 1.0) * p.cosw),
                         (a + 1.0) - (a - 1.0) * p.cosw - s);
    }

    /// Magnitude response at the given frequency (for tests and UI).
    double magnitudeAt (double sampleRate, double freq) const noexcept
    {
        const double w = 2.0 * 3.14159265358979323846 * freq / sampleRate;
        const double c1 = std::cos (w), s1 = std::sin (w), c2 = std::cos (2 * w), s2 = std::sin (2 * w);
        const double nr = b0 + b1 * c1 + b2 * c2, ni = -(b1 * s1 + b2 * s2);
        const double dr = 1.0 + a1 * c1 + a2 * c2, di = -(a1 * s1 + a2 * s2);
        return std::sqrt ((nr * nr + ni * ni) / (dr * dr + di * di));
    }

private:
    struct Prewarp { double cosw, alpha; };

    static Prewarp prewarp (double sampleRate, double freq, double q) noexcept
    {
        if (freq > sampleRate * 0.49) freq = sampleRate * 0.49;
        const double w = 2.0 * 3.14159265358979323846 * freq / sampleRate;
        return { std::cos (w), std::sin (w) / (2.0 * q) };
    }

    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    float z1 = 0.0f, z2 = 0.0f;
};

/// One-pole smoother / low-pass, used for parameter smoothing and simple filters.
class OnePole
{
public:
    void setCutoff (double sampleRate, double freq) noexcept
    {
        coeff = (float) (1.0 - std::exp (-2.0 * 3.14159265358979323846 * freq / sampleRate));
    }

    void setTimeConstant (double sampleRate, double seconds) noexcept
    {
        coeff = seconds <= 0.0 ? 1.0f : (float) (1.0 - std::exp (-1.0 / (seconds * sampleRate)));
    }

    void reset (float value = 0.0f) noexcept { state = value; }
    float process (float x) noexcept { state += coeff * (x - state); return state; }
    float value() const noexcept { return state; }

private:
    float coeff = 1.0f, state = 0.0f;
};

inline float dbToGain (float db) noexcept { return std::pow (10.0f, db * 0.05f); }
inline float gainToDb (float gain) noexcept { return 20.0f * std::log10 (gain < 1.0e-9f ? 1.0e-9f : gain); }

} // namespace guitarrero
