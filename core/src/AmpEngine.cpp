#include "divague/AmpEngine.h"

#include <algorithm>
#include <cmath>

namespace divague
{

namespace
{
    /// Output volume law: silent at 0, unity at 0.5, +12 dB at 1.
    inline float volumeGain (float value) noexcept { return 4.0f * value * value; }

    /// Transparent below the knee, then eases into a hard ceiling just under full scale.
    inline float softLimit (float x) noexcept
    {
        constexpr float knee = 0.7f, range = 0.29f;
        const float a = std::fabs (x);
        if (a <= knee)
            return x;
        const float y = knee + range * std::tanh ((a - knee) / range);
        return x < 0.0f ? -y : y;
    }
}

float AmpEngine::defaultValue (Param p) noexcept
{
    switch (p)
    {
        case Param::inputTrim:     return 0.5f;
        case Param::gate:          return 0.4f;
        case Param::boostOn:       return 0.0f;
        case Param::boostDrive:    return 0.1f;
        case Param::boostTone:     return 0.55f;
        case Param::boostLevel:    return 0.5f;
        case Param::gain:          return 0.667f;
        case Param::bass:
        case Param::mid:
        case Param::treble:
        case Param::presence:      return 0.5f;
        case Param::master:        return 0.6f;
        case Param::cabOn:         return 1.0f;
        case Param::delayOn:       return 0.0f;
        case Param::delayTime:     return 0.35f;
        case Param::delayFeedback: return 0.3f;
        case Param::delayMix:      return 0.25f;
        case Param::reverbOn:      return 0.0f;
        case Param::reverbDecay:   return 0.35f;
        case Param::reverbMix:     return 0.25f;
        case Param::volume:        return 0.5f;
        case Param::compOn:        return 0.0f;
        case Param::compAmount:    return 0.5f;
        case Param::compLevel:     return 0.5f;
        case Param::eqOn:          return 0.0f;
        case Param::eqLowCut:      return 0.25f;
        case Param::eqMid:         return 0.5f;
        case Param::eqMidFreq:     return 0.5f;
        case Param::eqHighCut:     return 1.0f;
        case Param::stutterOn:     return 0.0f;
        case Param::stutterRate:   return 0.6f;
        case Param::stutterDepth:  return 1.0f;
        case Param::count:         break;
    }
    return 0.0f;
}

AmpEngine::AmpEngine()
{
    for (int i = 0; i < numParams; ++i)
    {
        params[(size_t) i].store (defaultValue ((Param) i));
        lastParams[(size_t) i] = -1.0f;
    }
}

AmpEngine::~AmpEngine() = default;

int AmpEngine::addModel (const char* namData, std::size_t size, std::string* errorMessage)
{
    auto model = std::make_unique<AmpModel>();
    if (! model->load (namData, size, errorMessage))
        return -1;
    models.push_back (std::move (model));
    return (int) models.size() - 1;
}

int AmpEngine::addCab (const float* ir, int numSamples, double irSampleRate)
{
    auto cab = std::make_unique<CabConvolver>();
    cab->setImpulseResponse (ir, numSamples, irSampleRate);
    cabs.push_back (std::move (cab));
    return (int) cabs.size() - 1;
}

double AmpEngine::stutterStepBeats (float rate) noexcept
{
    static const double steps[] = { 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125 };
    const int index = std::clamp ((int) std::lround (std::clamp (rate, 0.0f, 1.0f) * 5.0f), 0, 5);
    return steps[index];
}

void AmpEngine::adoptCalibration (const AmpEngine& other) noexcept
{
    const size_t shared = std::min (models.size(), other.models.size());
    for (size_t i = 0; i < shared; ++i)
        models[i]->adoptCalibration (*other.models[i]);
}

void AmpEngine::prepare (double sampleRate, int /*maxBlockSize*/)
{
    prepared = false;
    sr = sampleRate;

    for (auto& m : models)
        m->prepare (sr, internalBlockSize);
    for (auto& c : cabs)
        c->prepare (sr, internalBlockSize);

    gate.prepare (sr);
    compressor.prepare (sr);
    boost.prepare (sr);
    delay.prepare (sr);
    reverb.prepare (sr);
    rumbleHp.setHighPass (sr, 55.0);
    rumbleHp.reset();
    for (auto* eq : { &bassEq, &midEq, &trebleEq, &presenceEq, &eqLowCut, &eqMidBand, &eqHighCut })
        eq->reset();
    if (beatStep <= 0.0)
        beatStep = 120.0 / (60.0 * sr);

    for (auto* s : { &trimSmooth, &gainSmooth, &masterSmooth, &delayMixSmooth, &reverbMixSmooth, &boostBlend, &cabBlend, &volumeSmooth,
                     &compBlend, &compLevelSmooth, &eqBlend, &stutterBlend })
        s->setTimeConstant (sr, 0.02);
    stutterGate.setTimeConstant (sr, 0.0015);   // rounds the edges of each chop so they do not click

    for (auto& v : { &work, &work2, &wetL, &wetR, &fxL, &fxR })
        v->assign ((size_t) internalBlockSize, 0.0f);

    switchFadeStep = (float) (1.0 / (0.008 * sr));
    switchFade = 1.0f;
    fadingOut = false;
    activeModel = std::clamp (requestedModel.load(), 0, std::max (0, numModels() - 1));
    activeCab = std::clamp (requestedCab.load(), 0, std::max (0, numCabs() - 1));

    std::fill (lastParams.begin(), lastParams.end(), -1.0f);
    snapToTargets();
    delayMixSmooth.reset (0.0f);
    reverbMixSmooth.reset (0.0f);
    prepared = true;
}

void AmpEngine::snapToTargets() noexcept
{
    updateControls();
    const auto value = [this] (Param p) { return std::clamp (lastParams[(size_t) p], 0.0f, 1.0f); };

    const int wantedCab = std::clamp (requestedCab.load (std::memory_order_relaxed), 0, std::max (0, numCabs() - 1));
    if (wantedCab != activeCab && ! cabs.empty())
        cabs[(size_t) wantedCab]->reset();
    activeCab = wantedCab;
    activeModel = std::clamp (requestedModel.load (std::memory_order_relaxed), 0, std::max (0, numModels() - 1));
    switchFade = 1.0f;
    fadingOut = false;

    trimSmooth.reset (dbToGain (-18.0f + 36.0f * value (Param::inputTrim)));
    gainSmooth.reset (dbToGain (-24.0f + 36.0f * value (Param::gain)));
    const float m = value (Param::master);
    masterSmooth.reset (m * m * 2.78f);
    delayMixSmooth.reset (value (Param::delayOn) > 0.5f ? 0.8f * value (Param::delayMix) : 0.0f);
    reverbMixSmooth.reset (value (Param::reverbOn) > 0.5f ? 1.2f * value (Param::reverbMix) : 0.0f);
    boostBlend.reset (value (Param::boostOn) > 0.5f ? 1.0f : 0.0f);
    cabBlend.reset (value (Param::cabOn) > 0.5f ? 1.0f : 0.0f);
    volumeSmooth.reset (volumeGain (value (Param::volume)));
    compBlend.reset (value (Param::compOn) > 0.5f ? 1.0f : 0.0f);
    compLevelSmooth.reset (dbToGain (-12.0f + 24.0f * value (Param::compLevel)));
    eqBlend.reset (value (Param::eqOn) > 0.5f ? 1.0f : 0.0f);
    stutterBlend.reset (value (Param::stutterOn) > 0.5f ? value (Param::stutterDepth) : 0.0f);
    stutterGate.reset (1.0f);
}

void AmpEngine::updateControls() noexcept
{
    std::array<float, (size_t) numParams> now;
    for (int i = 0; i < numParams; ++i)
        now[(size_t) i] = params[(size_t) i].load (std::memory_order_relaxed);

    const auto changed = [&] (Param p) { return now[(size_t) p] != lastParams[(size_t) p]; };
    const auto value = [&] (Param p) { return std::clamp (now[(size_t) p], 0.0f, 1.0f); };

    if (changed (Param::gate))
        gate.setThresholdDb (value (Param::gate) <= 0.001f ? -120.0f : -80.0f + 50.0f * value (Param::gate));

    if (changed (Param::boostDrive) || changed (Param::boostTone) || changed (Param::boostLevel))
        boost.setParams (value (Param::boostDrive), value (Param::boostTone), value (Param::boostLevel));

    if (changed (Param::bass))     bassEq.setLowShelf (sr, 110.0, 0.7, -12.0 + 24.0 * value (Param::bass));
    if (changed (Param::mid))      midEq.setPeak (sr, 700.0, 0.7, -10.0 + 20.0 * value (Param::mid));
    if (changed (Param::treble))   trebleEq.setHighShelf (sr, 2800.0, 0.7, -12.0 + 24.0 * value (Param::treble));
    if (changed (Param::presence)) presenceEq.setPeak (sr, 5200.0, 0.8, -10.0 + 20.0 * value (Param::presence));

    if (changed (Param::delayTime) || changed (Param::delayFeedback))
        delay.setParams (0.04f + 0.96f * value (Param::delayTime), 0.85f * value (Param::delayFeedback));

    if (changed (Param::reverbDecay))
        reverb.setDecay (0.4f * std::pow (20.0f, value (Param::reverbDecay)));

    if (changed (Param::compAmount))
        compressor.setAmount (value (Param::compAmount));

    if (changed (Param::eqLowCut))
        eqLowCut.setHighPass (sr, 20.0 * std::pow (20.0, (double) value (Param::eqLowCut)));
    if (changed (Param::eqMid) || changed (Param::eqMidFreq))
        eqMidBand.setPeak (sr, 200.0 * std::pow (20.0, (double) value (Param::eqMidFreq)), 1.0, -12.0 + 24.0 * value (Param::eqMid));
    if (changed (Param::eqHighCut))
        eqHighCut.setLowPass (sr, std::min (0.45 * sr, 2000.0 * std::pow (10.0, (double) value (Param::eqHighCut))));

    lastParams = now;
}

void AmpEngine::process (const float* input, float* outLeft, float* outRight, int numSamples) noexcept
{
    if (! prepared)
    {
        std::fill (outLeft, outLeft + numSamples, 0.0f);
        std::fill (outRight, outRight + numSamples, 0.0f);
        return;
    }

    for (int pos = 0; pos < numSamples; pos += internalBlockSize)
    {
        const int n = std::min (internalBlockSize, numSamples - pos);
        processChunk (input + pos, outLeft + pos, outRight + pos, n);
    }
}

void AmpEngine::processChunk (const float* input, float* outLeft, float* outRight, int n) noexcept
{
    updateControls();
    const auto value = [this] (Param p) { return std::clamp (lastParams[(size_t) p], 0.0f, 1.0f); };

    float* x = work.data();
    float* y = work2.data();

    // Input trim and metering
    const float trimTarget = dbToGain (-18.0f + 36.0f * value (Param::inputTrim));
    float peak = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        x[i] = input[i] * trimSmooth.process (trimTarget);
        peak = std::max (peak, std::fabs (x[i]));
    }
    if (peak > inputPeak.load (std::memory_order_relaxed))
        inputPeak.store (peak, std::memory_order_relaxed);

