#include "TestFramework.h"
#include "TestHelpers.h"

#include <chrono>
#include <complex>

#include "guitarrero/PitchShifter.h"

using namespace guitarrero;
using namespace helpers;

namespace
{
    constexpr double sr = 48000.0;
    constexpr double pi = 3.14159265358979323846;

    double db (double linear) { return 20.0 * std::log10 (linear + 1.0e-12); }

    constexpr int shiftSteps = 25;

    double ratioOf (int semitones) { return std::pow (2.0, semitones / 12.0); }

    /// Runs a signal through a Transpose block, as the chain would, at a shift and a Mix.
    std::vector<float> transpose (int semitones, const std::vector<float>& in, float mix = 1.0f, double rate = sr)
    {
        auto block = findBlockType ("transpose")->create (resources(), "");
        block->setParam (0, stepValue (semitones + 12, shiftSteps));
        block->setParam (1, mix);
        block->prepare (rate);
        std::vector<float> out = in, right (in.size());
        for (int pos = 0; pos < (int) in.size(); pos += 128)
        {
            const int n = std::min (128, (int) in.size() - pos);
            block->process (out.data() + pos, right.data() + pos, n, {});
        }
        return out;
    }

    /// The sinusoid at a frequency that best fits a stretch of a signal, weighted to fade in and
    /// out so that other sinusoids a few hertz away hardly count: its power, as a share of the
    /// stretch's power measured the same way.
    double fitShare (const std::vector<float>& x, double hz, int from, int length, double rate = sr)
    {
        double cc = 0.0, ss = 0.0, cs = 0.0, xc = 0.0, xs = 0.0, xx = 0.0;
        for (int n = 0; n < length; ++n)
        {
            const double w = 0.5 - 0.5 * std::cos (2.0 * pi * (n + 0.5) / length);
            const double c = std::cos (2.0 * pi * hz * n / rate), s = std::sin (2.0 * pi * hz * n / rate), v = x[(size_t) (from + n)];
            cc += w * c * c; ss += w * s * s; cs += w * c * s;
            xc += w * v * c; xs += w * v * s; xx += w * v * v;
        }
        const double det = cc * ss - cs * cs;
        const double a = (xc * ss - xs * cs) / det, b = (xs * cc - xc * cs) / det;
        return (a * a * cc + 2.0 * a * b * cs + b * b * ss) / std::max (xx, 1.0e-30);
    }

    /// The amplitude of the sinusoid at a frequency in a stretch of a signal.
    double amplitudeAt (const std::vector<float>& x, double hz, int from, int length, double rate = sr)
    {
        double xx = 0.0, weights = 0.0;
        for (int n = 0; n < length; ++n)
        {
            const double w = 0.5 - 0.5 * std::cos (2.0 * pi * (n + 0.5) / length);
            xx += w * (double) x[(size_t) (from + n)] * x[(size_t) (from + n)];
            weights += w;
        }
        return std::sqrt (2.0 * fitShare (x, hz, from, length, rate) * xx / weights);
    }

    /// How much of a stretch of a signal is the given sinusoids, from 0 to 1, by power.
    double shareOf (const std::vector<float>& x, const std::vector<double>& hz, int from, int length, double rate = sr)
    {
        double share = 0.0;
        for (double f : hz)
            share += fitShare (x, f, from, length, rate);
        return share;
    }

    /// A steady note with harmonics falling off as 1/h, up to about 5 kHz.
    std::vector<float> note (std::initializer_list<double> fundamentals, int numSamples, float amplitude = 0.1f)
    {
        std::vector<float> out ((size_t) numSamples, 0.0f);
        int voice = 0;
        for (double f0 : fundamentals)
        {
            ++voice;
            for (int h = 1; f0 * h < 5000.0; ++h)
            {
                const double phase = 0.7 * h + 1.3 * voice;
                for (int i = 0; i < numSamples; ++i)
                    out[(size_t) i] += amplitude / (float) h * (float) std::sin (2.0 * pi * f0 * h * i / sr + phase);
            }
        }
        return out;
    }
}

TEST_CASE ("Transpose: the shift is a whole number of semitones from an octave down to an octave up, at 0 by default")
{
    const auto& type = *findBlockType ("transpose");
    const auto& shift = type.params[(size_t) type.findParam ("shift")];
    CHECK (shift.steps == shiftSteps);
    CHECK (shift.text (shift.defaultValue) == "0 st");
    CHECK (shift.text (0.0f) == "-12 st");
    CHECK (shift.text (1.0f) == "+12 st");
    CHECK (shift.text (stepValue (19, shiftSteps)) == "+7 st");

    // The octave blocks it replaced still play in the tones that have them, but are no longer offered.
    for (const char* old : { "downtuner", "uptuner" })
        CHECK (findBlockType (old)->retired);
    const auto in = sine (220.0, sr, 48000, 0.1f);
    for (auto [old, hz] : { std::pair { "downtuner", 110.0 }, std::pair { "uptuner", 440.0 } })
    {
        auto block = findBlockType (old)->create (resources(), "");
        block->setParam (0, 1.0f);
        block->prepare (sr);
        auto out = in, right = in;
        for (int pos = 0; pos < (int) out.size(); pos += 128)
            block->process (out.data() + pos, right.data() + pos, 128, {});
        CHECK (shareOf (out, { hz }, 24000, 24000) > 0.999);
    }
}

