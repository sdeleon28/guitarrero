#pragma once

#include "ToneBuilder.h"
#include "guitarrero/Chain.h"

/// A live picture of what one block is doing to the guitar, drawn above the
/// block's controls. It has two views, and a tap goes from one to the other:
///
/// - levels: the level that goes into the block and the level that comes out,
///   scrolling past as they are played, with how much the block is changing the
///   level along the top and, for a gate or a compressor, the level it acts from;
/// - spectrum: how loud the guitar is at each pitch going in and coming out, with
///   the curve of a filter drawn over it.
///
/// A block opens on the view that says most about it.
class BlockScope final : public juce::Component, private juce::Timer
{
public:
    BlockScope (ToneHost& hostToUse, std::string blockToWatch, const guitarrero::BlockType& typeToShow);
    ~BlockScope() override;

    void paint (juce::Graphics&) override;
    void visibilityChanged() override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    /// The loudest sample of a few milliseconds, going in and coming out.
    struct Frame { float in = 0.0f, out = 0.0f; };

    static constexpr int numFrames = 1200;              // three seconds across
    static constexpr double framesPerSecond = 400.0;
    static constexpr int numBands = 120;                // of the spectrum, from lowHz to highHz
    static constexpr double lowHz = 40.0, highHz = 16000.0;

    void timerCallback() override;
    void stopWatching();
    void take (const float* in, const float* out, int numSamples, double sampleRate);
    void analyse();
    void paintLevels (juce::Graphics&, juce::Rectangle<float> plot);
    void paintSpectrum (juce::Graphics&, juce::Rectangle<float> plot);
    void paintSwitch (juce::Graphics&, juce::Rectangle<float> plot);

    /// The block's controls as the sound has them now: each setting plus whatever an LFO is pushing it by.
    std::array<float, (size_t) guitarrero::maxBlockParams> controlsNow() const;

    ToneHost& host;
    const std::string blockId;
    const guitarrero::BlockType& type;

    std::vector<Frame> history;
    int oldest = 0;                                     // where the next frame goes
    Frame gathering;
    int gathered = 0;
    int quietTicks = 1000;                              // timer ticks since anything came from the block
    std::vector<float> readIn, readOut;

    // The spectrum view: the last stretch of samples, and what the analyser made of them.
    bool showingSpectrum = false;
    guitarrero::SpectrumAnalyser analyser;
    std::vector<float> recentIn, recentOut, straightened;
    int recentAt = 0;
    double sampleRateHeard = 48000.0;
    std::array<float, (size_t) numBands> spectrumIn {}, spectrumOut {};
};