    rumbleHp.processBlock (x, n);
    gate.process (x, n);
    gateOpen.store (gate.isOpen(), std::memory_order_relaxed);

    // Compressor, in front of the boost as a pedal would be
    const float compTarget = value (Param::compOn) > 0.5f ? 1.0f : 0.0f;
    if (compTarget > 0.0f || compBlend.value() > 1.0e-4f)
    {
        const float levelTarget = dbToGain (-12.0f + 24.0f * value (Param::compLevel));
        std::copy (x, x + n, y);
        compressor.process (y, n);
        for (int i = 0; i < n; ++i)
        {
            const float b = compBlend.process (compTarget);
            x[i] += b * (y[i] * compLevelSmooth.process (levelTarget) - x[i]);
        }
    }

    // Boost pedal, crossfaded so the switch does not click
    const float boostTarget = value (Param::boostOn) > 0.5f ? 1.0f : 0.0f;
    if (boostTarget > 0.0f || boostBlend.value() > 1.0e-4f)
    {
        std::copy (x, x + n, y);
        boost.process (y, n);
        for (int i = 0; i < n; ++i)
        {
            const float b = boostBlend.process (boostTarget);
            x[i] += b * (y[i] - x[i]);
        }
    }

    // Drive into the capture
    const float gainTarget = dbToGain (-24.0f + 36.0f * value (Param::gain));
    for (int i = 0; i < n; ++i)
        x[i] *= gainSmooth.process (gainTarget);

