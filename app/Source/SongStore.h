#pragma once

#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>

#include <optional>

#include "guitarrero/SongEdits.h"
#include "guitarrero/TakeRecorder.h"

#include "Library.h"

/// The songs' edits on their way to and from disk: what a song was saved with, the edits of
/// songs switched away from until they are saved, and the file work, done on one thread so
/// files are read and written in the order asked for (a song's take is never read back
/// before the save of it that was asked for first).
///
/// Used from the message thread.
class SongStore final
{
public:
    /// Free play's edits are kept in the settings file.
    SongStore (Library& libraryToUse, juce::PropertiesFile* settingsFile);

    /// Waits for files still being written: takes cannot be recorded again.
    ~SongStore();

    /// A song as it was saved: its data (with the player's usual tones when it was never set
    /// up), its groups of takes and whether it has a reference take. Null for free play.
    guitarrero::SongEdits open (const guitarrero::Song* song) const;

    /// What free play was left with, or a board that covers the usual ground, or failing that
    /// the first tones there are.
    guitarrero::SongUserData freePlayData() const;

    // --- songs switched away from ------------------------------------------------------

    /// Keeps a song's edits while another is played, when there is anything to keep.
    void park (const std::string& songId, guitarrero::SongEdits edits);

    /// Takes back the edits a song was left with. What was saved of them is read again,
    /// as a sync may have changed it since.
    std::optional<guitarrero::SongEdits> unpark (const std::string& songId);

    /// The data of a song switched away from with edits, or nullptr.
    const guitarrero::SongUserData* parkedData (const std::string& songId) const;

    /// Whether a song switched away from has edits not saved.
    bool anyParkedUnsaved() const;

    // --- writing ---------------------------------------------------------------------------

    /// Writes what is not saved of a song's edits: its data, its reference take and its
    /// groups of takes, and deletes the take files no group or step needs any more.
    /// An empty id is free play, which only has data.
    void write (const std::string& songId, guitarrero::SongEdits& edits);

    /// Writes the songs switched away from.
    void writeParked();

    /// Writes takes recorded round a loop, under their own names, as soon as they are recorded.
    void saveClips (const std::string& songId, const guitarrero::TakeRecorder::NewClips& clips);

    // --- reading -----------------------------------------------------------------------------

    struct Wanted
    {
        bool stems = false, take = false;
        std::vector<std::string> clips;
        bool any() const noexcept { return stems || take || ! clips.empty(); }
    };

    struct Loaded
    {
        std::shared_ptr<const guitarrero::StemSet> stems;
        std::shared_ptr<guitarrero::AudioClip> take;
        std::map<std::string, std::shared_ptr<const guitarrero::AudioClip>> clips;
        std::map<std::string, std::shared_ptr<const guitarrero::TakePeaks>> peaks;
    };

    /// Reads a song's backing, reference take and loop takes after the writes asked for
    /// before. done is called on the message thread, unless the store has gone by then.
    void load (const guitarrero::Song& song, Wanted wanted, std::function<void (Loaded)> done);

private:
    void saveTake (const std::string& songId, std::shared_ptr<guitarrero::AudioClip> take);

    Library& lib;
    juce::PropertiesFile* props;
    std::map<std::string, guitarrero::SongEdits> parked;
    juce::ThreadPool files { 1 };

    JUCE_DECLARE_WEAK_REFERENCEABLE (SongStore)
};
