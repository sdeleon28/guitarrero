#include "guitarrero/PitchShifter.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <map>
#include <mutex>

namespace guitarrero
{

namespace
{
    constexpr double pi = 3.14159265358979323846;

    // The bands. Their width grows with frequency from about 20 Hz in the bass, narrow enough
    // to hold the harmonics of a low E apart, which is what an octave down needs most. Wider
    // bands would answer sooner but mix harmonics, and mixed harmonics come out as notes that
    // were never played.
    constexpr double lowestHz = 50.0, highestHz = 7000.0;
    constexpr double widthAtZeroHz = 18.0, widthPerHz = 0.03;
    constexpr double bandsPerWidth = 1.25;

    // The high bands answer sooner than the low ones; they are held back to line up with
    // each other this late, so that an attack comes out in one piece.
    constexpr double alignSeconds = 0.004;

    // Neighbours holding the same harmonic are pulled into step at this rate per sample, once
    // their relation has held still for about this long. Going down they are pulled gently: held
    // harder, bands a little out of true pull against each other and a held note warbles.
    constexpr float pullDown = 0.005f, pullUp = 0.03f;
    constexpr double relationSeconds = 0.02;

    // Going up multiplies every wobble of a band's phase, so there each band's speed and level
    // are taken smoothed, over about these times.
    constexpr double upFreqSeconds = 0.006, upLevelSeconds = 0.005;

    using cd = std::complex<double>;

    /// Response of a band (two complex one-poles in cascade) to a sinusoid at w radians per sample.
    cd bandResponse (double lambda, double centre, double w)
    {
        const cd h = (1.0 - lambda) / (1.0 - lambda * std::polar (1.0, centre - w));
        return h * h;
    }

    /// The angle of (x, y), as atan2, within 1.2e-7 radians, written without branches so that the
    /// loops over the bands stay vectorised. A sinusoid comes out off by the error per sample,
    /// so it has to be this small: 1e-7 radians a sample is a thousandth of a hertz.
    inline float angleOf (float y, float x) noexcept
    {
        constexpr float c[] = { 0.99999988f, -0.33332598f, 0.19985907f, -0.14161229f, 0.10498948f,
                                -0.07234859f, 0.03978124f, -0.01440137f, 0.00245673f };
        const float ax = std::fabs (x), ay = std::fabs (y);
        const float a = std::min (ax, ay) / std::max (std::max (ax, ay), 1.0e-30f);
        const float s = a * a;
        float p = c[8];
        for (int k = 7; k >= 0; --k)
            p = p * s + c[k];
        p *= a;
        p = ay > ax ? 1.57079632679f - p : p;
        p = x < 0.0f ? 3.14159265359f - p : p;
        return y < 0.0f ? -p : p;
    }

    /// cos and sin of an angle between -2 pi and 2 pi, within 1e-7, without branches: on half the
    /// angle, brought within a quarter turn, short series are that close, and doubling it back is exact.
    inline void turnBy (float angle, float& c, float& s) noexcept
    {
        constexpr float twoPi = 6.28318530718f;
        const float x = 0.5f * (angle - twoPi * std::floor (angle * (1.0f / twoPi) + 0.5f));
        const float x2 = x * x;
        const float sh = x * (1.0f - x2 / 6.0f * (1.0f - x2 / 20.0f * (1.0f - x2 / 42.0f * (1.0f - x2 / 72.0f * (1.0f - x2 / 110.0f)))));
        const float ch = 1.0f - x2 / 2.0f * (1.0f - x2 / 12.0f * (1.0f - x2 / 30.0f * (1.0f - x2 / 56.0f * (1.0f - x2 / 90.0f * (1.0f - x2 / 132.0f)))));
        c = ch * ch - sh * sh;
        s = 2.0f * sh * ch;
    }

    double timeConstant (double sampleRate, double seconds)
    {
        return 1.0 - std::exp (-1.0 / (seconds * sampleRate));
    }
}

struct PitchShifter::Design
{
    int bands = 0, mask = 0, align = 0;
    std::vector<float> feed, poleRe, poleIm;    // per band: input gain and pole of each one-pole
    std::vector<float> alignRe, alignIm;         // turns each band so that the bands line up in phase
    std::vector<float> gainInStep, gainApart;    // output level for bands adding up in step, or only in power
    std::vector<int> delay;

