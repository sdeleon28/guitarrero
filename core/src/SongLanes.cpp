#include "guitarrero/SongLanes.h"

#include <cctype>
#include <cmath>
#include <cstdio>

namespace guitarrero
{

namespace
{
    std::string percent (float value)
    {
        return std::to_string (std::lround (value * 100.0f)) + "%";
    }
}

bool SongLanes::resolve (const LaneRef& lane, int& block, int& param, std::shared_ptr<Chain>& chain) const
{
    if (lane.isVolume())
        return false;
    chain = chainOf (lane.slot);
    return chain != nullptr && chain->resolve (lane.key, block, param);
}

std::vector<LaneRef> SongLanes::lanesIn (BeatRange stretch) const
{
    std::vector<LaneRef> found;
    for (int slot = 0; slot < maxSongSlots; ++slot)
        for (const auto& lane : data.lanes)
        {
            const LaneRef ref { slot, lane.param };
            if (lane.slot == slot && exists (ref) && movesWithin (lane.points, stretch, base (ref), steps (ref) > 0))
                found.push_back (ref);
        }
    if (movesWithin (data.volume, stretch, fullVolume, false))
        found.push_back ({});
    return found;
}

bool SongLanes::anyControlMovesIn (BeatRange stretch) const
{
    for (const auto& lane : data.lanes)
    {
        const LaneRef ref { lane.slot, lane.param };
        if (movesWithin (lane.points, stretch, base (ref), steps (ref) > 0) && exists (ref))
            return true;
    }
    return false;
}

bool SongLanes::exists (const LaneRef& lane) const
{
    if (lane.isVolume())
        return true;
    int block = 0, param = 0;
    std::shared_ptr<Chain> chain;
    return toneOf (lane.slot) != nullptr && resolve (lane, block, param, chain);
}

std::vector<AutomationPoint> SongLanes::points (const LaneRef& lane) const
{
    if (lane.isVolume())
        return data.volume;
    if (const auto* found = data.findLane (lane.slot, lane.key))
        return found->points;
    return {};
}

float SongLanes::base (const LaneRef& lane) const
{
    if (lane.isVolume())
        return fullVolume;
    const auto* tone = toneOf (lane.slot);
    return tone != nullptr ? tone->get (lane.key) : 0.0f;
}

int SongLanes::steps (const LaneRef& lane) const
{
    if (lane.isVolume())
        return 0;
    if (isSwitchKey (lane.key))
        return 2;
    int block = 0, param = 0;
    std::shared_ptr<Chain> chain;
    if (! resolve (lane, block, param, chain) || param == Chain::switchIndex)
        return 0;
    return chain->blockType (block).params[(size_t) param].steps;
}

std::string SongLanes::name (const LaneRef& lane) const
{
    if (lane.isVolume())
        return "Volume";
    int block = 0, param = 0;
    std::shared_ptr<Chain> chain;
    if (! resolve (lane, block, param, chain))
        return lane.key;
    const auto& type = chain->blockType (block);

    // A second block of a kind is told apart by its number, as its id has it ("delay-2").
    std::string blockName = type.name;
    std::string blockId, paramId;
    if (splitKey (lane.key, blockId, paramId))
        if (const auto dash = blockId.rfind ('-'); dash != std::string::npos && dash + 1 < blockId.size()
                                                     && std::isdigit ((unsigned char) blockId[dash + 1]))
            blockName += " " + blockId.substr (dash + 1);

    if (param == Chain::switchIndex)
        return blockName + " On";
    return blockName + " " + type.params[(size_t) param].name;
}

std::string SongLanes::reading (const LaneRef& lane, float value) const
{
    if (lane.isVolume())
    {
        const float gain = volumeGain (value);
        if (gain <= 0.0f)
            return "Off";
        char text[32];
        std::snprintf (text, sizeof (text), "%.1f dB", 20.0 * std::log10 ((double) gain));
        return text;
    }
    if (steps (lane) == 2 && isSwitchKey (lane.key))
        return value >= 0.5f ? "On" : "Off";
    int block = 0, param = 0;
    std::shared_ptr<Chain> chain;
    if (! resolve (lane, block, param, chain) || param == Chain::switchIndex)
        return percent (value);
    const auto& spec = chain->blockType (block).params[(size_t) param];
    return spec.text != nullptr ? spec.text (value) : percent (value);
}

void putLanePoints (SongUserData& data, const LaneRef& lane, std::vector<AutomationPoint> points)
{
    if (lane.isVolume())
    {
        data.volume = std::move (points);
        return;
    }
    auto* found = data.findLane (lane.slot, lane.key);
    if (points.empty())
    {
        if (found != nullptr)
            data.lanes.erase (data.lanes.begin() + (found - data.lanes.data()));
        return;
    }
    if (found == nullptr)
    {
        data.lanes.push_back ({ lane.slot, lane.key, {} });
        found = &data.lanes.back();
    }
    found->points = std::move (points);
}

} // namespace guitarrero
