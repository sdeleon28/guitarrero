#pragma once

#include "ToneBuilder.h"
#include "divague/Chain.h"

/// A live picture of what one block is doing to the guitar, drawn above the
/// block's controls: the level that goes into it and the level that comes out,
/// scrolling past as they are played, with how much the block is changing the
/// level along the top and, for a gate or a compressor, the level it acts from.
class BlockScope final : public juce::Component, private juce::Timer
{
public:
    BlockScope (ToneHost& hostToUse, std::string blockToWatch, const divague::BlockType& typeToShow);
    ~BlockScope() override;

    void paint (juce::Graphics&) override;
    void visibilityChanged() override;

private:
    /// The loudest sample of a few milliseconds, going in and coming out.
    struct Frame { float in = 0.0f, out = 0.0f; };

    static constexpr int numFrames = 1200;              // three seconds across
    static constexpr double framesPerSecond = 400.0;

    void timerCallback() override;
    void stopWatching();
    void take (const float* in, const float* out, int numSamples, double sampleRate);
    void paintLevels (juce::Graphics&, juce::Rectangle<float> plot);

    ToneHost& host;
    const std::string blockId;
    const divague::BlockType& type;

    std::vector<Frame> history;
    int oldest = 0;                                     // where the next frame goes
    Frame gathering;
    int gathered = 0;
    int quietTicks = 1000;                              // timer ticks since anything came from the block
    std::vector<float> readIn, readOut;
};
