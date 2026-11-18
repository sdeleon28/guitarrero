#include "TestFramework.h"
#include "TestHelpers.h"

#include <cstring>

#include "guitarrero/Biquad.h"
#include "guitarrero/Boost.h"
#include "guitarrero/CabConvolver.h"
#include "guitarrero/Delay.h"
#include "guitarrero/NoiseGate.h"
#include "guitarrero/Reverb.h"

using namespace guitarrero;
using namespace helpers;

static const double sr = 48000.0;

static double measureGainDb (Biquad filter, double freq)
{
    auto x = sine (freq, sr, 48000, 0.5f);
    filter.reset();
    filter.processBlock (x.data(), (int) x.size());
    return 20.0 * std::log10 (rms (x.data() + 24000, 24000) / (0.5 / std::sqrt (2.0)));
}

TEST_CASE ("Biquad: peak filter boosts its centre and leaves distant frequencies alone")
{
    Biquad f;
    f.setPeak (sr, 1000.0, 1.0, 6.0);
    CHECK_NEAR (measureGainDb (f, 1000.0), 6.0, 0.1);
    CHECK_NEAR (measureGainDb (f, 50.0), 0.0, 0.2);
    CHECK_NEAR (measureGainDb (f, 15000.0), 0.0, 0.3);
    CHECK_NEAR (20.0 * std::log10 (f.magnitudeAt (sr, 1000.0)), 6.0, 0.01);
}

TEST_CASE ("Biquad: shelves reach their gain and are flat at 0.5")
{
    Biquad low, high, flat;
    low.setLowShelf (sr, 110.0, 0.7, -12.0);
    high.setHighShelf (sr, 2800.0, 0.7, 9.0);
    flat.setHighShelf (sr, 2800.0, 0.7, 0.0);
    CHECK_NEAR (measureGainDb (low, 20.0), -12.0, 0.5);
    CHECK_NEAR (measureGainDb (low, 5000.0), 0.0, 0.1);
    CHECK_NEAR (measureGainDb (high, 16000.0), 9.0, 0.3);
    CHECK_NEAR (measureGainDb (flat, 3000.0), 0.0, 0.01);
}

TEST_CASE ("Biquad: high-pass and low-pass are 3 dB down at cutoff")
{
    Biquad hp, lp;
    hp.setHighPass (sr, 100.0);
    lp.setLowPass (sr, 4000.0);
    CHECK_NEAR (measureGainDb (hp, 100.0), -3.0, 0.15);
    CHECK_NEAR (measureGainDb (lp, 4000.0), -3.0, 0.15);
    CHECK (measureGainDb (hp, 25.0) < -20.0);
    CHECK (measureGainDb (lp, 16000.0) < -20.0);
}

TEST_CASE ("NoiseGate: silences signal below threshold and passes signal above it")
{
    NoiseGate gate;
    gate.prepare (sr);
    gate.setThresholdDb (-50.0f);
    gate.reset();

    auto quiet = sine (200.0, sr, 24000, dbToGain (-65.0f));
    gate.process (quiet.data(), (int) quiet.size());
    CHECK (rms (quiet.data() + 12000, 12000) < dbToGain (-110.0f));
    CHECK (! gate.isOpen());

    auto loud = sine (200.0, sr, 24000, dbToGain (-20.0f));
    const auto reference = loud;
    gate.process (loud.data(), (int) loud.size());
    CHECK (gate.isOpen());
    CHECK_NEAR (rms (loud.data() + 12000, 12000), rms (reference.data() + 12000, 12000), 1.0e-4);
    // It must open quickly enough not to swallow the pick attack.
    CHECK (std::fabs (loud[240] - reference[240]) < 0.02f * dbToGain (-20.0f));
}

