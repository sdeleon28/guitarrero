#include "Library.h"

#include "divague/Presets.h"

namespace
{
    std::string readText (const juce::File& file)
    {
        return file.existsAsFile() ? file.loadFileAsString().toStdString() : std::string();
    }

    template <typename Item>
    std::vector<std::string> idsOf (const std::vector<Item>& items)
    {
        std::vector<std::string> ids;
        for (const auto& item : items)
            ids.push_back (item.id);
        return ids;
    }

    juce::AudioFormatManager& formats()
    {
        // Created on first use; reading through it afterwards is thread safe.
        static juce::AudioFormatManager manager;
        static const bool registered = [] { manager.registerBasicFormats(); return true; }();
        juce::ignoreUnused (registered);
        return manager;
    }

    /// Decodes a whole audio file. Stems become 16-bit to halve the memory a song
    /// needs; a guitar take stays in floating point.
    std::shared_ptr<divague::AudioClip> decode (const juce::File& file, bool asFloat)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (formats().createReaderFor (file));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels == 0)
            return nullptr;

        auto clip = std::make_shared<divague::AudioClip>();
        clip->channels = asFloat ? 1 : juce::jmin (2, (int) reader->numChannels);
        clip->sampleRate = reader->sampleRate;

        const auto frames = (size_t) reader->lengthInSamples;
        if (asFloat)
            clip->pcmFloat.resize (frames);
        else
            clip->pcm16.resize (frames * (size_t) clip->channels);

        constexpr int chunk = 32768;
        juce::AudioBuffer<float> buffer (clip->channels, chunk);

        for (juce::int64 pos = 0; pos < reader->lengthInSamples; pos += chunk)
        {
            const int n = (int) juce::jmin ((juce::int64) chunk, reader->lengthInSamples - pos);
            if (! reader->read (&buffer, 0, n, pos, true, clip->channels > 1))
                return nullptr;

            for (int c = 0; c < clip->channels; ++c)
            {
                const float* source = buffer.getReadPointer (c);
                if (asFloat)
                {
                    std::copy (source, source + n, clip->pcmFloat.begin() + (std::ptrdiff_t) pos);
                }
                else
                {
                    auto* target = clip->pcm16.data() + (size_t) pos * (size_t) clip->channels + (size_t) c;
                    for (int i = 0; i < n; ++i)
                        target[(size_t) i * (size_t) clip->channels] =
                            (std::int16_t) juce::roundToInt (juce::jlimit (-1.0f, 1.0f, source[i]) * 32767.0f);
                }
            }
        }
        return clip;
    }
}

Library::Library (const juce::File& folder) : rootFolder (folder)
{
    for (const char* sub : { "songs", "setlists", "tones", "boards", ".divague" })
        rootFolder.getChildFile (sub).createDirectory();
}

juce::File Library::defaultRoot()
{
   #if JUCE_IOS || JUCE_ANDROID
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
   #else
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Divague");
   #endif
}

bool Library::writeText (const juce::File& file, const std::string& text)
{
    // Leave an identical file alone so that sync does not see an edit that never happened.
    if (file.existsAsFile() && file.loadFileAsString().toStdString() == text)
        return true;
    file.getParentDirectory().createDirectory();
    return file.replaceWithText (juce::String::fromUTF8 (text.data(), (int) text.size()), false, false, "\n");
}

juce::int64 Library::fingerprint() const
{
    // Names, sizes and modification times of everything but the audio.
    juce::int64 sum = 0;
    for (const char* top : { "songs", "setlists", "tones", "boards" })
        for (const auto& entry : juce::RangedDirectoryIterator (rootFolder.getChildFile (top), true, "*.json", juce::File::findFiles))
        {
            const auto file = entry.getFile();
            sum = sum * 31 + file.getFullPathName().hashCode64() + file.getSize() * 7 + file.getLastModificationTime().toMilliseconds();
        }
    return sum;
}

bool Library::changedOutside() const
{
    return fingerprint() != known;
}

