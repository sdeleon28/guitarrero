#include "guitarrero/ChainCache.h"

#include <cmath>

namespace guitarrero
{

std::string shapeOf (const Tone& tone)
{
    std::string shape;
    for (const auto& block : tone.chain)
    {
        shape += block.id + ":" + block.type + ":" + block.choice;
        for (const auto& target : block.targets)
            shape += ">" + target;      // what an LFO moves is wired into the chain
        shape += "|";
    }
    return shape;
}

bool ChainCache::isStale (Target target) const noexcept
{
    return std::abs (target.sampleRate - builtFor.sampleRate) > 0.5 || target.withAssets != builtFor.withAssets;
}

std::shared_ptr<Chain> ChainCache::chainFor (const Tone& tone, const std::string& use, const Resources& resources, Target target)
{
    if (isStale (target))
    {
        chains.clear();
        builtFor = target;
    }

    auto& cached = chains[keyOf (tone.id, use)];
    const std::string shape = shapeOf (tone);
    if (cached.chain == nullptr || cached.shape != shape)
    {
        cached.chain = Chain::build (tone, resources, builtFor.sampleRate, cached.chain);
        cached.shape = shape;
    }
    return cached.chain;
}

std::shared_ptr<Chain> ChainCache::find (const std::string& toneId, const std::string& use) const
{
    const auto found = chains.find (keyOf (toneId, use));
    return found != chains.end() ? found->second.chain : nullptr;
}

bool ChainCache::toneEdited (const Tone& before, const Tone& after, const Resources& resources)
{
    const bool reshaped = shapeOf (before) != shapeOf (after);
    for (auto& [key, cached] : chains)
    {
        if (! isOf (key, after.id) || cached.chain == nullptr)
            continue;

        if (reshaped)
        {
            cached.chain = Chain::build (after, resources, builtFor.sampleRate, cached.chain);
            cached.shape = shapeOf (after);
            continue;
        }

        for (const auto& block : after.chain)
        {
            cached.chain->set (makeKey (block.id, "on"), block.on ? 1.0f : 0.0f);
            for (const auto& [param, value] : block.params)
                cached.chain->set (makeKey (block.id, param), value);
        }
    }
    return reshaped;
}

void ChainCache::forget (const std::string& toneId)
{
    for (auto it = chains.begin(); it != chains.end();)
        it = isOf (it->first, toneId) ? chains.erase (it) : std::next (it);
}

} // namespace guitarrero
