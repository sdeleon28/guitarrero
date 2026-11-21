#pragma once

#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "Tempo.h"

namespace guitarrero
{

// A tone is a chain of blocks: gate, amp, cabinet, delay and so on. Each kind
// of block is a self-contained module that declares its own controls, so the
// interface, saved tones and automation all work with any block without
// knowing what it does. Adding an effect means adding one file under
// core/src/blocks and one line to the catalogue in core/src/Block.cpp.

constexpr int maxBlockParams = 32;
constexpr int maxProcessSize = 256;     // the most samples a block is asked to process at once
constexpr int maxBlockReadouts = 2;     // the most a block tells the interface about what it is doing inside
constexpr int maxRoutes = 4;            // the most controls one moving block (an LFO) moves

/// The id of the control that sets how far a moving block's route pushes the control it
/// moves: "amount1" for the first route.
std::string routeAmountId (int route);

/// The control of a moving block that says where one of its routes starts from: the
/// other end of its range, 0.5 being where the moved control is set.
std::string routeStartId (int route);

/// One control of a block. Values are always normalised 0..1.
struct ParamSpec
{
    const char* id;                     // stable, stored in tones and automation: never change one
    const char* name;                   // shown to the player
    float defaultValue;
    std::string (*text) (float value);  // how the position reads: "6.4", "1/8", "+3.0 dB"
    int steps = 0;                      // for a control that is one of a few choices, such as a note length: how many, evenly spaced over 0..1
};

/// Which of a stepped control's choices a value stands at, counted from 0.
int stepOf (float value, int steps) noexcept;

/// The value of a stepped control's choice.
float stepValue (int step, int steps) noexcept;

/// A variant of a block, such as which amp an amp block is.
struct ChoiceOption
{
    std::string id;                     // stable, stored in tones
    std::string name, group, description;
};

/// What a block is told about the song while it processes.
struct ProcessContext
{
    double beat = 0.0;                  // position of the first sample
    double beatsPerSample = 0.0;        // 0 when nothing sets a tempo

    /// How long a beat lasts, at the default tempo when none is set.
    double secondsPerBeat (double sampleRate) const noexcept
    {
        return beatsPerSample > 0.0 ? 1.0 / (beatsPerSample * sampleRate) : 60.0 / defaultTempo;
    }
};

/// Amp captures and cabinet impulse responses, by catalogue id. Filled once at
/// start-up; reading it afterwards is safe from any thread.
class Resources
{
public:
    struct Cabinet
    {
        std::vector<float> impulse;
        double sampleRate = 48000.0;
    };

    /// Loudness measurement of a capture at a sample rate, kept so that making
    /// another block with the same capture does not have to measure it again.
    struct Calibration
    {
        float gain = 1.0f;
    };

    void addCapture (const std::string& ampId, std::string namFileContents);
    void addCabinet (const std::string& cabId, std::vector<float> impulse, double sampleRate);

    const std::string* capture (const std::string& ampId) const;
    const Cabinet* cabinet (const std::string& cabId) const;

    bool findCalibration (const std::string& ampId, double sampleRate, Calibration& out) const;
    void storeCalibration (const std::string& ampId, double sampleRate, Calibration calibration) const;

private:
    std::map<std::string, std::string> captures;
    std::map<std::string, Cabinet> cabinets;
    mutable std::mutex calibrationLock;
    mutable std::map<std::pair<std::string, int>, Calibration> calibrations;
};

/// One block of a chain, as a running piece of DSP.
///
/// Controls may be set from any thread; everything else is called from one
/// thread at a time (prepare from a control thread before the block is used,
/// the rest from the audio thread).
class Block
{
public:
    Block();
    virtual ~Block() = default;

    /// Not real-time safe. Leaves the block settled on silence.
    virtual void prepare (double sampleRate) = 0;

    /// Forgets everything still ringing inside. Real-time safe.
    virtual void reset() noexcept {}

    /// Makes smoothed controls jump to where they were set, for a block that is
    /// about to be heard after sitting idle. Real-time safe.
    virtual void snap() noexcept {}

    /// Processes up to maxProcessSize samples in place. A mono block works on
    /// left alone and ignores right; a stereo block works on both.
    virtual void process (float* left, float* right, int numSamples, const ProcessContext& context) noexcept = 0;