void Library::scan()
{
    allSongs.clear();
    allSetlists.clear();
    allTones.clear();
    allBoards.clear();

    for (const auto& folder : rootFolder.getChildFile ("songs").findChildFiles (juce::File::findDirectories, false))
    {
        divague::Song song;
        if (divague::parseSong (readText (folder.getChildFile ("song.json")), song)
            && song.id == folder.getFileName().toStdString())
            allSongs.push_back (std::move (song));
    }
    std::sort (allSongs.begin(), allSongs.end(),
               [] (const divague::Song& a, const divague::Song& b) { return juce::String (a.title).compareIgnoreCase (juce::String (b.title)) < 0; });

    for (const auto& file : rootFolder.getChildFile ("setlists").findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        divague::Setlist setlist;
        if (divague::parseSetlist (readText (file), setlist) && setlist.id == file.getFileNameWithoutExtension().toStdString())
            allSetlists.push_back (std::move (setlist));
    }
    std::sort (allSetlists.begin(), allSetlists.end(),
               [] (const divague::Setlist& a, const divague::Setlist& b) { return juce::String (a.name).compareIgnoreCase (juce::String (b.name)) < 0; });

    for (const auto& file : rootFolder.getChildFile ("tones").findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        divague::Tone tone;
        if (divague::parseTone (readText (file), tone) && tone.id == file.getFileNameWithoutExtension().toStdString())
            allTones.push_back (std::move (tone));
    }
    std::sort (allTones.begin(), allTones.end(),
               [] (const divague::Tone& a, const divague::Tone& b) { return juce::String (a.name).compareIgnoreCase (juce::String (b.name)) < 0; });

    for (const auto& file : rootFolder.getChildFile ("boards").findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        divague::Pedalboard board;
        if (divague::parsePedalboard (readText (file), board) && board.id == file.getFileNameWithoutExtension().toStdString())
            allBoards.push_back (std::move (board));
    }
    std::sort (allBoards.begin(), allBoards.end(),
               [] (const divague::Pedalboard& a, const divague::Pedalboard& b) { return juce::String (a.name).compareIgnoreCase (juce::String (b.name)) < 0; });
    remember();
}

// --- songs ---------------------------------------------------------------------

const divague::Song* Library::findSong (const std::string& id) const noexcept
{
    for (const auto& song : allSongs)
        if (song.id == id)
            return &song;
    return nullptr;
}

juce::File Library::songFolder (const std::string& id) const
{
    return rootFolder.getChildFile ("songs").getChildFile (juce::String (id));
}

divague::SongUserData Library::loadUserData (const std::string& songId) const
{
    divague::SongUserData data;
    divague::parseSongUserData (readText (songFolder (songId).getChildFile ("user.json")), data);
    return data;
}

bool Library::saveUserData (const std::string& songId, const divague::SongUserData& data)
{
    if (findSong (songId) == nullptr)
        return false;
    const bool written = writeText (songFolder (songId).getChildFile ("user.json"), divague::toJson (data));
    remember();
    return written;
}

bool Library::deleteSong (const std::string& id)
{
    if (id.empty() || findSong (id) == nullptr)
        return false;

    if (! songFolder (id).deleteRecursively())
        return false;

    for (auto setlist : allSetlists)
    {
        const auto before = setlist.songs.size();
        setlist.songs.erase (std::remove (setlist.songs.begin(), setlist.songs.end(), id), setlist.songs.end());
        if (setlist.songs.size() != before)
            saveSetlist (setlist);
    }
    scan();
    return true;
}

// --- setlists --------------------------------------------------------------------

const divague::Setlist* Library::findSetlist (const std::string& id) const noexcept
{
    for (const auto& setlist : allSetlists)
        if (setlist.id == id)
            return &setlist;
    return nullptr;
}

bool Library::saveSetlist (const divague::Setlist& setlist)
{
    if (setlist.id.empty())
        return false;
    if (! writeText (rootFolder.getChildFile ("setlists").getChildFile (juce::String (setlist.id) + ".json"), divague::toJson (setlist)))
        return false;
    remember();

    for (auto& existing : allSetlists)
        if (existing.id == setlist.id)
        {
            existing = setlist;
            return true;
        }
    allSetlists.push_back (setlist);
    return true;
}

std::string Library::createSetlist (const std::string& name)
{
    divague::Setlist setlist;
    setlist.name = name.empty() ? "New setlist" : name;
    setlist.id = divague::uniqueSlug (setlist.name, idsOf (allSetlists));
    return saveSetlist (setlist) ? setlist.id : std::string();
}

std::string Library::duplicateSetlist (const std::string& id)
{
    const auto* original = findSetlist (id);
    if (original == nullptr)
        return {};
    divague::Setlist copy = *original;
    copy.name += " copy";
    copy.id = divague::uniqueSlug (copy.name, idsOf (allSetlists));
    return saveSetlist (copy) ? copy.id : std::string();
}