    explicit Design (double sampleRate)
    {
        const auto scale = [] (double hz) { return std::log (widthAtZeroHz + widthPerHz * hz) / widthPerHz; };
        const auto hzAt = [] (double s) { return (std::exp (widthPerHz * s) - widthAtZeroHz) / widthPerHz; };
        const double s0 = scale (lowestHz), s1 = scale (std::min (highestHz, 0.45 * sampleRate));
        bands = (int) std::ceil ((s1 - s0) * bandsPerWidth) + 1;

        std::vector<double> lambda ((size_t) bands), centre ((size_t) bands);
        const double half = std::pow (2.0, -0.5);     // each of the two poles gives up half the 3 dB
        for (int b = 0; b < bands; ++b)
        {
            const double hz = hzAt (s0 + (s1 - s0) * b / (bands - 1));
            const double c = std::cos (pi * (widthAtZeroHz + widthPerHz * hz) / sampleRate);
            const double A = 1.0 - half, B = 1.0 - half * c;
            lambda[(size_t) b] = (B - std::sqrt (B * B - A * A)) / A;
            centre[(size_t) b] = 2.0 * pi * hz / sampleRate;
        }

        // Each band's impulse response: when it peaks decides how long the band is held back,
        // and its phase there how far it is turned, so that all of them peak together, in phase.
        align = (int) std::lround (alignSeconds * sampleRate);
        delay.assign ((size_t) bands, 0);
        alignRe.assign ((size_t) bands, 1.0f);
        alignIm.assign ((size_t) bands, 0.0f);
        int longest = 0;
        for (int b = 0; b < bands; ++b)
        {
            const cd pole = std::polar (lambda[(size_t) b], centre[(size_t) b]);
            const int length = (int) (0.25 * sampleRate);
            std::vector<cd> response ((size_t) length);
            cd one = 0.0, two = 0.0;
            int peakAt = 0;
            double best = -1.0;
            for (int n = 0; n < length; ++n)
            {
                one = (1.0 - lambda[(size_t) b]) * (n == 0 ? 1.0 : 0.0) + pole * one;
                two = (1.0 - lambda[(size_t) b]) * one + pole * two;
                response[(size_t) n] = two;
                if (std::abs (two) > best)
                {
                    best = std::abs (two);
                    peakAt = n;
                }
            }
            delay[(size_t) b] = std::max (0, align - peakAt);
            const cd at = response[(size_t) (std::max (align, peakAt) - delay[(size_t) b])];
            alignRe[(size_t) b] = (float) (at.real() / std::abs (at));
            alignIm[(size_t) b] = (float) (-at.imag() / std::abs (at));
            longest = std::max (longest, delay[(size_t) b]);
        }
        int size = 1;
        while (size < longest + 1)
            size *= 2;
        mask = size - 1;

        // Output levels that make the bands add up flat: once for bands in step (amplitudes add),
        // once for bands that are not (powers add). Only near neighbours overlap enough to count.
        const auto near = [&] (int b) { return std::pair { std::max (0, b - 12), std::min (bands - 1, b + 12) }; };
        std::vector<double> inStep ((size_t) bands, 1.0), apart ((size_t) bands, 1.0);
        for (int pass = 0; pass < 40; ++pass)
        {
            std::vector<double> amplitude ((size_t) bands), power ((size_t) bands);
            for (int b = 0; b < bands; ++b)
            {
                const double w = centre[(size_t) b];
                cd sum = 0.0;
                double sumPower = 0.0;
                for (auto [k, last] = near (b); k <= last; ++k)
                {
                    const cd h = bandResponse (lambda[(size_t) k], centre[(size_t) k], w);
                    sum += inStep[(size_t) k] * cd (alignRe[(size_t) k], alignIm[(size_t) k]) * h * std::polar (1.0, -w * delay[(size_t) k]);
                    sumPower += apart[(size_t) k] * apart[(size_t) k] * std::norm (h);
                }
                amplitude[(size_t) b] = std::abs (sum);
                power[(size_t) b] = sumPower;
            }
            for (int b = 0; b < bands; ++b)
            {
                inStep[(size_t) b] /= std::pow (amplitude[(size_t) b], 0.6);
                apart[(size_t) b] /= std::pow (power[(size_t) b], 0.3);
            }
        }

        feed.resize ((size_t) bands);
        poleRe.resize ((size_t) bands);
        poleIm.resize ((size_t) bands);
        gainInStep.resize ((size_t) bands);
        gainApart.resize ((size_t) bands);
        for (int b = 0; b < bands; ++b)
        {
            feed[(size_t) b] = (float) (1.0 - lambda[(size_t) b]);
            poleRe[(size_t) b] = (float) (lambda[(size_t) b] * std::cos (centre[(size_t) b]));
            poleIm[(size_t) b] = (float) (lambda[(size_t) b] * std::sin (centre[(size_t) b]));
            gainInStep[(size_t) b] = (float) inStep[(size_t) b];
            gainApart[(size_t) b] = (float) apart[(size_t) b];
        }
    }
};

namespace
{
    /// Designing the bands takes a moment, and every shifter at a sample rate uses the same ones.
    std::shared_ptr<const PitchShifter::Design> designFor (double sampleRate)
    {
        static std::mutex lock;
        static std::map<int, std::shared_ptr<const PitchShifter::Design>> made;
        const std::lock_guard<std::mutex> guard (lock);
        auto& design = made[(int) std::lround (sampleRate)];
        if (design == nullptr)
            design = std::make_shared<const PitchShifter::Design> (sampleRate);
        return design;
    }
}

void PitchShifter::prepare (double sampleRate)
{
    design = designFor (sampleRate);
    const auto bands = (size_t) design->bands;

    for (auto* v : { &s1Re, &s1Im, &s2Re, &s2Im, &zRe, &zIm, &uRe, &uIm, &vRe, &vIm, &mRe, &mIm, &level, &wRe, &wIm, &cRe, &cIm, &out })
        v->assign (bands, 0.0f);
    // Neighbours' values are read on both sides of every band: these carry a silent band at each end.
    for (auto* v : { &fRe, &fIm, &magnitude })
        v->assign (bands + 2, 0.0f);
    // The relation of each band to the one below it; nothing is related to the ends.
    for (auto* v : { &nRe, &nIm, &sameness, &coherence })
        v->assign (bands + 1, 0.0f);
    ringRe.assign (bands * (size_t) (design->mask + 1), 0.0f);
    ringIm.assign (ringRe.size(), 0.0f);

    smoothFreq = (float) timeConstant (sampleRate, upFreqSeconds);
    smoothLevel = (float) timeConstant (sampleRate, upLevelSeconds);
    smoothRelation = (float) timeConstant (sampleRate, relationSeconds);
    reset();
}

void PitchShifter::reset() noexcept
{
    for (auto* v : { &s1Re, &s1Im, &s2Re, &s2Im, &zRe, &zIm, &uIm, &vRe, &vIm, &mRe, &mIm, &level, &wIm, &cRe, &cIm, &out,
                     &fRe, &fIm, &magnitude, &nRe, &nIm, &sameness, &coherence, &ringRe, &ringIm })
        std::fill (v->begin(), v->end(), 0.0f);
    std::fill (uRe.begin(), uRe.end(), 1.0f);
    std::fill (wRe.begin(), wRe.end(), 1.0f);
    write = 0;
}

void PitchShifter::setSemitones (int semitones) noexcept
{
    shift = std::clamp (semitones, -maxSemitones, maxSemitones);
    ratio = (float) std::pow (2.0, shift / 12.0);
}

int PitchShifter::latencySamples() const noexcept { return design != nullptr ? design->align : 0; }
int PitchShifter::numBands() const noexcept { return design != nullptr ? design->bands : 0; }

void PitchShifter::process (float* data, int numSamples) noexcept
{
    if (design == nullptr)
        return;

    const Design& d = *design;
    const int bands = d.bands;

    // Plain pointers, so that the loops over the bands are seen to be independent and run four at a time.
    const float* const feed = d.feed.data();
    const float* const poleRe = d.poleRe.data();
    const float* const poleIm = d.poleIm.data();
    const float* const alignRe = d.alignRe.data();
    const float* const alignIm = d.alignIm.data();
    const float* const gainInStep = d.gainInStep.data();
    const float* const gainApart = d.gainApart.data();
    float* const oneRe = s1Re.data();
    float* const oneIm = s1Im.data();
    float* const twoRe = s2Re.data();
    float* const twoIm = s2Im.data();
    float* const bandRe = zRe.data();
    float* const bandIm = zIm.data();
    float* const phaseRe = uRe.data();
    float* const phaseIm = uIm.data();
    float* const linedRe = vRe.data();
    float* const linedIm = vIm.data();
    float* const turnAvgRe = mRe.data();
    float* const turnAvgIm = mIm.data();
    float* const lvl = level.data();
    float* const outRe = wRe.data();
    float* const outIm = wIm.data();
    float* const relRe = cRe.data();
    float* const relIm = cIm.data();
    float* const contribution = out.data();
    float* const freeRe = fRe.data() + 1;          // [-1] and [bands] are the silent ends
    float* const freeIm = fIm.data() + 1;
    float* const mag = magnitude.data() + 1;
    float* const linkRe = nRe.data();              // [b]: band b against band b - 1
    float* const linkIm = nIm.data();
    float* const same = sameness.data();
    float* const inStep = coherence.data();
    const float freqRate = smoothFreq, levelRate = smoothLevel, relationRate = smoothRelation;
    const float pull = shift < 0 ? pullDown : pullUp;
    const float scale = ratio;

    for (int i = 0; i < numSamples; ++i)
    {
        // Into the bands. A real sinusoid is half positive frequency: the 2 gives it back.
        const float x = 2.0f * data[i];
        float* const rowRe = ringRe.data() + (size_t) write * (size_t) bands;
        float* const rowIm = ringIm.data() + (size_t) write * (size_t) bands;
        for (int b = 0; b < bands; ++b)
        {
            const float g = feed[b], pr = poleRe[b], pim = poleIm[b];
            const float r1 = g * x + pr * oneRe[b] - pim * oneIm[b];
            const float i1 = pr * oneIm[b] + pim * oneRe[b];
            const float r2 = g * r1 + pr * twoRe[b] - pim * twoIm[b];
            const float i2 = g * i1 + pr * twoIm[b] + pim * twoRe[b];
            oneRe[b] = r1;
            oneIm[b] = i1;
            twoRe[b] = r2;
            twoIm[b] = i2;
            rowRe[b] = r2;
            rowIm[b] = i2;
        }

        // Each band as it was its delay ago, so that all of them line up.
        for (int b = 0; b < bands; ++b)
        {
            const size_t at = (size_t) ((write - d.delay[(size_t) b]) & d.mask) * (size_t) bands + (size_t) b;
            bandRe[b] = ringRe[at];
            bandIm[b] = ringIm[at];
        }

        // How loud each band is, which way its phase points, how far it turned since the last
        // sample, and that turn scaled into where it would come out on its own. The turn is
        // averaged in every case, so that a change of interval finds the average ready.
        const auto follow = [&] (int b, float& turnRe, float& turnIm)
        {
            const float zr = bandRe[b], zi = bandIm[b];
            const float power = zr * zr + zi * zi;
            const bool sounding = power > 1.0e-30f;
            const float m = std::sqrt (power);
            const float inv = 1.0f / std::max (m, 1.0e-15f);
            const float lastRe = phaseRe[b], lastIm = phaseIm[b];
            const float nowRe = sounding ? zr * inv : lastRe, nowIm = sounding ? zi * inv : lastIm;
            mag[b] = sounding ? m : 0.0f;
            phaseRe[b] = nowRe;
            phaseIm[b] = nowIm;
            linedRe[b] = alignRe[b] * nowRe - alignIm[b] * nowIm;
            linedIm[b] = alignRe[b] * nowIm + alignIm[b] * nowRe;
            turnRe = nowRe * lastRe + nowIm * lastIm;
            turnIm = nowIm * lastRe - nowRe * lastIm;
            turnAvgRe[b] += freqRate * (turnRe - turnAvgRe[b]);
            turnAvgIm[b] += freqRate * (turnIm - turnAvgIm[b]);
        };
        const auto onItsOwn = [&] (int b, float stepRe, float stepIm)
        {
            freeRe[b] = outRe[b] * stepRe - outIm[b] * stepIm;
            freeIm[b] = outRe[b] * stepIm + outIm[b] * stepRe;
        };
        if (shift == -12)
        {
            for (int b = 0; b < bands; ++b)
            {
                float turnRe, turnIm;
                follow (b, turnRe, turnIm);
                // Half the angle, without a trip through angles: 1 + e^ia points at a/2.
                const float hRe = 1.0f + turnRe, h2 = hRe * hRe + turnIm * turnIm;
                const bool defined = h2 > 1.0e-12f;
                const float inv = 1.0f / std::sqrt (std::max (h2, 1.0e-12f));
                onItsOwn (b, defined ? hRe * inv : 0.0f, defined ? turnIm * inv : 1.0f);
                lvl[b] = mag[b];
            }
        }
        else if (shift == 12)
        {
            // Twice the angle of the turn smoothed, and the level smoothed: going up, every wobble
            // of a band comes out larger, so a band follows its harmonic's average speed.
            for (int b = 0; b < bands; ++b)
            {
                float turnRe, turnIm;
                follow (b, turnRe, turnIm);
                const float m2 = turnAvgRe[b] * turnAvgRe[b] + turnAvgIm[b] * turnAvgIm[b];
                const bool defined = m2 > 1.0e-24f;
                const float inv = 1.0f / std::sqrt (std::max (m2, 1.0e-24f));
                const float qRe = defined ? turnAvgRe[b] * inv : 1.0f, qIm = defined ? turnAvgIm[b] * inv : 0.0f;
                onItsOwn (b, qRe * qRe - qIm * qIm, 2.0f * qRe * qIm);
                lvl[b] += levelRate * (mag[b] - lvl[b]);
            }
        }
        else
        {
            // Any other interval likewise, the angle scaled. Going down too: there a wobble falls
            // between the new harmonics, and only an octave down, whose wobbles land on harmonics
            // of the new note, does better taking each turn as it comes, above.
            for (int b = 0; b < bands; ++b)
            {
                float turnRe, turnIm;
                follow (b, turnRe, turnIm);
                float stepRe, stepIm;
                turnBy (scale * angleOf (turnAvgIm[b], turnAvgRe[b]), stepRe, stepIm);
                onItsOwn (b, stepRe, stepIm);
                lvl[b] += levelRate * (mag[b] - lvl[b]);
            }
        }

        // Whether each band and the next hold the same harmonic: then their lined-up phases keep
        // the same relation, which a slow average of it finds; for different harmonics it turns
        // and averages away.
        for (int b = 0; b + 1 < bands; ++b)
        {
            const float pRe = linedRe[b] * linedRe[b + 1] + linedIm[b] * linedIm[b + 1];
            const float pIm = linedIm[b] * linedRe[b + 1] - linedRe[b] * linedIm[b + 1];
            relRe[b] += relationRate * (pRe - relRe[b]);
            relIm[b] += relationRate * (pIm - relIm[b]);
            const float c2 = std::min (1.0f, relRe[b] * relRe[b] + relIm[b] * relIm[b]);
            const float inv = c2 > 1.0e-24f ? 1.0f / std::sqrt (std::max (c2, 1.0e-24f)) : 0.0f;
            linkRe[b + 1] = relRe[b] * inv;
            linkIm[b + 1] = relIm[b] * inv;
            const float c4 = c2 * c2;
            same[b + 1] = c4 * c4;                  // only a relation that holds firmly counts
            inStep[b + 1] = std::sqrt (c2);
        }

        // Each band turns on by itself, pulled towards the louder of its neighbours where they
        // hold the same harmonic, so that the two add up; and comes out at the level for bands
        // in step or for bands apart, as far as it is either.
        for (int b = 0; b < bands; ++b)
        {
            const float mine = mag[b];
            // The band below: its relation to this one is the conjugate of this one's to it.
            const float below = pull * same[b] * mag[b - 1] / (mine + mag[b - 1] + 1.0e-20f);
            const float above = pull * same[b + 1] * mag[b + 1] / (mine + mag[b + 1] + 1.0e-20f);
            const float accRe = freeRe[b]
                              + below * (freeRe[b - 1] * linkRe[b] + freeIm[b - 1] * linkIm[b])
                              + above * (freeRe[b + 1] * linkRe[b + 1] - freeIm[b + 1] * linkIm[b + 1]);
            const float accIm = freeIm[b]
                              + below * (freeIm[b - 1] * linkRe[b] - freeRe[b - 1] * linkIm[b])
                              + above * (freeRe[b + 1] * linkIm[b + 1] + freeIm[b + 1] * linkRe[b + 1]);
            const float inv = 1.0f / std::sqrt (accRe * accRe + accIm * accIm + 1.0e-30f);
            outRe[b] = accRe * inv;
            outIm[b] = accIm * inv;

            const float together = std::max (inStep[b], inStep[b + 1]);
            const float gain = gainApart[b] + together * (gainInStep[b] - gainApart[b]);
            contribution[b] = gain * lvl[b] * outRe[b];
        }

        float sum = 0.0f;
        for (int b = 0; b < bands; ++b)
            sum += contribution[b];
        data[i] = sum;
        write = (write + 1) & d.mask;
    }
}

} // namespace guitarrero
