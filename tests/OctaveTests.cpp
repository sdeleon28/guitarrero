#include "TestFramework.h"
#include "TestHelpers.h"

#include <chrono>
#include <complex>

#include "guitarrero/OctaveShifter.h"

using namespace guitarrero;
using namespace helpers;

namespace
{
    constexpr double sr = 48000.0;
    constexpr double pi = 3.14159265358979323846;

    double db (double linear) { return 20.0 * std::log10 (linear + 1.0e-12); }

    /// Runs a signal through a downtuner or an uptuner block, as the chain would, Mix at the given setting.
    std::vector<float> octave (const char* kind, const std::vector<float>& in, float mix = 1.0f, double rate = sr)
    {
        auto block = findBlockType (kind)->create (resources(), "");
        block->setParam (0, mix);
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

TEST_CASE ("Octave: a downtuner plays a note an octave lower, and only that")
{
    for (double hz : { 110.0, 220.0, 440.0, 880.0, 1760.0 })
    {
        const auto in = sine (hz, sr, 48000, 0.1f);
        const auto out = octave ("downtuner", in);
        const double share = shareOf (out, { hz / 2.0 }, 24000, 24000);
        const double gain = db (rms (out.data() + 24000, 24000) / rms (in.data() + 24000, 24000));
        std::printf ("    %6.0f Hz -> %6.0f Hz: everything else %6.1f dB, level %+5.2f dB\n", hz, hz / 2.0, 10.0 * std::log10 (std::max (1.0e-12, 1.0 - share)), gain);
        CHECK (share > 0.999);
        CHECK (std::fabs (gain) < 1.5);
        CHECK (amplitudeAt (out, hz, 24000, 24000) < 0.001);      // the guitar itself is gone
    }
}

TEST_CASE ("Octave: an uptuner plays a note an octave higher, and only that")
{
    for (double hz : { 82.4, 110.0, 220.0, 440.0, 880.0, 1760.0 })
    {
        const auto in = sine (hz, sr, 48000, 0.1f);
        const auto out = octave ("uptuner", in);
        const double share = shareOf (out, { hz * 2.0 }, 24000, 24000);
        const double gain = db (rms (out.data() + 24000, 24000) / rms (in.data() + 24000, 24000));
        std::printf ("    %6.1f Hz -> %6.1f Hz: everything else %6.1f dB, level %+5.2f dB\n", hz, hz * 2.0, 10.0 * std::log10 (std::max (1.0e-12, 1.0 - share)), gain);
        CHECK (share > 0.999);
        CHECK (std::fabs (gain) < 1.5);
        CHECK (amplitudeAt (out, hz, 24000, 24000) < 0.001);
    }
}

TEST_CASE ("Octave: a low E with its harmonics keeps them all, an octave away, with nothing between them")
{
    const double e2 = 82.41;
    const auto in = note ({ e2 }, 96000);

    for (const char* kind : { "downtuner", "uptuner" })
    {
        const bool down = std::string (kind) == "downtuner";
        const double f0 = down ? e2 / 2.0 : e2 * 2.0;
        const auto out = octave (kind, in);

        std::vector<double> harmonics;
        for (int h = 1; f0 * h < 9000.0; ++h)
            harmonics.push_back (f0 * h);
        // A quarter of a second: long enough to tell harmonics 41 Hz apart, short enough not to
        // count a cent or two of drift, which no one hears, as something else.
        const double share = shareOf (out, harmonics, 48000, 12000);
        std::printf ("    %-9s off the new harmonics: %6.1f dB\n", kind, 10.0 * std::log10 (std::max (1.0e-12, 1.0 - share)));
        CHECK (share > (down ? 0.995 : 0.97));

        // The new fundamental is there, as loud as the old one was, give or take.
        CHECK_NEAR (db (amplitudeAt (out, f0, 48000, 48000)), db (amplitudeAt (in, e2, 48000, 48000)), 3.0);
    }
}

TEST_CASE ("Octave: a power chord comes out as the same chord an octave away")
{
    const double e2 = 82.41, b2 = e2 * 1.5, e3 = e2 * 2.0;     // tuned pure, so that shared harmonics fall together
    const auto in = note ({ e2, b2, e3 }, 96000, 0.07f);

    for (const char* kind : { "downtuner", "uptuner" })
    {
        const double ratio = std::string (kind) == "downtuner" ? 0.5 : 2.0;
        const auto out = octave (kind, in);
        std::vector<double> partials;
        for (double f0 : { e2, b2, e3 })
            for (int h = 1; f0 * h < 5000.0; ++h)
                partials.push_back (ratio * f0 * h);
        // Harmonics the strings share are counted once.
        std::sort (partials.begin(), partials.end());
        partials.erase (std::unique (partials.begin(), partials.end(), [] (double a, double b) { return b - a < 0.01; }), partials.end());
        const double share = shareOf (out, partials, 48000, 12000);
        std::printf ("    %-9s off the chord's partials: %6.1f dB\n", kind, 10.0 * std::log10 (std::max (1.0e-12, 1.0 - share)));
        CHECK (share > 0.9);
    }
}

TEST_CASE ("Octave: the attack of a note comes out within a few milliseconds")
{
    std::vector<float> in (48000, 0.0f);
    const auto pluck = helpers::pluck (110.0, sr, 24000, 0.3f);
    std::copy (pluck.begin(), pluck.end(), in.begin() + 12000);

    for (const char* kind : { "downtuner", "uptuner" })
    {
        const auto out = octave (kind, in);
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
        std::printf ("    %-9s attack %d ms late\n", kind, late);
        CHECK (late >= 0);
        CHECK (late <= 8);
    }
}

TEST_CASE ("Octave: Mix brings the guitar back under the octave, and at zero is the guitar untouched")
{
    const auto in = sine (220.0, sr, 48000, 0.1f);

    const auto dry = octave ("downtuner", in, 0.0f);
    for (size_t i = 0; i < in.size(); ++i)
        REQUIRE (dry[i] == in[i]);

    // Half way, both are there and about equally loud, and together as loud as either alone.
    const auto both = octave ("downtuner", in, 0.5f);
    const double guitar = amplitudeAt (both, 220.0, 24000, 24000), octaveDown = amplitudeAt (both, 110.0, 24000, 24000);
    CHECK_NEAR (db (guitar), db (octaveDown), 1.5);
    CHECK_NEAR (db (rms (both.data() + 24000, 24000)), db (rms (in.data() + 24000, 24000)), 1.5);
}

TEST_CASE ("Octave: silence stays silent, a loud chord stays bounded, and it works at other sample rates")
{
    for (const char* kind : { "downtuner", "uptuner" })
    {
        const auto quiet = octave (kind, std::vector<float> (24000, 0.0f));
        CHECK (peak (quiet) == 0.0f);

        // A full-scale chord, hit after silence and stopped dead.
        std::vector<float> loud (72000, 0.0f);
        const auto chord = note ({ 82.41, 123.47, 164.81, 207.65, 246.94, 329.63 }, 36000, 0.25f);
        std::copy (chord.begin(), chord.end(), loud.begin() + 12000);
        const auto out = octave (kind, loud);
        CHECK (allFinite (out));
        CHECK (peak (out) < 4.0f);
        CHECK (rms (out.data() + 66000, 6000) < 1.0e-3);       // and it dies away after

        const double ratio = std::string (kind) == "downtuner" ? 0.5 : 2.0;
        for (double rate : { 44100.0, 96000.0 })
        {
            const auto in = sine (440.0, rate, (int) rate, 0.1f);
            const auto shifted = octave (kind, in, 1.0f, rate);
            const double share = shareOf (shifted, { 440.0 * ratio }, (int) rate / 2, (int) rate / 2, rate);
            std::printf ("    %-9s at %5.0f Hz: everything else %6.1f dB\n", kind, rate, 10.0 * std::log10 (std::max (1.0e-12, 1.0 - share)));
            CHECK (share > 0.999);
        }
    }
}

TEST_CASE ("Octave: the shifter is cheap enough to run beside an amp on a phone")
{
    const auto in = note ({ 82.41, 123.47, 164.81 }, 48000 * 4, 0.1f);
    for (auto direction : { OctaveShifter::Direction::down, OctaveShifter::Direction::up })
    {
        OctaveShifter shifter;
        shifter.prepare (sr, direction);
        auto buffer = in;
        const auto start = std::chrono::steady_clock::now();
        for (int pos = 0; pos + 64 <= (int) buffer.size(); pos += 64)
            shifter.process (buffer.data() + pos, 64);
        const double load = 100.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count() / 4.0;
        std::printf ("    %-4s %d bands, %4.1f%% of one core, attack after %.1f ms\n", direction == OctaveShifter::Direction::down ? "down" : "up",
                     shifter.numBands(), load, 1000.0 * shifter.latencySamples() / sr);
        CHECK (load < 15.0);
        CHECK (shifter.latencySamples() <= (int) (0.005 * sr));
    }
}
