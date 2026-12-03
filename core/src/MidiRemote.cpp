#include "guitarrero/MidiRemote.h"

#include <algorithm>

#include "guitarrero/ProgramChange.h"

namespace guitarrero
{

// --- launching songs ---------------------------------------------------------------

void MidiRemote::setLaunchList (std::shared_ptr<const LaunchList> list)
{
    const std::lock_guard<std::mutex> lock (launchLock);
    launches = std::move (list);
}

std::shared_ptr<const MidiRemote::LaunchList> MidiRemote::launchList() const
{
    const std::lock_guard<std::mutex> lock (launchLock);
    return launches;
}

int MidiRemote::programFor (int indexInList) const
{
    const auto list = launchList();
    if (list == nullptr || indexInList < 0 || indexInList >= (int) list->programs.size())
        return 0;
    if (list->programs[(size_t) indexInList] > 0)
        return list->programs[(size_t) indexInList];

    // Its place in the list, unless another song has claimed that number for itself.
    return songForProgram (list->programs, indexInList + 1) == indexInList ? indexInList + 1 : 0;
}

void MidiRemote::setLaunchDelayMs (double ms) noexcept
{
    launchDelay.store (std::clamp (ms, -5000.0, 10000.0));
}

int MidiRemote::launch (int channel, int note)
{
    lastChannelNumber.store (channel);
    lastNoteNumber.store (note);
    if (! listensToChannel (channelMask.load(), channel))
        return -1;

    const auto list = launchList();
    if (list == nullptr)
        return -1;
    const int index = songForProgram (list->programs, note);
    if (index < 0)
        return -1;

    // The band's first beat falls a known time from the note. After it, count in for
    // that long; before it, because the note took a while to get here, start that far in.
    const double bpm = list->bpms[(size_t) index];
    const double from = -launchDelay.load() / 1000.0 * bpm / 60.0;
    launchBeat.store (from);
    session.loadSong (list->songs[(size_t) index]);
    session.transport().play (from);
    return index;
}

// --- the mod control --------------------------------------------------------------

MidiRemote::ModTarget MidiRemote::targetFor (const Tone* tone, std::shared_ptr<Chain> chain)
{
    ModTarget target;
    if (tone == nullptr || chain == nullptr || ! tone->mod.isSet()
        || ! chain->resolve (tone->mod.control, target.block, target.param) || target.param == Chain::switchIndex)
        return {};
    target.chain = std::move (chain);
    target.key = tone->mod.control;
    target.range = tone->mod;
    return target;
}

void MidiRemote::setModTargets (const ModTargets& slots)
{
    auto shared = std::make_shared<const ModTargets> (slots);
    const std::lock_guard<std::mutex> lock (modLock);
    targets = std::move (shared);
}

std::shared_ptr<const MidiRemote::ModTargets> MidiRemote::modTargets() const
{
    const std::lock_guard<std::mutex> lock (modLock);
    return targets;
}

MidiRemote::ModReading MidiRemote::mod (int slot) const
{
    const auto slots = modTargets();
    if (slots == nullptr || slot < 0 || slot >= ToneRack::numSlots || (*slots)[(size_t) slot].chain == nullptr)
        return {};

    const auto& target = (*slots)[(size_t) slot];
    const auto& type = target.chain->blockType (target.block);
    const auto& spec = type.params[(size_t) target.param];
    const float value = target.chain->getParam (target.block, target.param);
    return { true, std::string (type.name) + " " + spec.name, spec.text != nullptr ? spec.text (value) : std::string(),
             target.range.positionOf (value) };
}

void MidiRemote::setModPosition (int slot, float position)
{
    const auto slots = modTargets();
    if (slots == nullptr || slot < 0 || slot >= ToneRack::numSlots || (*slots)[(size_t) slot].chain == nullptr)
        return;
    const auto& target = (*slots)[(size_t) slot];
    target.chain->setParam (target.block, target.param, target.range.valueAt (position));
}

void MidiRemote::controller (int number, int value)
{
    lastCc.store (number);
    lastCcValue.store (value);
    if (number != expressionCc.load())
        return;
    setModPosition (session.rack().liveSlot(), (float) value / 127.0f);
}

void MidiRemote::setExpressionController (int number) noexcept
{
    expressionCc.store (std::clamp (number, 0, 127));
}

} // namespace guitarrero