TEST_CASE ("NoiseGate: holds open through a decaying note, then closes")
{
    NoiseGate gate;
    gate.prepare (sr);
    gate.setThresholdDb (-45.0f);
    gate.reset();

    auto burst = sine (150.0, sr, 4800, 0.3f);
    gate.process (burst.data(), (int) burst.size());
    CHECK (gate.isOpen());

    std::vector<float> silence (48000, 0.0f);
    gate.process (silence.data(), 480); // 10 ms later: still within the hold time
    CHECK (gate.isOpen());
    gate.process (silence.data(), 24000);
    CHECK (! gate.isOpen());
    CHECK (gate.currentGain() < 0.01f);
}

TEST_CASE ("NoiseGate: shuts within a few milliseconds of a note being muted, however far it has to fall")
{
    NoiseGate gate;
    gate.prepare (sr);
    gate.setThresholdDb (-45.0f);
    gate.setCloseDb (24.0f);
    gate.setHoldMs (0.0f);
    gate.setReleaseMs (10.0f);
    gate.reset();

    auto note = sine (110.0, sr, 9600, dbToGain (-6.0f));
    gate.process (note.data(), (int) note.size());
    CHECK (gate.isOpen());

    // The palm comes down: 63 dB of fall to the closing level, gone in an instant.
    std::vector<float> muted (4800, 0.0f);
    const int window = (int) std::ceil (NoiseGate::detectorWindow * sr) + 300;
    gate.process (muted.data(), window - 600);
    CHECK (gate.isOpen());
    gate.process (muted.data(), 600);
    CHECK (! gate.isOpen());
    gate.process (muted.data(), 2400);     // 50 ms on
    CHECK (gate.currentGain() < dbToGain (-40.0f));
}

TEST_CASE ("NoiseGate: lets a chord ring down to the closing level, well below the threshold")
{
    NoiseGate gate;
    gate.prepare (sr);
    gate.setThresholdDb (-45.0f);
    gate.setCloseDb (18.0f);
    gate.setHoldMs (0.0f);     // nothing but the detector keeps it open between the cycles of the low E
    gate.setReleaseMs (25.0f);
    gate.reset();

    // An open low E fading 20 dB a second from -15 dBFS: it passes the threshold at 1.5 s
    // and the closing level, -63 dBFS, at 2.4 s.
    const int length = (int) (3.0 * sr), chunk = 240;
    std::vector<float> chord ((size_t) length);
    for (int i = 0; i < length; ++i)
        chord[(size_t) i] = dbToGain (-15.0f - 20.0f * (float) (i / sr)) * (float) std::sin (2.0 * 3.14159265358979323846 * 82.41 * i / sr);
    const auto reference = chord;

    double firstShut = -1.0;
    for (int start = 0; start < length; start += chunk)
    {
        gate.process (chord.data() + start, chunk);
        if (! gate.isOpen() && firstShut < 0.0)
            firstShut = (start + chunk) / sr;
    }
    std::printf ("    chord shut at %.2f s\n", firstShut);
    CHECK (firstShut > 2.3);
    CHECK (firstShut < 2.45);

    // Below the threshold the tail is let through untouched.
    const int at = (int) (2.0 * sr);
    CHECK_NEAR (rms (chord.data() + at, 4800), rms (reference.data() + at, 4800), 1.0e-7);
}

