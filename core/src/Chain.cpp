#include "guitarrero/Chain.h"

#include <algorithm>
#include <cmath>

namespace guitarrero
{

std::shared_ptr<Chain> Chain::build (const Tone& tone, const Resources& resources, double sampleRate,
                                     const std::shared_ptr<Chain>& reuse)
{
    auto chain = std::make_shared<Chain>();
    chain->rate = sampleRate;
    const bool canReuse = reuse != nullptr && std::fabs (reuse->rate - sampleRate) < 0.5;

    for (const auto& state : tone.chain)
    {
        const BlockType* type = findBlockType (state.type);
        if (type == nullptr)
            continue;   // from a newer version: kept in the tone, left out of the sound

        std::shared_ptr<Entry> entry;

        // The same block as before (same id, kind and variant) keeps running as it was.
        if (canReuse)
            for (const auto& existing : reuse->entries)
                if (existing->id == state.id && existing->type == type && existing->choice == state.choice)
                    entry = existing;

        if (entry == nullptr)
        {
            entry = std::make_shared<Entry>();
            entry->id = state.id;
            entry->choice = state.choice;
            entry->type = type;
            entry->block = type->create (resources, state.choice);

            // Controls are set before preparing so the block settles on the right sound.
            for (int p = 0; p < (int) type->params.size(); ++p)
                entry->block->setParam (p, tone.get (makeKey (state.id, type->params[(size_t) p].id), type->params[(size_t) p].defaultValue));
            entry->block->prepare (sampleRate);
            entry->blend.setTimeConstant (sampleRate, 0.01);
            entry->blend.reset (state.on ? 1.0f : 0.0f);
            entry->idle = ! state.on;
        }
        else
        {
            for (int p = 0; p < (int) type->params.size(); ++p)
                entry->block->setParam (p, tone.get (makeKey (state.id, type->params[(size_t) p].id), type->params[(size_t) p].defaultValue));
        }

        entry->on.store (state.on, std::memory_order_relaxed);
        chain->entries.push_back (std::move (entry));
    }

    // The controls each moving block moves, as far as they are there to be moved: not
    // switches, and not the moving block's own.
    for (int source = 0; source < chain->numBlocks(); ++source)
    {
        const BlockType& type = chain->blockType (source);
        if (type.routes <= 0)
            continue;
        chain->movers.push_back (source);
        const BlockState* state = tone.findBlock (chain->blockId (source));
        for (int route = 0; state != nullptr && route < std::min (type.routes, (int) state->targets.size()); ++route)
        {
            int block = 0, param = 0;
            if (! chain->resolve (state->targets[(size_t) route], block, param) || param == switchIndex || block == source)
                continue;

            int target = 0;
            while (target < (int) chain->targets.size()
                   && (chain->targets[(size_t) target].block != block || chain->targets[(size_t) target].param != param))
                ++target;
            if (target == (int) chain->targets.size())
                chain->targets.push_back ({ block, param, 0.0f });
            chain->routes.push_back ({ source, route, target });
        }
    }
    return chain;
}

int Chain::findBlock (std::string_view id) const noexcept
{
    for (int i = 0; i < (int) entries.size(); ++i)
        if (entries[(size_t) i]->id == id)
            return i;
    return -1;
}

bool Chain::resolve (std::string_view key, int& block, int& param) const noexcept
{
    const std::size_t dot = key.rfind ('.');
    if (dot == std::string_view::npos)
        return false;

    block = findBlock (key.substr (0, dot));
    if (block < 0)
        return false;

    const std::string_view paramId = key.substr (dot + 1);
    if (paramId == "on")
    {
        param = switchIndex;
        return true;
    }
    param = entries[(size_t) block]->type->findParam (paramId);
    return param >= 0;
}

void Chain::setParam (int block, int param, float value) noexcept
{
    if (block < 0 || block >= numBlocks())
        return;
    auto& entry = *entries[(size_t) block];
    if (param == switchIndex)
        entry.on.store (value > 0.5f, std::memory_order_relaxed);
    else
        entry.block->setParam (param, value);
}

float Chain::getParam (int block, int param) const noexcept
{
    if (block < 0 || block >= numBlocks())
        return 0.0f;
    const auto& entry = *entries[(size_t) block];
    if (param == switchIndex)
        return entry.on.load (std::memory_order_relaxed) ? 1.0f : 0.0f;
    return entry.block->getParam (param);
}

float Chain::readout (int block, int index) const noexcept
{
    return block >= 0 && block < numBlocks() ? entries[(size_t) block]->block->readout (index) : 0.0f;
}

float Chain::offset (int block, int param) const noexcept
{
    return block >= 0 && block < numBlocks() && param >= 0 ? entries[(size_t) block]->block->offset (param) : 0.0f;
}

bool Chain::isMoved (int block, int param) const noexcept
{
    for (const auto& target : targets)
        if (target.block == block && target.param == param)
            return true;
    return false;
}

void Chain::set (std::string_view key, float value) noexcept
{
    int block = 0, param = 0;
    if (resolve (key, block, param))
        setParam (block, param, value);
}

float Chain::get (std::string_view key, float fallback) const noexcept
{
    int block = 0, param = 0;
    return resolve (key, block, param) ? getParam (block, param) : fallback;
}

void Chain::setHeld (int block, int param, bool held) noexcept
{
    if (block < 0 || block >= numBlocks() || param >= maxBlockParams)
        return;
    auto& bits = entries[(size_t) block]->held;
    if (held)
        bits.fetch_or (heldBit (param), std::memory_order_relaxed);
    else
        bits.fetch_and (~heldBit (param), std::memory_order_relaxed);
}

void Chain::releaseAll() noexcept
{
    for (auto& entry : entries)
        entry->held.store (0, std::memory_order_relaxed);
}

void Chain::automate (int block, int param, float value) noexcept
{
    if (block < 0 || block >= numBlocks())
        return;
    if ((entries[(size_t) block]->held.load (std::memory_order_relaxed) & heldBit (param)) == 0)
        setParam (block, param, value);
}

void Chain::watch (int block) noexcept
{
    block = block >= 0 && block < numBlocks() ? block : -1;
    if (watched.exchange (block, std::memory_order_relaxed) != block)
        tap.clear();        // what is left belongs to the block watched before
}

void Chain::snap() noexcept
{
    for (auto& entry : entries)
    {
        const bool on = entry->on.load (std::memory_order_relaxed);
        entry->blend.reset (on ? 1.0f : 0.0f);
        entry->block->snap();
        if (! on && ! entry->idle)
        {
            entry->block->reset();
            entry->idle = true;
        }
    }
}

void Chain::process (const float* input, float* left, float* right, int n, const ProcessContext& context) noexcept
{
    if (! offsetsCleared)
    {
        // A block carried over from the chain before may have been left pushed by a route that is gone.
        for (auto& entry : entries)
            entry->block->clearOffsets();
        offsetsCleared = true;
    }

    if (movers.empty())
    {
        processPiece (input, left, right, n, context);
        return;
    }

    // Moved controls move in steps this far apart, which the blocks' own smoothing joins up.
    constexpr int step = 64;
    for (int pos = 0; pos < n; pos += step)
    {
        const int piece = std::min (step, n - pos);
        const ProcessContext here { context.beat + pos * context.beatsPerSample, context.beatsPerSample };
        modulate (piece, here);
        processPiece (input + pos, left + pos, right + pos, piece, here);
    }
}

void Chain::modulate (int n, const ProcessContext& context) noexcept
{
    for (auto& target : targets)
        target.push = 0.0f;

    for (const int source : movers)
    {
        Entry& entry = *entries[(size_t) source];
        const float on = entry.on.load (std::memory_order_relaxed) ? 1.0f : 0.0f;

        // Switched on and off, it brings its push in and out as gently as a block its sound.
        if (on == 0.0f && entry.blend.value() < 1.0e-4f)
        {
            entry.blend.reset (0.0f);
            entry.idle = true;
            continue;
        }
        if (on == 1.0f && entry.blend.value() > 0.9999f)
            entry.blend.reset (1.0f);
        else
            for (int i = 0; i < n; ++i)
                entry.blend.process (on);
        entry.idle = false;

        entry.block->modulate (n, context);
        const float gain = entry.blend.value();
        for (const auto& route : routes)
            if (route.source == source)
                targets[(size_t) route.target].push += gain * entry.block->push (route.route);
    }

    for (const auto& target : targets)
        entries[(size_t) target.block]->block->setOffset (target.param, target.push);
}

void Chain::processPiece (const float* input, float* left, float* right, int n, const ProcessContext& context) noexcept
{
    std::copy (input, input + n, left);
    bool stereo = false;    // until a stereo block runs, right is not in use

    const int watching = watched.load (std::memory_order_relaxed);
    const auto together = [&] (float* into, bool bothSides)
    {
        for (int i = 0; i < n; ++i)
            into[i] = bothSides ? 0.5f * (left[i] + right[i]) : left[i];
    };

    for (int index = 0; index < (int) entries.size(); ++index)
    {
        Entry& entry = *entries[(size_t) index];
        const bool isWatched = index == watching;
        const float target = entry.on.load (std::memory_order_relaxed) ? 1.0f : 0.0f;

        // A block that moves controls leaves the sound alone; modulate() runs it.
        if (entry.type->routes > 0)
        {
            if (isWatched)
            {
                together (scopeIn.data(), stereo);
                tap.write (scopeIn.data(), scopeIn.data(), n);
            }
            continue;
        }

        // Fully off: costs nothing. Whatever was ringing inside is dropped, so
        // that it does not reappear when the block is switched back on.
        if (target == 0.0f && entry.blend.value() < 1.0e-4f)
        {
            if (! entry.idle)
            {
                entry.block->reset();
                entry.blend.reset (0.0f);
                entry.idle = true;
            }
            if (isWatched)
            {
                // Switched off, the guitar comes out of it as it went in.
                together (scopeIn.data(), stereo);
                tap.write (scopeIn.data(), scopeIn.data(), n);
            }
            continue;
        }
        if (entry.idle)
        {
            entry.block->snap();
            entry.idle = false;
        }

        const bool blending = target < 1.0f || entry.blend.value() < 0.9999f;
        const bool blockIsStereo = entry.block->isStereo();

        if (blockIsStereo && ! stereo)
            std::copy (left, left + n, right);
        if (! blockIsStereo && stereo)
        {
            // A mono block after a stereo one hears both sides together.
            for (int i = 0; i < n; ++i)
                left[i] = 0.5f * (left[i] + right[i]);
            stereo = false;
        }

        if (blending)
        {
            std::copy (left, left + n, dryLeft.begin());
            if (blockIsStereo)
                std::copy (right, right + n, dryRight.begin());
        }
        if (isWatched)
            together (scopeIn.data(), blockIsStereo);

        entry.block->process (left, right, n, context);

        if (blending)
        {
            // Crossfade between the block and what went into it, so switching it does not click.
            for (int i = 0; i < n; ++i)
            {
                const float b = entry.blend.process (target);
                left[i] = dryLeft[(size_t) i] + b * (left[i] - dryLeft[(size_t) i]);
                if (blockIsStereo)
                    right[i] = dryRight[(size_t) i] + b * (right[i] - dryRight[(size_t) i]);
            }
        }
        else
        {
            entry.blend.reset (1.0f);
        }

        if (isWatched)
        {
            together (scopeOut.data(), blockIsStereo);
            tap.write (scopeIn.data(), scopeOut.data(), n);
        }

        stereo = blockIsStereo;
    }

    if (! stereo)
        std::copy (left, left + n, right);
}

} // namespace guitarrero
