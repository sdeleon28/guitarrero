#pragma once

#include <memory>
#include <vector>

namespace guitarrero
{

/// Moves the guitar an octave down or up, chords included, with a few milliseconds of delay.
///
/// The guitar is split into about a hundred narrow bands, narrowest in the bass so that each
/// holds one string's harmonic. Each band is a slowly turning phasor: an octave down is the
/// same band turning at half the rate, an octave up at twice the rate, so every note of a
/// chord moves by itself. What makes it clean is keeping neighbouring bands that hold the
/// same harmonic in step, so that they add up instead of cancelling, and keeping bands that
/// hold different harmonics apart. Nothing waits for a window to fill, as an FFT shifter
/// does: the pick's attack comes out about 4 ms late and the bass builds up behind it.
class OctaveShifter
{
public:
    enum class Direction { down, up };

    /// Not real-time safe.
    void prepare (double sampleRate, Direction direction);

    /// Forgets everything still ringing. Real-time safe.
    void reset() noexcept;

    /// The guitar in, the guitar an octave away out, in place. Real-time safe.
    void process (float* data, int numSamples) noexcept;

    /// How late the attack of a note comes out.
    int latencySamples() const noexcept;

    /// How many bands the guitar is split into at this sample rate.
    int numBands() const noexcept;

    struct Design;

private:
    std::shared_ptr<const Design> design;
    Direction direction = Direction::down;
    int write = 0;
    float smoothFreq = 1.0f, smoothLevel = 1.0f, smoothRelation = 1.0f;

    // One entry per band. The analysis filters, the delays that line the bands up, and the
    // band signals as they come out of them:
    std::vector<float> s1Re, s1Im, s2Re, s2Im, ringRe, ringIm, zRe, zIm;
    // where each band's phase is turning, and how fast:
    std::vector<float> uRe, uIm, vRe, vIm, mRe, mIm, magnitude, level;
    // the phase each band comes out at, and where it would be without its neighbours' pull:
    std::vector<float> wRe, wIm, fRe, fIm;
    // between each band and the next: whether they hold the same harmonic, and in what relation.
    std::vector<float> cRe, cIm, nRe, nIm, sameness, coherence;
    std::vector<float> out;      // what each band adds to the output
};

} // namespace guitarrero