    if (! models.empty())
        models[(size_t) activeModel]->process (x, y, n);
    else
        std::copy (x, x + n, y);

    bassEq.processBlock (y, n);
    midEq.processBlock (y, n);
    trebleEq.processBlock (y, n);
    presenceEq.processBlock (y, n);

    // Cabinet
    const float cabTarget = value (Param::cabOn) > 0.5f ? 1.0f : 0.0f;
    if (! cabs.empty())
    {
        std::copy (y, y + n, x);
        cabs[(size_t) activeCab]->process (x, n);
        for (int i = 0; i < n; ++i)
        {
            const float c = cabBlend.process (cabTarget);
            y[i] += c * (x[i] - y[i]);
        }
    }

    // EQ after the cabinet, for fitting the tone into a mix
    const float eqTarget = value (Param::eqOn) > 0.5f ? 1.0f : 0.0f;
    if (eqTarget > 0.0f || eqBlend.value() > 1.0e-4f)
    {
        std::copy (y, y + n, x);
        eqLowCut.processBlock (x, n);
        eqMidBand.processBlock (x, n);
        eqHighCut.processBlock (x, n);
        for (int i = 0; i < n; ++i)
        {
            const float b = eqBlend.process (eqTarget);
            y[i] += b * (x[i] - y[i]);
        }
    }

