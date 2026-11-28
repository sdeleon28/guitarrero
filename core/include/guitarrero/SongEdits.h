#pragma once

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "EditHistory.h"
#include "TakePeaks.h"

namespace guitarrero
{

/// What the player changed in a song and has not saved yet, with the steps to undo it.
///
/// The app keeps one for the song being played and one for every song switched away
/// from with edits, until they are saved.
struct SongEdits
{
    SongUserData data;
    SongTakes takes;                    // the groups of takes recorded round a loop
    bool takeAvailable = false;         // with no reference take in memory: whether one is still to load

    /// The reference take while the song is put aside. The session holds the take of the
    /// song being played, so this is null for that one.
    std::shared_ptr<AudioClip> take;

    EditHistory history;
    bool dataDirty = false, takeDirty = false, takesDirty = false;

    // The loop takes' audio as far as it is loaded, and every take file the song has on disk.
    std::map<std::string, std::shared_ptr<const AudioClip>> clips;
    std::map<std::string, std::shared_ptr<const TakePeaks>> peaks;
    std::set<std::string> knownClips;

    bool dirty() const noexcept { return dataDirty || takeDirty || takesDirty; }

    /// Whether there is anything to keep: edits not saved, or steps to undo or redo.
    bool isWorthKeeping() const noexcept { return dirty() || ! history.isEmpty(); }

    /// The take files on disk that no group has any more and no step can bring back.
    std::vector<std::string> clipsNoLongerWanted() const;

    /// Lets the audio and the record of take files go.
    void forgetClips (const std::vector<std::string>& files);
};

} // namespace guitarrero
