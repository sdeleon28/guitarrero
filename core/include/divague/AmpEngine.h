#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "AmpModel.h"
#include "Biquad.h"
#include "Boost.h"
#include "CabConvolver.h"
#include "Compressor.h"
#include "Delay.h"
#include "NoiseGate.h"
#include "Reverb.h"

namespace divague
{

/// Every continuous control is normalised to 0..1; switches are 0 or 1.
enum class Param : int
{
    inputTrim = 0,   // -18..+18 dB, 0.5 is unity
    gate,            // 0 is off, otherwise threshold -80..-30 dBFS
    boostOn,
    boostDrive,
    boostTone,
    boostLevel,
    gain,            // drive into the capture, -24..+12 dB, 0.667 is as captured
    bass,
    mid,
    treble,
    presence,
    master,
    cabOn,
    delayOn,
    delayTime,       // 40 ms..1 s
    delayFeedback,
    delayMix,
    reverbOn,
    reverbDecay,     // 0.4..8 s
    reverbMix,
    volume,          // output level after the effects: 0 is silent, 0.5 is unity, 1 is +12 dB
    compOn,
    compAmount,      // how hard the compressor squeezes
    compLevel,       // -12..+12 dB after the compressor, 0.5 is unity
    eqOn,
    eqLowCut,        // 20..400 Hz
    eqMid,           // -12..+12 dB, 0.5 is flat
    eqMidFreq,       // 200 Hz..4 kHz
    eqHighCut,       // 2..20 kHz
    stutterOn,
    stutterRate,     // 1/4, 1/8, 1/8 triplet, 1/16, 1/16 triplet, 1/32 of a bar in 4/4
    stutterDepth,    // 0 leaves the signal alone, 1 cuts it to silence between chops
    count
};

constexpr int numParams = (int) Param::count;

/// The complete signal chain:
/// trim -> gate -> compressor -> boost -> neural amp -> tone -> cab -> EQ -> master -> stutter
/// -> delay -> reverb -> volume -> limiter.
/// Setters may be called from any thread; process() is real-time safe.
class AmpEngine
{
public:
    AmpEngine();
    ~AmpEngine();

    /// Adds a capture and returns its index, or -1 on failure. Call before prepare().
    int addModel (const char* namData, std::size_t size, std::string* errorMessage = nullptr);

    /// Adds a cabinet impulse response and returns its index. Call before prepare().
    int addCab (const float* ir, int numSamples, double irSampleRate);

    int numModels() const noexcept { return (int) models.size(); }
    int numCabs() const noexcept { return (int) cabs.size(); }

    /// Takes the loudness measurements of another engine holding the same captures,
    /// so that preparing this one does not have to repeat them. Not real-time safe.
    void adoptCalibration (const AmpEngine& other) noexcept;

    /// Not real-time safe. Must be called before process() and whenever the device changes.
    void prepare (double sampleRate, int maxBlockSize);

    /// Factory value of a parameter.
    static float defaultValue (Param p) noexcept;

    void setParam (Param p, float value) noexcept { params[(size_t) p].store (value, std::memory_order_relaxed); }
    float getParam (Param p) const noexcept { return params[(size_t) p].load (std::memory_order_relaxed); }

    void setModel (int index) noexcept { requestedModel.store (index, std::memory_order_relaxed); }
    void setCab (int index) noexcept { requestedCab.store (index, std::memory_order_relaxed); }

    /// Jumps every smoothed control, the capture and the cabinet straight to
    /// their requested values instead of gliding there. Only for use between
    /// process() calls on the audio thread while the engine is silent, so a
    /// sound that was set up while idle is ready from its first sample.
    void snapToTargets() noexcept;

    /// Where the song is at the start of the next process() call and how fast it
    /// moves, in beats, so the stutter chops in time with it. Audio thread only.
    void setBeat (double beat, double beatsPerSample) noexcept
    {
        beatNow = beat;
        beatStep = beatsPerSample;
    }

    /// The length of one stutter step in beats for a stutterRate value.
    static double stutterStepBeats (float rate) noexcept;

    /// Mono in, stereo out. Any block size is accepted.
    void process (const float* input, float* outLeft, float* outRight, int numSamples) noexcept;

    /// Peak levels since the last call (linear), for metering.
    float readInputPeak() noexcept { return inputPeak.exchange (0.0f, std::memory_order_relaxed); }
    float readOutputPeak() noexcept { return outputPeak.exchange (0.0f, std::memory_order_relaxed); }
    bool isGateOpen() const noexcept { return gateOpen.load (std::memory_order_relaxed); }

    static constexpr int internalBlockSize = 256;

private:
    void processChunk (const float* input, float* outLeft, float* outRight, int numSamples) noexcept;
    void updateControls() noexcept;

    std::array<std::atomic<float>, (size_t) numParams> params;
    std::atomic<int> requestedModel { 0 }, requestedCab { 0 };
    std::atomic<float> inputPeak { 0.0f }, outputPeak { 0.0f };
    std::atomic<bool> gateOpen { true };

    std::vector<std::unique_ptr<AmpModel>> models;
    std::vector<std::unique_ptr<CabConvolver>> cabs;
    int activeModel = 0, activeCab = 0;

    double sr = 48000.0;
    bool prepared = false;

    NoiseGate gate;
    Boost boost;
    Biquad bassEq, midEq, trebleEq, presenceEq, rumbleHp;
    Compressor compressor;
    Biquad eqLowCut, eqMidBand, eqHighCut;
    double beatNow = 0.0, beatStep = 120.0 / (60.0 * 48000.0);
    Delay delay;
    Reverb reverb;

    // Smoothed gains
    OnePole trimSmooth, gainSmooth, masterSmooth, delayMixSmooth, reverbMixSmooth, boostBlend, cabBlend, volumeSmooth;
    OnePole compBlend, compLevelSmooth, eqBlend, stutterBlend, stutterGate;
    float switchFade = 1.0f, switchFadeStep = 0.0f;
    bool fadingOut = false;

    std::array<float, (size_t) numParams> lastParams;
    std::vector<float> work, work2, wetL, wetR, fxL, fxR;
};

} // namespace divague
