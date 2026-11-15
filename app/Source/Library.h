#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include "divague/Pedalboard.h"
#include "divague/Session.h"
#include "divague/Song.h"
#include "divague/SongData.h"
#include "divague/Sync.h"
#include "divague/Tone.h"

/// The library folder on this device: songs, setlists and tones, as described
/// in docs/library-format.md. Everything is read into memory by scan(); edits
/// go through the save and delete methods, which write straight to disk.
/// Used from the message thread unless a method says otherwise.
class Library
{
public:
    explicit Library (const juce::File& rootFolder);

    const juce::File& root() const noexcept { return rootFolder; }

    /// The folder a library lives in by default: ~/Music/Divague on a computer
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
    const std::vector<divague::Song>& songs() const noexcept { return allSongs; }
    const divague::Song* findSong (const std::string& id) const noexcept;
    juce::File songFolder (const std::string& id) const;

    divague::SongUserData loadUserData (const std::string& songId) const;
    bool saveUserData (const std::string& songId, const divague::SongUserData& data);

    /// Removes a song with everything in its folder, and takes it out of every setlist.
    bool deleteSong (const std::string& id);

    // --- setlists ----------------------------------------------------------
    const std::vector<divague::Setlist>& setlists() const noexcept { return allSetlists; }
    const divague::Setlist* findSetlist (const std::string& id) const noexcept;
    std::string createSetlist (const std::string& name);
    std::string duplicateSetlist (const std::string& id);
    bool saveSetlist (const divague::Setlist& setlist);
    bool deleteSetlist (const std::string& id);

    // --- tones ---------------------------------------------------------------
    const std::vector<divague::Tone>& tones() const noexcept { return allTones; }
    const divague::Tone* findTone (const std::string& id) const noexcept;
    std::string createTone (const std::string& name, const std::string& ampId);

    /// A new tone that starts as a copy of another, under a name of its own.
    std::string createToneFrom (const divague::Tone& source, const std::string& name);
    std::string duplicateTone (const std::string& id);
    /// Stores a tone. With writeToDisk false only the copy in memory changes,
    /// for edits that arrive many times a second; save it properly afterwards.
    bool saveTone (const divague::Tone& tone, bool writeToDisk = true);
    bool deleteTone (const std::string& id);

    // --- pedalboards -----------------------------------------------------------
    const std::vector<divague::Pedalboard>& boards() const noexcept { return allBoards; }
    const divague::Pedalboard* findBoard (const std::string& id) const noexcept;

    /// Saves a set of slots as a new board and returns its id.
    std::string createBoard (const std::string& name, const std::vector<divague::SlotAssignment>& slots);
    bool saveBoard (const divague::Pedalboard& board);
    bool deleteBoard (const std::string& id);

    /// Copies the preset tones and boards the app comes with into the library,
    /// once: a new library gets them all, and an existing one gets those added
    /// since it was last given any. A preset the player changed or deleted is
    /// never put back.
    void installPresets();

    // --- audio (safe on a background thread) -----------------------------------

    /// Decodes a song's stems into memory. A stem that cannot be read is left null.
    std::shared_ptr<const divague::StemSet> loadStems (const divague::Song& song) const;

    /// The song's reference take of the dry guitar, or null when there is none.
    std::shared_ptr<divague::AudioClip> loadTake (const std::string& songId) const;
    bool saveTake (const std::string& songId, const divague::AudioClip& take) const;
    bool hasTake (const std::string& songId) const;
    bool deleteTake (const std::string& songId) const;

private:
    juce::File takeFile (const std::string& songId) const;
    static bool writeText (const juce::File& file, const std::string& text);
    juce::int64 fingerprint() const;
    void remember() { known = fingerprint(); }

    juce::int64 known = 0;

    juce::File rootFolder;
    std::vector<divague::Song> allSongs;
    std::vector<divague::Setlist> allSetlists;
    std::vector<divague::Tone> allTones;
    std::vector<divague::Pedalboard> allBoards;
};

/// A library folder as sync sees it. Hashes are cached by size and modification
/// time so that large audio files are only read when they change. Deleted and
/// overwritten-in-conflict files are moved aside under .divague rather than lost.
class DiskSyncStorage final : public divague::SyncStorage
{
public:
    DiskSyncStorage (const juce::File& libraryRoot, const juce::String& deviceName);

    bool index (divague::SyncIndex& out) override;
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
