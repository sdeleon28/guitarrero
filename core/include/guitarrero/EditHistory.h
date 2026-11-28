#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "AudioClip.h"
#include "SongData.h"
#include "Takes.h"

namespace guitarrero
{

/// A song's state as an undo step keeps it. The reference take is never written in
/// place once set (edits and recordings go into a copy), so steps share it.
struct SongState
{
    SongUserData data;
    std::shared_ptr<AudioClip> take;
    bool takeAvailable = false;     // with no take in memory: whether one is still to load
    SongTakes takes;
};

/// The steps one song's edits can be undone and redone by.
///
/// The oldest steps go first, past maxSteps or once the steps hold more than
/// maxTakes different reference takes, each a whole song of audio.
class EditHistory
{
public:
    static constexpr std::size_t maxSteps = 200;
    static constexpr std::size_t maxTakes = 8;

    /// A control moved again within this long of the last move of it is still the same step.
    static constexpr std::uint32_t mergeMs = 1500;

    /// Keeps what the song is before an edit as a step to undo to. An edit with a key (a
    /// fader: "fader 2") that follows one with the same key within mergeMs goes on with
    /// that step instead, and the state is not asked for. Returns whether a step was kept.
    bool checkpoint (const std::function<SongState()>& current, const std::string& key, std::uint32_t nowMs);

    /// Keeps a step to undo to, and lets the steps to redo go.
    void push (SongState before);

    bool canUndo() const noexcept { return ! undoSteps.empty(); }
    bool canRedo() const noexcept { return ! redoSteps.empty(); }

    /// The state the last step kept, the current one becoming a step to redo. Only when canUndo().
    SongState undo (SongState current);

    /// The state the last undo left, the current one becoming a step to undo. Only when canRedo().
    SongState redo (SongState current);

    bool isEmpty() const noexcept { return undoSteps.empty() && redoSteps.empty(); }

    /// Every state a step keeps, to undo to and to redo to.
    void forEachState (const std::function<void (const SongState&)>& visit) const;

private:
    void trim();

    std::vector<SongState> undoSteps, redoSteps;
    std::string lastKey;
    std::uint32_t lastAt = 0;
};

} // namespace guitarrero