TEST_CASE ("Transpose: a note comes out the chosen number of semitones away, at its level, and only that")
{
    for (int semitones : { -12, -7, -5, -1, 1, 5, 7, 12 })
        for (double hz : { 110.0, 440.0, 1320.0 })
        {
            const auto in = sine (hz, sr, 48000, 0.1f);
            const auto out = transpose (semitones, in);
            const double to = hz * ratioOf (semitones);
            const double share = shareOf (out, { to }, 24000, 24000);
            const double gain = db (rms (out.data() + 24000, 24000) / rms (in.data() + 24000, 24000));
            std::printf ("    %+3d st %6.0f Hz -> %7.1f Hz: everything else %6.1f dB, level %+5.2f dB\n", semitones, hz, to,
                         10.0 * std::log10 (std::max (1.0e-12, 1.0 - share)), gain);
            CHECK (share > 0.995);
            CHECK (std::fabs (gain) < 1.5);
            CHECK (amplitudeAt (out, hz, 24000, 24000) < 0.002);      // the guitar itself is gone
        }
}

TEST_CASE ("Transpose: a low E with its harmonics keeps them all, moved, with little between them")
{
    const double e2 = 82.41;
    const auto in = note ({ e2 }, 96000);

    for (int semitones : { -12, -7, -2, 2, 7, 12 })
    {
        const double f0 = e2 * ratioOf (semitones);
        const auto out = transpose (semitones, in);

        std::vector<double> harmonics;
        for (int h = 1; f0 * h < 9000.0; ++h)
            harmonics.push_back (f0 * h);
        // A quarter of a second: long enough to tell harmonics apart, short enough not to
        // count a cent or two of drift, which no one hears, as something else.
        const double share = shareOf (out, harmonics, 48000, 12000);
        std::printf ("    %+3d st off the new harmonics: %6.1f dB\n", semitones, 10.0 * std::log10 (std::max (1.0e-12, 1.0 - share)));
        CHECK (share > (semitones == -12 ? 0.995 : 0.97));

        // The new fundamental is there, as loud as the old one was, give or take.
        CHECK_NEAR (db (amplitudeAt (out, f0, 48000, 12000)), db (amplitudeAt (in, e2, 48000, 12000)), 3.0);
    }
}

TEST_CASE ("Transpose: a power chord comes out as the same chord, moved")
{
    const double e2 = 82.41, b2 = e2 * 1.5, e3 = e2 * 2.0;     // tuned pure, so that shared harmonics fall together
    const auto in = note ({ e2, b2, e3 }, 96000, 0.07f);

    for (int semitones : { -12, -5, 5, 12 })
    {
        const auto out = transpose (semitones, in);
        std::vector<double> partials;
        for (double f0 : { e2, b2, e3 })
            for (int h = 1; f0 * h < 5000.0; ++h)
                partials.push_back (ratioOf (semitones) * f0 * h);
        // Harmonics the strings share are counted once.
        std::sort (partials.begin(), partials.end());
        partials.erase (std::unique (partials.begin(), partials.end(), [] (double a, double b) { return b - a < 0.01; }), partials.end());
        const double share = shareOf (out, partials, 48000, 12000);
        std::printf ("    %+3d st off the chord's partials: %6.1f dB\n", semitones, 10.0 * std::log10 (std::max (1.0e-12, 1.0 - share)));
        CHECK (share > 0.9);
    }
}

TEST_CASE ("Transpose: the attack of a note comes out within a few milliseconds")
{
    std::vector<float> in (48000, 0.0f);
    const auto pluck = helpers::pluck (110.0, sr, 24000, 0.3f);
    std::copy (pluck.begin(), pluck.end(), in.begin() + 12000);

    for (int semitones : { -12, -5, 7, 12 })
    {
        const auto out = transpose (semitones, in);
        // When the output first reaches a tenth of its loudest, against when the guitar did, in 1 ms steps.
        const auto onset = [] (const std::vector<float>& x)
        {
            std::vector<double> env;
            for (size_t pos = 0; pos + 48 <= x.size(); pos += 48)
                env.push_back (rms (x.data() + pos, 48));
            const double top = *std::max_element (env.begin(), env.end());
            return (int) (std::find_if (env.begin(), env.end(), [top] (double e) { return e > 0.1 * top; }) - env.begin());
        };
        const int late = onset (out) - onset (in);
        std::printf ("    %+3d st attack %d ms late\n", semitones, late);
        CHECK (late >= 0);
        CHECK (late <= 8);
    }
}

