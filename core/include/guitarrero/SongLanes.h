#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Chain.h"
#include "SongData.h"

namespace guitarrero
{

/// A lane of a song: a control of a slot's tone ("blockId.paramId", or "blockId.on"),
/// or with volumeSlot the guitar's volume pedal.
struct LaneRef
{
    static constexpr int volumeSlot = -1;
    int slot = volumeSlot;
    std::string key;

    bool isVolume() const noexcept { return slot == volumeSlot; }
    bool operator== (const LaneRef& other) const noexcept { return slot == other.slot && key == other.key; }
    bool operator!= (const LaneRef& other) const noexcept { return ! (*this == other); }
};

/// Reads a song's lanes against the tones in its slots and the chains they run in.
class SongLanes
{
public:
    using ToneOf = std::function<const Tone* (int slot)>;                    // null for an empty slot
    using ChainOf = std::function<std::shared_ptr<Chain> (int slot)>;        // null for an empty slot

    SongLanes (const SongUserData& dataToRead, ToneOf toneOfSlot, ChainOf chainOfSlot)
        : data (dataToRead), toneOf (std::move (toneOfSlot)), chainOf (std::move (chainOfSlot)) {}

    /// The lanes that move somewhere in a stretch: the slots' controls in slot order, then the volume.
    std::vector<LaneRef> lanesIn (BeatRange stretch) const;

    /// Whether a control of a tone moves somewhere in a stretch (the volume is not one).
    bool anyControlMovesIn (BeatRange stretch) const;

    /// Whether a lane can be drawn: the volume, or a control of a slot's tone that its chain has.
    bool exists (const LaneRef& lane) const;

    /// A lane's points; empty when it is not automated.
    std::vector<AutomationPoint> points (const LaneRef& lane) const;

    /// What a lane holds before its first point: the tone's own setting, or full volume.
    float base (const LaneRef& lane) const;

    /// How many choices a lane steps between: 2 for an on/off switch, the control's own for
    /// one that is one of a few choices, 0 for a lane that glides.
    int steps (const LaneRef& lane) const;

    /// A lane's name ("Delay Mix", "Delay 2 On", "Volume").
    std::string name (const LaneRef& lane) const;

    /// How a value of a lane reads ("32%", "-6.0 dB", "On").
    std::string reading (const LaneRef& lane, float value) const;

private:
    bool resolve (const LaneRef& lane, int& block, int& param, std::shared_ptr<Chain>& chain) const;

    const SongUserData& data;
    ToneOf toneOf;
    ChainOf chainOf;
};

/// Puts a lane's new points in a song, taking the lane out when it has none left.
void putLanePoints (SongUserData& data, const LaneRef& lane, std::vector<AutomationPoint> points);

} // namespace guitarrero