    // Master volume, plus a short fade around capture / cabinet changes
    const float m = value (Param::master);
    const float masterTarget = m * m * 2.78f;
    const int wantedModel = std::clamp (requestedModel.load (std::memory_order_relaxed), 0, std::max (0, numModels() - 1));
    const int wantedCab = std::clamp (requestedCab.load (std::memory_order_relaxed), 0, std::max (0, numCabs() - 1));
    if (wantedModel != activeModel || wantedCab != activeCab)
        fadingOut = true;

    for (int i = 0; i < n; ++i)
    {
        if (fadingOut)
            switchFade = std::max (0.0f, switchFade - switchFadeStep);
        else
            switchFade = std::min (1.0f, switchFade + switchFadeStep * 0.25f);
        y[i] *= masterSmooth.process (masterTarget) * switchFade;
    }

    if (fadingOut && switchFade <= 0.0f)
    {
        if (wantedCab != activeCab && ! cabs.empty())
        {
            activeCab = wantedCab;
            cabs[(size_t) activeCab]->reset();
        }
        activeModel = wantedModel;
        fadingOut = false;
    }

    // Stutter: chops the signal in time with the song, ahead of the delay and
    // reverb so that they smear the chops rather than being chopped themselves.
    const float stutterTarget = value (Param::stutterOn) > 0.5f ? value (Param::stutterDepth) : 0.0f;
    if (stutterTarget > 0.0f || stutterBlend.value() > 1.0e-4f)
    {
        const double stepBeats = stutterStepBeats (value (Param::stutterRate));
        for (int i = 0; i < n; ++i)
        {
            const double steps = (beatNow + (double) i * beatStep) / stepBeats;
            const bool open = steps - std::floor (steps) < 0.5;
            const float chop = stutterGate.process (open ? 1.0f : 0.0f);
            y[i] *= 1.0f - stutterBlend.process (stutterTarget) * (1.0f - chop);
        }
    }
    beatNow += (double) n * beatStep;

    // Time based effects run in parallel with the dry signal
    const bool delayOn = value (Param::delayOn) > 0.5f;
    const bool reverbOn = value (Param::reverbOn) > 0.5f;
    const float delayTarget = delayOn ? 0.8f * value (Param::delayMix) : 0.0f;
    const float reverbTarget = reverbOn ? 1.2f * value (Param::reverbMix) : 0.0f;

    delay.process (y, wetL.data(), wetR.data(), n);
    for (int i = 0; i < n; ++i)
    {
        const float g = delayMixSmooth.process (delayTarget);
        fxL[(size_t) i] = y[i] + g * wetL[(size_t) i];
        fxR[(size_t) i] = y[i] + g * wetR[(size_t) i];
        x[i] = y[i] + g * 0.5f * (wetL[(size_t) i] + wetR[(size_t) i]); // reverb send includes the repeats
    }

    reverb.process (x, wetL.data(), wetR.data(), n);
    const float volumeTarget = volumeGain (value (Param::volume));
    float outPeak = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float g = reverbMixSmooth.process (reverbTarget);
        const float v = volumeSmooth.process (volumeTarget);
        const float l = softLimit (v * (fxL[(size_t) i] + g * wetL[(size_t) i]));
        const float r = softLimit (v * (fxR[(size_t) i] + g * wetR[(size_t) i]));
        outLeft[i] = l;
        outRight[i] = r;
        outPeak = std::max (outPeak, std::max (std::fabs (l), std::fabs (r)));
    }
    if (outPeak > outputPeak.load (std::memory_order_relaxed))
        outputPeak.store (outPeak, std::memory_order_relaxed);
}

} // namespace divague
