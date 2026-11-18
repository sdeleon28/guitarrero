#include "guitarrero/Boost.h"

#include <cmath>

namespace guitarrero
{

namespace
{
    // Clipping knee relative to digital full scale. A guitar peaking around
    // -12 dBFS lands just into the knee with the drive at minimum.
    constexpr float kneeLevel = 0.25f;
}

void Boost::prepare (double sampleRate) noexcept
{
    sr = sampleRate;
    hpCoeff = (float) (1.0 - std::exp (-2.0 * 3.14159265358979323846 * 720.0 / sr));
    lpCoeff = (float) (1.0 - std::exp (-2.0 * 3.14159265358979323846 * 6500.0 / sr));
    inputHp.setHighPass (sr, 60.0);
    setParams (0.2f, 0.5f, 0.5f);
    reset();
}

void Boost::reset() noexcept
{
    hpState = lpState = 0.0f;
    prevU = 0.0f;
    prevF = clipAntiderivative (0.0f);
    toneShelf.reset();
    inputHp.reset();
}

void Boost::setParams (float drive, float tone, float level) noexcept
{
    // Gain of the clipping path: (51k + 500k * drive) / 4.7k in the original circuit.
    driveGain = 10.8f + 106.0f * drive * drive;
    toneShelf.setHighShelf (sr, 1800.0, 0.6, -9.0 + 18.0 * tone);
    levelGain = dbToGain (-18.0f + 30.0f * level);
}

// Antiderivative of knee * tanh (x / knee).
float Boost::clipAntiderivative (float x) noexcept
{
    const float a = std::fabs (x) / kneeLevel;
    return kneeLevel * kneeLevel * (a + std::log1p (std::exp (-2.0f * a)) - 0.69314718f);
}

void Boost::process (float* data, int numSamples) noexcept
{
    for (int i = 0; i < numSamples; ++i)
    {
        const float x = inputHp.process (data[i]);

        hpState += hpCoeff * (x - hpState);
        const float u = driveGain * (x - hpState);

        const float f = clipAntiderivative (u);
        const float du = u - prevU;
        float clipped;
        if (std::fabs (du) > 1.0e-5f)
            clipped = (f - prevF) / du;
        else
            clipped = kneeLevel * std::tanh (0.5f * (u + prevU) / kneeLevel);
        prevU = u;
        prevF = f;

        float y = x + clipped;
        lpState += lpCoeff * (y - lpState);
        y = toneShelf.process (lpState);
        data[i] = y * levelGain;
    }
}

} // namespace guitarrero