bool Library::deleteSetlist (const std::string& id)
{
    if (findSetlist (id) == nullptr)
        return false;
    rootFolder.getChildFile ("setlists").getChildFile (juce::String (id) + ".json").deleteFile();
    remember();
    allSetlists.erase (std::remove_if (allSetlists.begin(), allSetlists.end(),
                                       [&id] (const divague::Setlist& s) { return s.id == id; }), allSetlists.end());
    return true;
}

// --- tones -------------------------------------------------------------------------

const divague::Tone* Library::findTone (const std::string& id) const noexcept
{
    for (const auto& tone : allTones)
        if (tone.id == id)
            return &tone;
    return nullptr;
}

bool Library::saveTone (const divague::Tone& tone, bool writeToDisk)
{
    if (tone.id.empty())
        return false;
    if (writeToDisk
        && ! writeText (rootFolder.getChildFile ("tones").getChildFile (juce::String (tone.id) + ".json"), divague::toJson (tone)))
        return false;
    if (writeToDisk)
        remember();

    for (auto& existing : allTones)
        if (existing.id == tone.id)
        {
            existing = tone;
            return true;
        }
    allTones.push_back (tone);
    return true;
}

std::string Library::createTone (const std::string& name, const std::string& ampId)
{
    divague::Tone tone = divague::defaultTone (ampId);
    if (! name.empty())
        tone.name = name;
    tone.id = divague::uniqueSlug (tone.name, idsOf (allTones));
    return saveTone (tone) ? tone.id : std::string();
}

std::string Library::createToneFrom (const divague::Tone& source, const std::string& name)
{
    divague::Tone tone = source;
    tone.name = name.empty() ? source.name : name;
    tone.id = divague::uniqueSlug (tone.name, idsOf (allTones));
    return saveTone (tone) ? tone.id : std::string();
}

std::string Library::duplicateTone (const std::string& id)
{
    const auto* original = findTone (id);
    if (original == nullptr)
        return {};
    divague::Tone copy = *original;
    copy.name += " copy";
    copy.id = divague::uniqueSlug (copy.name, idsOf (allTones));
    return saveTone (copy) ? copy.id : std::string();
}

bool Library::deleteTone (const std::string& id)
{
    if (findTone (id) == nullptr)
        return false;
    rootFolder.getChildFile ("tones").getChildFile (juce::String (id) + ".json").deleteFile();
    remember();
    allTones.erase (std::remove_if (allTones.begin(), allTones.end(),
                                    [&id] (const divague::Tone& t) { return t.id == id; }), allTones.end());
    return true;
}

// --- pedalboards ------------------------------------------------------------------------

const divague::Pedalboard* Library::findBoard (const std::string& id) const noexcept
{
    for (const auto& board : allBoards)
        if (board.id == id)
            return &board;
    return nullptr;
}

bool Library::saveBoard (const divague::Pedalboard& board)
{
    if (board.id.empty())
        return false;
    if (! writeText (rootFolder.getChildFile ("boards").getChildFile (juce::String (board.id) + ".json"), divague::toJson (board)))
        return false;
    remember();

    for (auto& existing : allBoards)
        if (existing.id == board.id)
        {
            existing = board;
            return true;
        }
    allBoards.push_back (board);
    return true;
}

std::string Library::createBoard (const std::string& name, const std::vector<divague::SlotAssignment>& slots)
{
    divague::Pedalboard board;
    board.name = name.empty() ? "New board" : name;
    board.id = divague::uniqueSlug (board.name, idsOf (allBoards));
    board.slots = slots;
    if ((int) board.slots.size() > divague::maxSongSlots)
        board.slots.resize ((size_t) divague::maxSongSlots);
    return saveBoard (board) ? board.id : std::string();
}

bool Library::deleteBoard (const std::string& id)
{
    if (findBoard (id) == nullptr)
        return false;
    rootFolder.getChildFile ("boards").getChildFile (juce::String (id) + ".json").deleteFile();
    remember();
    allBoards.erase (std::remove_if (allBoards.begin(), allBoards.end(),
                                     [&id] (const divague::Pedalboard& b) { return b.id == id; }), allBoards.end());
    return true;
}

