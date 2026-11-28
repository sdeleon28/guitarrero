#include "guitarrero/EditHistory.h"

#include <set>

namespace guitarrero
{

bool EditHistory::checkpoint (const std::function<SongState()>& current, const std::string& key, std::uint32_t nowMs)
{
    const bool same = ! key.empty() && key == lastKey && nowMs - lastAt < mergeMs && ! undoSteps.empty();
    lastAt = nowMs;
    if (same)
        return false;
    push (current());
    lastKey = key;
    return true;
}

void EditHistory::push (SongState before)
{
    undoSteps.push_back (std::move (before));
    redoSteps.clear();
    lastKey.clear();
    trim();
}

void EditHistory::trim()
{
    const auto takesHeld = [this]
    {
        std::set<const AudioClip*> takes;
        for (const auto& state : undoSteps)
            if (state.take != nullptr)
                takes.insert (state.take.get());
        return takes.size();
    };
    while (undoSteps.size() > maxSteps || (undoSteps.size() > 1 && takesHeld() > maxTakes))
        undoSteps.erase (undoSteps.begin());
}

SongState EditHistory::undo (SongState current)
{
    auto state = std::move (undoSteps.back());
    undoSteps.pop_back();
    redoSteps.push_back (std::move (current));
    lastKey.clear();
    return state;
}

SongState EditHistory::redo (SongState current)
{
    auto state = std::move (redoSteps.back());
    redoSteps.pop_back();
    undoSteps.push_back (std::move (current));
    lastKey.clear();
    return state;
}

void EditHistory::forEachState (const std::function<void (const SongState&)>& visit) const
{
    for (const auto& state : undoSteps)
        visit (state);
    for (const auto& state : redoSteps)
        visit (state);
}

} // namespace guitarrero