TEST_CASE ("NoiseGate: hold keeps it open, release sets the fade, depth how far down it goes")
{
    const auto stopAfterNote = [] (NoiseGate& gate)
    {
        gate.prepare (sr);
        gate.setThresholdDb (-45.0f);
        gate.setCloseDb (12.0f);
        gate.reset();
        auto note = sine (220.0, sr, 4800, 0.3f);
        gate.process (note.data(), (int) note.size());
    };
    std::vector<float> silence (48000, 0.0f);
    const int window = (int) std::ceil (NoiseGate::detectorWindow * sr) + 300;

    NoiseGate held;
    held.setHoldMs (50.0f);
    stopAfterNote (held);
    const int detected = (int) std::ceil (NoiseGate::detectorWindow * sr);
    held.process (silence.data(), detected + 2300);     // most of the way through the hold
    CHECK (held.isOpen());
    held.process (silence.data(), 400);
    CHECK (! held.isOpen());

    NoiseGate released;
    released.setHoldMs (0.0f);
    released.setReleaseMs (100.0f);
    stopAfterNote (released);
    released.process (silence.data(), window);
    CHECK (! released.isOpen());
    CHECK (released.currentGain() > 0.6f);            // only just shut
    released.process (silence.data(), 4800);          // the release time later: 40 dB down
    CHECK_NEAR (20.0 * std::log10 (released.currentGain()), -40.0, 2.5);
    released.process (silence.data(), 24000);
    CHECK (released.currentGain() == 0.0f);           // and on to silence, not to denormals

    NoiseGate shallow;
    shallow.setHoldMs (0.0f);
    shallow.setReleaseMs (10.0f);
    shallow.setDepthDb (-30.0f);
    stopAfterNote (shallow);
    shallow.process (silence.data(), 24000);
    CHECK (! shallow.isOpen());
    CHECK_NEAR (shallow.currentGain(), dbToGain (-30.0f), 1.0e-4f);

    shallow.reset();     // a shut gate starts at its depth, not in silence
    CHECK_NEAR (shallow.currentGain(), dbToGain (-30.0f), 1.0e-4f);
}

TEST_CASE ("NoiseGate: disabled gate is transparent")
{
    NoiseGate gate;
    gate.prepare (sr);
    gate.setThresholdDb (-120.0f);
    gate.reset();
    auto x = sine (300.0, sr, 4800, 0.001f);
    const auto reference = x;
    gate.process (x.data(), (int) x.size());
    CHECK_NEAR (rms (x), rms (reference), 1.0e-7);
}

TEST_CASE ("Boost: emphasises mids over lows and stays bounded")
{
    const auto gainAt = [] (double freq)
    {
        Boost b;
        b.prepare (sr);
        b.setParams (0.0f, 0.5f, 0.6f);
        auto x = sine (freq, sr, 24000, 0.003f); // small signal: below the clipping knee
        b.process (x.data(), (int) x.size());
        return 20.0 * std::log10 (rms (x.data() + 12000, 12000) / (0.003 / std::sqrt (2.0)));
    };

    CHECK (gainAt (1500.0) - gainAt (100.0) > 12.0);

    Boost b;
    b.prepare (sr);
    b.setParams (1.0f, 1.0f, 1.0f);
    auto hot = sine (800.0, sr, 24000, 1.0f);
    b.process (hot.data(), (int) hot.size());
    CHECK (allFinite (hot));
    CHECK (peak (hot) < 12.0f);
}

TEST_CASE ("Boost: clipping compresses loud signals")
{
    const auto outputRms = [] (float amplitude)
    {
        Boost b;
        b.prepare (sr);
        b.setParams (0.5f, 0.5f, 0.6f);
        auto x = sine (1000.0, sr, 24000, amplitude);
        b.process (x.data(), (int) x.size());
        return rms (x.data() + 12000, 12000);
    };
    // 20 dB more input must give much less than 20 dB more output.
    CHECK (20.0 * std::log10 (outputRms (0.5f) / outputRms (0.05f)) < 12.0);
}

TEST_CASE ("CabConvolver: an impulse reproduces the impulse response")
{
    std::vector<float> ir (300);
    for (size_t i = 0; i < ir.size(); ++i)
        ir[i] = std::sin (0.37f * (float) i) * std::exp (-0.02f * (float) i);

    CabConvolver cab;
    cab.setImpulseResponse (ir.data(), (int) ir.size(), sr);
    cab.prepare (sr, 64);
    CHECK (cab.numTaps() == 300);

    std::vector<float> signal (512, 0.0f);
    signal[0] = 1.0f;
    for (int pos = 0; pos < 512; pos += 64)
        cab.process (signal.data() + pos, 64);

    for (size_t i = 0; i < 512; ++i)
        CHECK_NEAR (signal[i], i < ir.size() ? ir[i] : 0.0f, 1.0e-5);
}