    /// Whether the block needs, and produces, two channels.
    virtual bool isStereo() const noexcept { return false; }

    void setParam (int index, float value) noexcept;
    float getParam (int index) const noexcept;

    // --- moved by another block -------------------------------------------------

    /// How far something moving one of this block's controls (an LFO) pushes it from where
    /// it is set, in the control's own 0..1 units. What the block hears is the two added up,
    /// kept within 0..1; the setting itself stays where it was put. Set from the audio
    /// thread, read from any.
    void setOffset (int index, float offset) noexcept;
    float offset (int index) const noexcept;
    void clearOffsets() noexcept;

    // --- for a block that moves other controls (BlockType::routes > 0) ----------

    /// Moves on by numSamples from where the context says it starts, and works out how far
    /// each route pushes its control. Audio thread.
    virtual void modulate (int /*numSamples*/, const ProcessContext&) noexcept {}

    /// How far a route pushes its control as of the last modulate(), -1..1.
    virtual float push (int /*route*/) const noexcept { return 0.0f; }

    /// Something the block last said about what it is doing inside, such as where
    /// a wah's peak is while the playing moves it. Any thread.
    float readout (int index) const noexcept;

protected:
    /// What the control stands at: its setting and whatever pushes it, kept within 0..1.
    float value (int index) const noexcept;

    /// Tells the interface something about what the block is doing. Real-time safe.
    void publish (int index, float reading) noexcept;

private:
    std::array<std::atomic<float>, (size_t) maxBlockParams> values, offsets;
    std::array<std::atomic<float>, (size_t) maxBlockReadouts> readouts;
};

/// How the interface pictures what a kind of block does to the guitar while it plays.
struct ScopeSpec
{
    /// Its output outlasts its input, as a delay's or a reverb's does, so the two
    /// levels cannot be compared moment by moment.
    bool rings = false;

    /// For a block that acts from a level on, a gate or a compressor: that level
    /// in dBFS, given the block's settings in the order of its controls.
    float (*threshold) (const float* params) = nullptr;

    /// For a block that lets go further down than it takes hold, as a gate does: the
    /// level in dBFS it lets go at.
    float (*letsGo) (const float* params) = nullptr;

    /// What it does is a matter of pitch more than of level, as with a filter, so it
    /// is first shown across the spectrum.
    bool spectrum = false;

    /// For a filter: how many dB it adds or takes at a frequency, given the block's
    /// settings in the order of its controls and what it last published.
    float (*response) (const float* params, const float* readouts, double hz) = nullptr;
};

/// A kind of block: what it is called, what controls it has, how to make one.
struct BlockType
{
    const char* id;                     // stable, stored in tones
    const char* name;                   // shown to the player
    const char* category;               // groups the palette: Dynamics, Drive, Amp, ...
    std::vector<ParamSpec> params;
    const char* choiceName;             // "Amp", "Cabinet"; null for a block without variants
    std::vector<ChoiceOption> choices;
    std::unique_ptr<Block> (*create) (const Resources& resources, const std::string& choice);
    bool faders = false;                // the controls are levels that belong side by side, as on a graphic EQ
    bool retired = false;               // still plays in the tones that have one, but is no longer offered

    /// For a block that moves other controls instead of touching the sound, as an LFO does:
    /// how many it can move. Which control each route moves is kept in the tone
    /// (BlockState::targets); how far, by the block's control routeAmountId (route).
    int routes = 0;
    ScopeSpec scope {};

    int findParam (std::string_view paramId) const noexcept;
    const ChoiceOption* findChoice (std::string_view choiceId) const noexcept;
};

/// Every kind of block, in the order the palette shows them. Retired kinds
/// come last and are left out of the palette.
const std::vector<const BlockType*>& blockCatalogue();

/// The kind with an id, or nullptr for one this version does not know.
const BlockType* findBlockType (std::string_view id) noexcept;

/// Ready-made readings for ParamSpec::text.
namespace readings
{
    std::string zeroToTen (float value);            // amp-style: "6.4"
    std::string percent (float value);              // "64%"
    std::string decibels (float db);                // "+3.0 dB"
}

} // namespace guitarrero