void Library::installPresets()
{
    // What this library was last given is noted beside it, not in it: every
    // device installs for itself, and they all write the same files.
    const auto marker = rootFolder.getChildFile (".divague").getChildFile ("presets.json");
    const int given = (int) juce::JSON::parse (marker)["version"];
    if (given >= divague::presetVersion)
        return;

    for (const auto& tone : divague::presetTones())
        if (divague::presetIntroducedIn (tone.id) > given && findTone (tone.id) == nullptr)
            saveTone (tone);
    for (const auto& board : divague::presetBoards())
        if (divague::presetIntroducedIn (board.id) > given && findBoard (board.id) == nullptr)
            saveBoard (board);

    std::sort (allTones.begin(), allTones.end(),
               [] (const divague::Tone& a, const divague::Tone& b) { return juce::String (a.name).compareIgnoreCase (juce::String (b.name)) < 0; });
    std::sort (allBoards.begin(), allBoards.end(),
               [] (const divague::Pedalboard& a, const divague::Pedalboard& b) { return juce::String (a.name).compareIgnoreCase (juce::String (b.name)) < 0; });

    auto note = std::make_unique<juce::DynamicObject>();
    note->setProperty ("version", divague::presetVersion);
    marker.getParentDirectory().createDirectory();
    marker.replaceWithText (juce::JSON::toString (juce::var (note.release())));
}

// --- audio ---------------------------------------------------------------------------

std::shared_ptr<const divague::StemSet> Library::loadStems (const divague::Song& song) const
{
    auto set = std::make_shared<divague::StemSet>();
    set->bpm = song.bpm;
    set->audioOffsetSeconds = song.audioOffsetSeconds;
    for (const auto& stem : song.stems)
        set->clips.push_back (decode (songFolder (song.id).getChildFile (juce::String (stem.file)), false));
    return set;
}

juce::File Library::takeFile (const std::string& songId) const
{
    return songFolder (songId).getChildFile ("takes").getChildFile ("guitar.flac");
}

bool Library::hasTake (const std::string& songId) const
{
    return ! songId.empty() && takeFile (songId).existsAsFile();
}

std::shared_ptr<divague::AudioClip> Library::loadTake (const std::string& songId) const
{
    return hasTake (songId) ? decode (takeFile (songId), true) : nullptr;
}

bool Library::saveTake (const std::string& songId, const divague::AudioClip& take) const
{
    if (songId.empty() || ! take.isFloat() || take.pcmFloat.empty())
        return false;

    const auto target = takeFile (songId);
    target.getParentDirectory().createDirectory();
    const auto temp = target.getSiblingFile (".guitar.flac.part");
    temp.deleteFile();

    {
        std::unique_ptr<juce::OutputStream> stream (temp.createOutputStream());
        if (stream == nullptr)
            return false;

        juce::FlacAudioFormat flac;
        const auto options = juce::AudioFormatWriterOptions().withSampleRate (take.sampleRate).withNumChannels (1).withBitsPerSample (24);
        auto writer = flac.createWriterFor (stream, options);
        if (writer == nullptr)
            return false;

        const float* channel = take.pcmFloat.data();
        if (! writer->writeFromFloatArrays (&channel, 1, (int) take.pcmFloat.size()))
            return false;
    }

    return temp.moveFileTo (target);
}

bool Library::deleteTake (const std::string& songId) const
{
    return hasTake (songId) && takeFile (songId).deleteFile();
}

// --- sync storage ----------------------------------------------------------------------

DiskSyncStorage::DiskSyncStorage (const juce::File& libraryRoot, const juce::String& deviceName)
    : root (libraryRoot), device (deviceName)
{
}

juce::File DiskSyncStorage::fileFor (const std::string& path) const
{
    return root.getChildFile (juce::String::fromUTF8 (path.data(), (int) path.size()));
}

