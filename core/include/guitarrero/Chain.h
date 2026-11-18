#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "Biquad.h"
#include "Block.h"
#include "Scope.h"
#include "Tone.h"

namespace guitarrero
{

/// A tone made playable: its blocks as running DSP, in order.
///
/// Controls may be set from any thread; process() and snap() belong to the
/// audio thread. A chain is rebuilt whenever the tone's blocks change (one
/// added, removed, moved or given another variant); blocks that are the same
/// in both carry over, so their tails and settled state survive the edit.
class Chain
{
public:
    /// Index of a block's on/off switch among its controls.
    static constexpr int switchIndex = -1;

    /// Builds the chain of a tone. Not real-time safe. Blocks of a kind this
    /// version does not know are left out. Pass the chain being replaced as
    /// reuse to carry its matching blocks over.
    static std::shared_ptr<Chain> build (const Tone& tone, const Resources& resources, double sampleRate,
                                         const std::shared_ptr<Chain>& reuse = nullptr);

    int numBlocks() const noexcept { return (int) entries.size(); }

    /// Position of the block with an id, or -1.
    int findBlock (std::string_view blockId) const noexcept;
    const std::string& blockId (int block) const noexcept { return entries[(size_t) block]->id; }
    const BlockType& blockType (int block) const noexcept { return *entries[(size_t) block]->type; }

    /// Looks a "blockId.paramId" key up. param is switchIndex for an on/off key.
    bool resolve (std::string_view key, int& block, int& param) const noexcept;

    // --- controls, any thread ---------------------------------------------
    void setParam (int block, int param, float value) noexcept;
    float getParam (int block, int param) const noexcept;

    /// What a block last said about what it is doing inside (see Block::readout).
    float readout (int block, int index) const noexcept;

    /// How far a moving block (an LFO) pushes a control from its setting right now, in
    /// the control's 0..1 units; 0 for a control nothing moves.
    float offset (int block, int param) const noexcept;

    /// Whether anything in the chain moves a control.
    bool isMoved (int block, int param) const noexcept;

    /// By key, for convenience on control threads. An unknown key is ignored (and reads as fallback).
    void set (std::string_view key, float value) noexcept;
    float get (std::string_view key, float fallback = 0.0f) const noexcept;

    /// While a control is held (being recorded by hand), automation leaves it alone.
    void setHeld (int block, int param, bool held) noexcept;
    void releaseAll() noexcept;

    // --- watching a block, one interface thread ---------------------------------

    /// Has the audio thread set aside what goes into one block and what comes out of
    /// it, for the interface to draw what the block does; -1 stops it. A stereo
    /// signal is set aside as the two sides together.
    void watch (int block) noexcept;
    int watchedBlock() const noexcept { return watched.load (std::memory_order_relaxed); }

    /// Takes the samples the watched block has processed since the last call, up to
    /// maxSamples of them, oldest first, and returns how many there were.
    int readScope (float* in, float* out, int maxSamples) noexcept { return tap.read (in, out, maxSamples); }

    // --- audio thread ------------------------------------------------------

    /// Sets a control from automation, unless it is being held.
    void automate (int block, int param, float value) noexcept;

    /// Mono in, stereo out, at most maxProcessSize samples.
    void process (const float* input, float* outLeft, float* outRight, int numSamples, const ProcessContext& context) noexcept;

    /// Makes every block take up its settings at once, for a chain about to be
    /// heard after sitting idle.
    void snap() noexcept;

    double sampleRate() const noexcept { return rate; }

private:
    struct Entry
    {
        std::string id, choice;
        const BlockType* type = nullptr;
        std::unique_ptr<Block> block;
        std::atomic<bool> on { true };
        std::atomic<std::uint32_t> held { 0 };     // bit per control; the top bit is the switch

        // Audio thread state
        OnePole blend;                              // 1 when fully on, glides to avoid clicks
        bool idle = false;                          // skipped while off, so it must be reset before its return
    };

    static std::uint32_t heldBit (int param) noexcept { return param == switchIndex ? 0x80000000u : (1u << param); }

    /// A control a moving block pushes, and by how much all of them together push it now.
    struct Target
    {
        int block = 0, param = 0;
        float push = 0.0f;
    };

    /// One route of a moving block: which of the moving block's routes, to which target.
    struct Route
    {
        int source = 0, route = 0, target = 0;
    };

    void processPiece (const float* input, float* outLeft, float* outRight, int numSamples, const ProcessContext& context) noexcept;

    /// Runs the moving blocks on by a piece and pushes their controls.
    void modulate (int numSamples, const ProcessContext& context) noexcept;

    std::vector<std::shared_ptr<Entry>> entries;
    std::vector<int> movers;                        // the blocks that move controls, in order
    std::vector<Target> targets;
    std::vector<Route> routes;
    bool offsetsCleared = false;                    // what an earlier chain left pushed on blocks carried over
    double rate = 48000.0;
    std::array<float, (size_t) maxProcessSize> dryLeft {}, dryRight {};

    std::atomic<int> watched { -1 };
    ScopeTap tap;
    std::array<float, (size_t) maxProcessSize> scopeIn {}, scopeOut {};
};

} // namespace guitarrero
