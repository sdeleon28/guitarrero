#pragma once

#include <map>
#include <memory>
#include <string>

#include "Chain.h"

namespace guitarrero
{

/// What decides whether a tone needs a new chain: its blocks and what its LFOs move, not their settings.
std::string shapeOf (const Tone& tone);

/// The running chains of the library's tones, one per tone and use, shared by every song.
///
/// A use tells apart the chains one tone needs at once: "0" for its first slot in a
/// song, "1" for a second slot with the same tone, "audition" for the tone builder.
/// Chains are built for a sample rate, and with the amps' captures and cabinets once
/// they are loaded; asked for a chain on other terms, the cache lets every chain go.
/// Used from one control thread.
class ChainCache
{
public:
    /// What chains are built for.
    struct Target
    {
        double sampleRate = 0.0;
        bool withAssets = false;    // whether the resources have the captures and cabinets in them
    };

    /// Whether the chains held were built on other terms than these.
    bool isStale (Target target) const noexcept;

    /// The chain of a tone for a use, built if there is none or its blocks changed. Blocks
    /// that are the same as before carry over, tails and all.
    std::shared_ptr<Chain> chainFor (const Tone& tone, const std::string& use, const Resources& resources, Target target);

    /// The chain of a tone for a use, or null when none was built.
    std::shared_ptr<Chain> find (const std::string& toneId, const std::string& use) const;

    /// A tone was edited. Its chains are rebuilt when its blocks changed, and otherwise take
    /// up the new settings as they are. Returns whether its blocks changed.
    bool toneEdited (const Tone& before, const Tone& after, const Resources& resources);

    /// Lets the chains of a tone go.
    void forget (const std::string& toneId);

    /// Lets every chain go.
    void clear() noexcept { chains.clear(); }

    int size() const noexcept { return (int) chains.size(); }

private:
    struct Cached
    {
        std::string shape;
        std::shared_ptr<Chain> chain;
    };

    static std::string keyOf (const std::string& toneId, const std::string& use) { return toneId + "#" + use; }
    static bool isOf (const std::string& key, const std::string& toneId) { return key.rfind (toneId + "#", 0) == 0; }

    std::map<std::string, Cached> chains;
    Target builtFor;
};

} // namespace guitarrero