TEST_CASE ("CabConvolver: optimised path matches the reference across uneven block sizes")
{
    const auto ir = readFloats (assetPath ("cabs/processed/mesa_os_57_m160.f32"));
    REQUIRE (ir.size() == 4096);

    CabConvolver cab;
    cab.setImpulseResponse (ir.data(), (int) ir.size(), sr);
    cab.prepare (sr, 256);

    std::vector<float> input (6000);
    unsigned int seed = 7;
    for (auto& s : input) { seed = seed * 1664525u + 1013904223u; s = (float) (seed >> 8) / 8388608.0f - 1.0f; }

    // Reference: direct convolution over the whole signal
    std::vector<float> reversed (ir.rbegin(), ir.rend());
    std::vector<float> padded (ir.size() - 1 + input.size(), 0.0f);
    std::memcpy (padded.data() + ir.size() - 1, input.data(), input.size() * sizeof (float));
    std::vector<float> expected (input.size());
    CabConvolver::convolveReference (padded.data(), reversed.data(), (int) ir.size(), expected.data(), (int) input.size());

    auto output = input;
    const int sizes[] = { 256, 1, 37, 128, 200, 64 };
    int pos = 0, k = 0;
    while (pos < (int) output.size())
    {
        const int n = std::min (sizes[k++ % 6], (int) output.size() - pos);
        cab.process (output.data() + pos, n);
        pos += n;
    }

    double maxError = 0.0;
    for (size_t i = 0; i < output.size(); ++i)
        maxError = std::fmax (maxError, std::fabs (output[i] - expected[i]));
    CHECK (maxError < 1.0e-3);
    CHECK (rms (output) > 0.05);
}

TEST_CASE ("CabConvolver: bundled cabinets are level matched")
{
    for (const char* name : { "mesa_os_57_m160", "ml_best", "bogren_gates", "bogren_clean" })
    {
        const auto ir = readFloats (assetPath (std::string ("cabs/processed/") + name + ".f32"));
        REQUIRE (! ir.empty());
        REQUIRE ((int) ir.size() <= CabConvolver::maxTaps);
        CHECK (allFinite (ir));

        CabConvolver cab;
        cab.setImpulseResponse (ir.data(), (int) ir.size(), sr);
        cab.prepare (sr, 256);

        // Mid-band tones should come out within a few dB of unity on average.
        double sum = 0.0;
        const double freqs[] = { 150.0, 300.0, 600.0, 1200.0, 2400.0 };
        for (double f : freqs)
        {
            cab.reset();
            auto x = sine (f, sr, 9600, 0.5f);
            for (int pos = 0; pos < 9600; pos += 256)
                cab.process (x.data() + pos, std::min (256, 9600 - pos));
            const double g = rms (x.data() + 4800, 4800) / (0.5 / std::sqrt (2.0));
            sum += g * g;
        }
        const double db = 10.0 * std::log10 (sum / 5.0);
        CHECK (db > -6.0);
        CHECK (db < 6.0);
    }
}

TEST_CASE ("CabConvolver: resamples the impulse response for other device rates")
{
    const auto ir = readFloats (assetPath ("cabs/processed/mesa_os_57_m160.f32"));
    const auto gainAt1k = [&ir] (double rate)
    {
        CabConvolver cab;
        cab.setImpulseResponse (ir.data(), (int) ir.size(), 48000.0);
        cab.prepare (rate, 256);
        const int n = (int) rate / 4;
        auto x = sine (1000.0, rate, n, 0.5f);
        for (int pos = 0; pos < n; pos += 256)
            cab.process (x.data() + pos, std::min (256, n - pos));
        return 20.0 * std::log10 (rms (x.data() + n / 2, n / 2));
    };
    CHECK_NEAR (gainAt1k (44100.0), gainAt1k (48000.0), 1.0);
    CHECK_NEAR (gainAt1k (96000.0), gainAt1k (48000.0), 1.0);
}