TEST_CASE ("Transpose: at 0, or with Mix down, the guitar goes through untouched; half way both are heard")
{
    const auto in = sine (220.0, sr, 48000, 0.1f);
    for (const auto& out : { transpose (0, in), transpose (-12, in, 0.0f) })
        for (size_t i = 0; i < in.size(); ++i)
            REQUIRE (out[i] == in[i]);

    // Half way, both are there and about equally loud, and together as loud as either alone.
    const auto both = transpose (-12, in, 0.5f);
    CHECK_NEAR (db (amplitudeAt (both, 220.0, 24000, 24000)), db (amplitudeAt (both, 110.0, 24000, 24000)), 1.5);
    CHECK_NEAR (db (rms (both.data() + 24000, 24000)), db (rms (in.data() + 24000, 24000)), 1.5);
}

TEST_CASE ("Transpose: the shift can be changed while playing, gliding to the new pitch without a click")
{
    auto block = findBlockType ("transpose")->create (resources(), "");
    block->setParam (0, stepValue (12, shiftSteps));       // 0: the guitar as it is
    block->setParam (1, 1.0f);
    block->prepare (sr);
    const auto in = sine (220.0, sr, 4 * 48000, 0.1f);
    auto out = in, right = in;
    for (int pos = 0; pos < (int) out.size(); pos += 128)
    {
        const double second = pos / sr;
        block->setParam (0, stepValue (12 + (second < 1.0 ? 0 : second < 2.0 ? -7 : second < 3.0 ? 0 : -5), shiftSteps));
        block->process (out.data() + pos, right.data() + pos, 128, {});
    }

    // Each stretch plays its pitch once settled, and no sample jumps further than the music does.
    CHECK (shareOf (out, { 220.0 }, 24000, 24000) > 0.999);
    CHECK (shareOf (out, { 220.0 * ratioOf (-7) }, 72000, 24000) > 0.99);
    CHECK (shareOf (out, { 220.0 }, 120000, 24000) > 0.999);
    CHECK (shareOf (out, { 220.0 * ratioOf (-5) }, 168000, 24000) > 0.99);
    float biggestStep = 0.0f;
    for (size_t i = 1; i < out.size(); ++i)
        biggestStep = std::max (biggestStep, std::fabs (out[i] - out[i - 1]));
    CHECK (biggestStep < 0.05f);         // a 0.1 sine at 220 Hz moves at most 0.003 a sample; a click is far more
}

TEST_CASE ("Transpose: silence stays silent, a loud chord stays bounded, and it works at other sample rates")
{
    for (int semitones : { -12, -7, 7, 12 })
    {
        const auto quiet = transpose (semitones, std::vector<float> (24000, 0.0f));
        CHECK (peak (quiet) == 0.0f);

        // A full-scale chord, hit after silence and stopped dead.
        std::vector<float> loud (72000, 0.0f);
        const auto chord = note ({ 82.41, 123.47, 164.81, 207.65, 246.94, 329.63 }, 36000, 0.25f);
        std::copy (chord.begin(), chord.end(), loud.begin() + 12000);
        const auto out = transpose (semitones, loud);
        CHECK (allFinite (out));
        CHECK (peak (out) < 4.0f);
        CHECK (rms (out.data() + 66000, 6000) < 1.0e-3);       // and it dies away after

        for (double rate : { 44100.0, 96000.0 })
        {
            const auto in = sine (440.0, rate, (int) rate, 0.1f);
            const auto shifted = transpose (semitones, in, 1.0f, rate);
            const double share = shareOf (shifted, { 440.0 * ratioOf (semitones) }, (int) rate / 2, (int) rate / 2, rate);
            std::printf ("    %+3d st at %5.0f Hz: everything else %6.1f dB\n", semitones, rate, 10.0 * std::log10 (std::max (1.0e-12, 1.0 - share)));
            CHECK (share > 0.995);
        }
    }
}

TEST_CASE ("Transpose: the shifter is cheap enough to run beside an amp on a phone")
{
    const auto in = note ({ 82.41, 123.47, 164.81 }, 48000 * 4, 0.1f);
    for (int semitones : { -12, -5, 7, 12 })
    {
        PitchShifter shifter;
        shifter.prepare (sr);
        shifter.setSemitones (semitones);
        auto buffer = in;
        const auto start = std::chrono::steady_clock::now();
        for (int pos = 0; pos + 64 <= (int) buffer.size(); pos += 64)
            shifter.process (buffer.data() + pos, 64);
        const double load = 100.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count() / 4.0;
        std::printf ("    %+3d st: %d bands, %4.1f%% of one core, attack after %.1f ms\n", semitones,
                     shifter.numBands(), load, 1000.0 * shifter.latencySamples() / sr);
        CHECK (load < 15.0);
        CHECK (shifter.latencySamples() <= (int) (0.005 * sr));
    }
}
