#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include "guitarrero/Pedalboard.h"
#include "guitarrero/Session.h"
#include "guitarrero/Song.h"
#include "guitarrero/SongData.h"
#include "guitarrero/Sync.h"
#include "guitarrero/Tone.h"

/// The library folder on this device: songs, setlists and tones, as described
/// in docs/library-format.md. Everything is read into memory by scan(); edits
/// go through the save and delete methods, which write straight to disk.
/// Used from the message thread unless a method says otherwise.
class Library
{
public:
    explicit Library (const juce::File& rootFolder);

    const juce::File& root() const noexcept { return rootFolder; }

    /// The folder a library lives in by default: ~/Music/Guitarrero on a computer
    /// (shared with the prep tool and GroupCtl), the app's documents on a phone.
    static juce::File defaultRoot();

    /// Reads the library from disk again, picking up anything the prep tool or a sync changed.
    void scan();

    /// Whether files were added, removed or rewritten by something other than
    /// this object since it last read or wrote the library: the server taking
    /// in another device's edits, the prep tool, another copy of the app or
    /// the plugin. Cheap enough to ask every couple of seconds.
    bool changedOutside() const;

    // --- songs -------------------------------------------------------------
    const std::vector<guitarrero::Song>& songs() const noexcept { return allSongs; }
    const guitarrero::Song* findSong (const std::string& id) const noexcept;
    juce::File songFolder (const std::string& id) const;

    guitarrero::SongUserData loadUserData (const std::string& songId) const;
    bool saveUserData (const std::string& songId, const guitarrero::SongUserData& data);

    /// Removes a song with everything in its folder, and takes it out of every setlist.
    bool deleteSong (const std::string& id);

    // --- setlists ----------------------------------------------------------
    const std::vector<guitarrero::Setlist>& setlists() const noexcept { return allSetlists; }
    const guitarrero::Setlist* findSetlist (const std::string& id) const noexcept;
    std::string createSetlist (const std::string& name);
    std::string duplicateSetlist (const std::string& id);
    bool saveSetlist (const guitarrero::Setlist& setlist);
    bool deleteSetlist (const std::string& id);

    // --- tones ---------------------------------------------------------------
    const std::vector<guitarrero::Tone>& tones() const noexcept { return allTones; }
    const guitarrero::Tone* findTone (const std::string& id) const noexcept;
    std::string createTone (const std::string& name, const std::string& ampId);

    /// A new tone that starts as a copy of another, under a name of its own.
    std::string createToneFrom (const guitarrero::Tone& source, const std::string& name);
    std::string duplicateTone (const std::string& id);
    /// Stores a tone. With writeToDisk false only the copy in memory changes,
    /// for edits that arrive many times a second; save it properly afterwards.
    bool saveTone (const guitarrero::Tone& tone, bool writeToDisk = true);
    bool deleteTone (const std::string& id);

    // --- pedalboards -----------------------------------------------------------
    const std::vector<guitarrero::Pedalboard>& boards() const noexcept { return allBoards; }
    const guitarrero::Pedalboard* findBoard (const std::string& id) const noexcept;

    /// Saves a set of slots as a new board and returns its id.
    std::string createBoard (const std::string& name, const std::vector<guitarrero::SlotAssignment>& slots);
    bool saveBoard (const guitarrero::Pedalboard& board);
    bool deleteBoard (const std::string& id);

    /// Copies the preset tones and boards the app comes with into the library,
    /// once: a new library gets them all, and an existing one gets those added
    /// since it was last given any. A preset the player changed or deleted is
    /// never put back.
    void installPresets();

    // --- audio (safe on a background thread) -----------------------------------

    /// Decodes a song's stems into memory. A stem that cannot be read is left null.
    std::shared_ptr<const guitarrero::StemSet> loadStems (const guitarrero::Song& song) const;

    /// The song's reference take of the dry guitar, or null when there is none.
    std::shared_ptr<guitarrero::AudioClip> loadTake (const std::string& songId) const;
    bool saveTake (const std::string& songId, const guitarrero::AudioClip& take) const;
    bool hasTake (const std::string& songId) const;
    bool deleteTake (const std::string& songId) const;

    /// The takes recorded going round loops of a song, kept beside its reference
    /// take, and each take's audio. Saving no groups removes the file.
    guitarrero::SongTakes loadTakeGroups (const std::string& songId) const;
    bool saveTakeGroups (const std::string& songId, const guitarrero::SongTakes& takes);
    std::shared_ptr<guitarrero::AudioClip> loadTakeClip (const std::string& songId, const std::string& file) const;
    bool saveTakeClip (const std::string& songId, const std::string& file, const guitarrero::AudioClip& clip) const;
    bool deleteTakeClip (const std::string& songId, const std::string& file) const;

    /// The files of loop takes a song has on disk, in a group or not.
    std::vector<std::string> takeClipFiles (const std::string& songId) const;

private:
    juce::File takeFile (const std::string& songId) const;
    juce::File takesFolder (const std::string& songId) const;
    static bool writeFlac (const juce::File& target, const guitarrero::AudioClip& clip);
    static bool writeText (const juce::File& file, const std::string& text);
    juce::int64 fingerprint() const;
    void remember() { known = fingerprint(); }

    juce::int64 known = 0;

    juce::File rootFolder;
    std::vector<guitarrero::Song> allSongs;
    std::vector<guitarrero::Setlist> allSetlists;
    std::vector<guitarrero::Tone> allTones;
    std::vector<guitarrero::Pedalboard> allBoards;
};

/// A library folder as sync sees it. Hashes are cached by size and modification
/// time so that large audio files are only read when they change. Deleted and
/// overwritten-in-conflict files are moved aside under .guitarrero rather than lost.
class DiskSyncStorage final : public guitarrero::SyncStorage
{
public:
    DiskSyncStorage (const juce::File& libraryRoot, const juce::String& deviceName);

    bool index (guitarrero::SyncIndex& out) override;
    bool read (const std::string& path, std::string& data, std::int64_t& modified) override;
    bool write (const std::string& path, const std::string& data, std::int64_t modified) override;
    bool remove (const std::string& path) override;
    void keepConflict (const std::string& path, const std::string& data) override;

private:
    juce::File fileFor (const std::string& path) const;

    juce::File root;
    juce::String device;
    juce::CriticalSection lock;
};