TEST_CASE ("Delay: first repeat arrives on the left after the set time, second on the right")
{
    Delay d;
    d.prepare (sr);
    d.setParams (0.25f, 0.5f);
    d.reset();

    const int n = 48000;
    std::vector<float> in ((size_t) n, 0.0f), l ((size_t) n), r ((size_t) n);
    in[0] = 1.0f;
    // Let the smoothed delay time settle before sending the impulse.
    std::vector<float> zeros ((size_t) n, 0.0f);
    d.process (zeros.data(), l.data(), r.data(), n);
    d.process (zeros.data(), l.data(), r.data(), n);
    d.process (in.data(), l.data(), r.data(), n);

    const auto peakIndex = [] (const std::vector<float>& v)
    {
        size_t best = 0;
        for (size_t i = 0; i < v.size(); ++i)
            if (std::fabs (v[i]) > std::fabs (v[best])) best = i;
        return (int) best;
    };

    CHECK_NEAR (peakIndex (l), 12000, 3);
    CHECK_NEAR (peakIndex (r), 24000, 6);
    CHECK (std::fabs (l[12000]) > 0.5f);
}

TEST_CASE ("Delay: repeats decay with feedback below one")
{
    Delay d;
    d.prepare (sr);
    d.setParams (0.1f, 0.95f);
    std::vector<float> in (4800), l (4800), r (4800);
    in = sine (440.0, sr, 4800, 0.5f);
    d.process (in.data(), l.data(), r.data(), 4800);

    std::vector<float> zeros (4800, 0.0f);
    double first = 0.0, last = 0.0;
    for (int block = 0; block < 400; ++block)
    {
        d.process (zeros.data(), l.data(), r.data(), 4800);
        if (block == 1) first = rms (l) + rms (r);
        last = rms (l) + rms (r);
        CHECK (allFinite (l));
    }
    CHECK (first > 0.01);
    CHECK (last < first * 0.01);
}

TEST_CASE ("Reverb: tail decays at roughly the requested time and is stereo")
{
    Reverb rev;
    rev.prepare (sr);
    rev.setDecay (1.5f);
    rev.reset();

    const int n = (int) sr * 4;
    std::vector<float> in ((size_t) n, 0.0f), l ((size_t) n), r ((size_t) n);
    auto burst = sine (800.0, sr, 2400, 0.5f);
    std::copy (burst.begin(), burst.end(), in.begin());
    rev.process (in.data(), l.data(), r.data(), n);

    CHECK (allFinite (l));
    CHECK (allFinite (r));

    const auto levelDb = [&] (double seconds)
    {
        const int start = (int) (seconds * sr);
        return 20.0 * std::log10 (rms (l.data() + start, 4800) + 1.0e-12);
    };

    const double early = levelDb (0.3), late = levelDb (1.3);
    const double rt60 = 60.0 / (early - late);
    CHECK (rt60 > 0.8);
    CHECK (rt60 < 2.2);
    CHECK (levelDb (3.8) < early - 80.0);

    // Left and right must be decorrelated.
    double cross = 0.0, el = 0.0, er = 0.0;
    for (int i = 9600; i < 48000; ++i)
    {
        cross += (double) l[(size_t) i] * r[(size_t) i];
        el += (double) l[(size_t) i] * l[(size_t) i];
        er += (double) r[(size_t) i] * r[(size_t) i];
    }
    CHECK (std::fabs (cross / std::sqrt (el * er)) < 0.5);
}

TEST_CASE ("Reverb: stays stable at the longest decay")
{
    Reverb rev;
    rev.prepare (sr);
    rev.setDecay (8.0f);
    std::vector<float> in (48000), l (48000), r (48000);
    unsigned int seed = 3;
    float maxPeak = 0.0f;
    for (int block = 0; block < 20; ++block)
    {
        for (auto& s : in) { seed = seed * 1664525u + 1013904223u; s = 0.25f * ((float) (seed >> 8) / 8388608.0f - 1.0f); }
        rev.process (in.data(), l.data(), r.data(), 48000);
        maxPeak = std::fmax (maxPeak, std::fmax (peak (l), peak (r)));
    }
    CHECK (std::isfinite (maxPeak));
    CHECK (maxPeak < 8.0f);
}