bool DiskSyncStorage::index (divague::SyncIndex& out)
{
    const juce::ScopedLock sl (lock);
    out.device = device.toStdString();
    out.library = root.getFullPathName().toStdString();
    out.files.clear();

    // Cache: path -> size, modified, hash.
    const auto cacheFile = root.getChildFile (".divague").getChildFile ("hashes.json");
    auto cached = juce::JSON::parse (cacheFile);
    auto* known = cached.getDynamicObject();
    auto fresh = std::make_unique<juce::DynamicObject>();

    for (const char* top : { "songs", "setlists", "tones", "boards" })
    {
        for (const auto& entry : juce::RangedDirectoryIterator (root.getChildFile (top), true, "*", juce::File::findFiles))
        {
            const auto file = entry.getFile();
            const auto path = file.getRelativePathFrom (root).replaceCharacter ('\\', '/').toStdString();
            if (! divague::isSyncPath (path))
                continue;

            divague::SyncFile item;
            item.path = path;
            item.size = (std::uint64_t) file.getSize();
            item.modified = file.getLastModificationTime().toMilliseconds();

            const juce::String key (juce::String::fromUTF8 (path.data(), (int) path.size()));
            if (known != nullptr && known->hasProperty (key))
            {
                const auto& record = known->getProperty (key);
                if ((juce::int64) record["size"] == (juce::int64) item.size && (juce::int64) record["modified"] == item.modified)
                    item.hash = record["hash"].toString().toStdString();
            }

            if (item.hash.empty())
            {
                juce::FileInputStream stream (file);
                if (! stream.openedOk())
                    continue;
                divague::ContentHash hash;
                juce::HeapBlock<char> buffer (1 << 16);
                for (;;)
                {
                    const int n = stream.read (buffer, 1 << 16);
                    if (n <= 0)
                        break;
                    hash.add (buffer, (size_t) n);
                }
                item.hash = hash.hex();
            }

            auto record = std::make_unique<juce::DynamicObject>();
            record->setProperty ("size", (juce::int64) item.size);
            record->setProperty ("modified", (juce::int64) item.modified);
            record->setProperty ("hash", juce::String (item.hash));
            fresh->setProperty (key, juce::var (record.release()));

            out.files.push_back (std::move (item));
        }
    }

    cacheFile.getParentDirectory().createDirectory();
    cacheFile.replaceWithText (juce::JSON::toString (juce::var (fresh.release()), true));
    return true;
}

bool DiskSyncStorage::read (const std::string& path, std::string& data, std::int64_t& modified)
{
    if (! divague::isSyncPath (path))
        return false;
    const auto file = fileFor (path);
    juce::MemoryBlock block;
    if (! file.existsAsFile() || ! file.loadFileAsData (block))
        return false;
    data.assign (static_cast<const char*> (block.getData()), block.getSize());
    modified = file.getLastModificationTime().toMilliseconds();
    return true;
}

bool DiskSyncStorage::write (const std::string& path, const std::string& data, std::int64_t modified)
{
    if (! divague::isSyncPath (path))
        return false;
    const auto file = fileFor (path);
    file.getParentDirectory().createDirectory();

    // Write beside the target and swap, so a dropped connection never leaves half a file.
    const auto temp = file.getSiblingFile ("." + file.getFileName() + ".part");
    if (! temp.replaceWithData (data.data(), data.size()))
        return false;
    if (! temp.moveFileTo (file))
    {
        temp.deleteFile();
        return false;
    }
    if (modified > 0)
        file.setLastModificationTime (juce::Time (modified));
    return true;
}

bool DiskSyncStorage::remove (const std::string& path)
{
    if (! divague::isSyncPath (path))
        return false;
    const auto file = fileFor (path);
    if (! file.existsAsFile())
        return false;

    // Sync never destroys anything outright: deleted files wait in the trash.
    const auto trash = root.getChildFile (".divague").getChildFile ("trash")
                           .getChildFile (juce::Time::getCurrentTime().formatted ("%Y-%m-%d"))
                           .getChildFile (juce::String::fromUTF8 (path.data(), (int) path.size()));
    trash.getParentDirectory().createDirectory();
    trash.deleteFile();
    if (! file.moveFileTo (trash))
        return file.deleteFile();

    // Tidy away a song folder that has become empty. Hidden leftovers such as
    // the Finder's .DS_Store do not count as content.
    auto parent = file.getParentDirectory();
    while (parent != root && parent.isAChildOf (root) && parent.getParentDirectory() != root
           && parent.getNumberOfChildFiles (juce::File::findFilesAndDirectories | juce::File::ignoreHiddenFiles) == 0)
    {
        parent.deleteRecursively();
        parent = parent.getParentDirectory();
    }
    return true;
}

void DiskSyncStorage::keepConflict (const std::string& path, const std::string& data)
{
    if (! divague::isSyncPath (path))
        return;
    const auto target = root.getChildFile (".divague").getChildFile ("conflicts")
                            .getChildFile (juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H.%M.%S"))
                            .getChildFile (juce::String::fromUTF8 (path.data(), (int) path.size()));
    target.getParentDirectory().createDirectory();
    target.replaceWithData (data.data(), data.size());
}
