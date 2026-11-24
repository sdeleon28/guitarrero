#include "Library.h"

#include "guitarrero/Presets.h"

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
    std::shared_ptr<guitarrero::AudioClip> decode (const juce::File& file, bool asFloat)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (formats().createReaderFor (file));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels == 0)
            return nullptr;

        auto clip = std::make_shared<guitarrero::AudioClip>();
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
    for (const char* sub : { "songs", "setlists", "tones", "boards", ".guitarrero" })
        rootFolder.getChildFile (sub).createDirectory();
}

juce::File Library::defaultRoot()
{
   #if JUCE_IOS || JUCE_ANDROID
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
   #else
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Guitarrero");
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
        guitarrero::Song song;
        if (guitarrero::parseSong (readText (folder.getChildFile ("song.json")), song)
            && song.id == folder.getFileName().toStdString())
            allSongs.push_back (std::move (song));
    }
    std::sort (allSongs.begin(), allSongs.end(),
               [] (const guitarrero::Song& a, const guitarrero::Song& b) { return juce::String (a.title).compareIgnoreCase (juce::String (b.title)) < 0; });

    for (const auto& file : rootFolder.getChildFile ("setlists").findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        guitarrero::Setlist setlist;
        if (guitarrero::parseSetlist (readText (file), setlist) && setlist.id == file.getFileNameWithoutExtension().toStdString())
            allSetlists.push_back (std::move (setlist));
    }
    std::sort (allSetlists.begin(), allSetlists.end(),
               [] (const guitarrero::Setlist& a, const guitarrero::Setlist& b) { return juce::String (a.name).compareIgnoreCase (juce::String (b.name)) < 0; });

    for (const auto& file : rootFolder.getChildFile ("tones").findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        guitarrero::Tone tone;
        if (guitarrero::parseTone (readText (file), tone) && tone.id == file.getFileNameWithoutExtension().toStdString())
            allTones.push_back (std::move (tone));
    }
    std::sort (allTones.begin(), allTones.end(),
               [] (const guitarrero::Tone& a, const guitarrero::Tone& b) { return juce::String (a.name).compareIgnoreCase (juce::String (b.name)) < 0; });

    for (const auto& file : rootFolder.getChildFile ("boards").findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        guitarrero::Pedalboard board;
        if (guitarrero::parsePedalboard (readText (file), board) && board.id == file.getFileNameWithoutExtension().toStdString())
            allBoards.push_back (std::move (board));
    }
    std::sort (allBoards.begin(), allBoards.end(),
               [] (const guitarrero::Pedalboard& a, const guitarrero::Pedalboard& b) { return juce::String (a.name).compareIgnoreCase (juce::String (b.name)) < 0; });
    remember();
}

// --- songs ---------------------------------------------------------------------

const guitarrero::Song* Library::findSong (const std::string& id) const noexcept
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

guitarrero::SongUserData Library::loadUserData (const std::string& songId) const
{
    guitarrero::SongUserData data;
    guitarrero::parseSongUserData (readText (songFolder (songId).getChildFile ("user.json")), data);
    return data;
}

bool Library::saveUserData (const std::string& songId, const guitarrero::SongUserData& data)
{
    if (findSong (songId) == nullptr)
        return false;
    const bool written = writeText (songFolder (songId).getChildFile ("user.json"), guitarrero::toJson (data));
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

const guitarrero::Setlist* Library::findSetlist (const std::string& id) const noexcept
{
    for (const auto& setlist : allSetlists)
        if (setlist.id == id)
            return &setlist;
    return nullptr;
}

bool Library::saveSetlist (const guitarrero::Setlist& setlist)
{
    if (setlist.id.empty())
        return false;
    if (! writeText (rootFolder.getChildFile ("setlists").getChildFile (juce::String (setlist.id) + ".json"), guitarrero::toJson (setlist)))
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
    guitarrero::Setlist setlist;
    setlist.name = name.empty() ? "New setlist" : name;
    setlist.id = guitarrero::uniqueSlug (setlist.name, idsOf (allSetlists));
    return saveSetlist (setlist) ? setlist.id : std::string();
}

std::string Library::duplicateSetlist (const std::string& id)
{
    const auto* original = findSetlist (id);
    if (original == nullptr)
        return {};
    guitarrero::Setlist copy = *original;
    copy.name += " copy";
    copy.id = guitarrero::uniqueSlug (copy.name, idsOf (allSetlists));
    return saveSetlist (copy) ? copy.id : std::string();
}

bool Library::deleteSetlist (const std::string& id)
{
    if (findSetlist (id) == nullptr)
        return false;
    rootFolder.getChildFile ("setlists").getChildFile (juce::String (id) + ".json").deleteFile();
    remember();
    allSetlists.erase (std::remove_if (allSetlists.begin(), allSetlists.end(),
                                       [&id] (const guitarrero::Setlist& s) { return s.id == id; }), allSetlists.end());
    return true;
}

// --- tones -------------------------------------------------------------------------

const guitarrero::Tone* Library::findTone (const std::string& id) const noexcept
{
    for (const auto& tone : allTones)
        if (tone.id == id)
            return &tone;
    return nullptr;
}

bool Library::saveTone (const guitarrero::Tone& tone, bool writeToDisk)
{
    if (tone.id.empty())
        return false;
    if (writeToDisk
        && ! writeText (rootFolder.getChildFile ("tones").getChildFile (juce::String (tone.id) + ".json"), guitarrero::toJson (tone)))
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
    guitarrero::Tone tone = guitarrero::defaultTone (ampId);
    if (! name.empty())
        tone.name = name;
    tone.id = guitarrero::uniqueSlug (tone.name, idsOf (allTones));
    return saveTone (tone) ? tone.id : std::string();
}

std::string Library::createToneFrom (const guitarrero::Tone& source, const std::string& name)
{
    guitarrero::Tone tone = source;
    tone.name = name.empty() ? source.name : name;
    tone.id = guitarrero::uniqueSlug (tone.name, idsOf (allTones));
    return saveTone (tone) ? tone.id : std::string();
}

std::string Library::duplicateTone (const std::string& id)
{
    const auto* original = findTone (id);
    if (original == nullptr)
        return {};
    guitarrero::Tone copy = *original;
    copy.name += " copy";
    copy.id = guitarrero::uniqueSlug (copy.name, idsOf (allTones));
    return saveTone (copy) ? copy.id : std::string();
}

bool Library::deleteTone (const std::string& id)
{
    if (findTone (id) == nullptr)
        return false;
    rootFolder.getChildFile ("tones").getChildFile (juce::String (id) + ".json").deleteFile();
    remember();
    allTones.erase (std::remove_if (allTones.begin(), allTones.end(),
                                    [&id] (const guitarrero::Tone& t) { return t.id == id; }), allTones.end());
    return true;
}

// --- pedalboards ------------------------------------------------------------------------

const guitarrero::Pedalboard* Library::findBoard (const std::string& id) const noexcept
{
    for (const auto& board : allBoards)
        if (board.id == id)
            return &board;
    return nullptr;
}

bool Library::saveBoard (const guitarrero::Pedalboard& board)
{
    if (board.id.empty())
        return false;
    if (! writeText (rootFolder.getChildFile ("boards").getChildFile (juce::String (board.id) + ".json"), guitarrero::toJson (board)))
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

std::string Library::createBoard (const std::string& name, const std::vector<guitarrero::SlotAssignment>& slots)
{
    guitarrero::Pedalboard board;
    board.name = name.empty() ? "New board" : name;
    board.id = guitarrero::uniqueSlug (board.name, idsOf (allBoards));
    board.slots = slots;
    if ((int) board.slots.size() > guitarrero::maxSongSlots)
        board.slots.resize ((size_t) guitarrero::maxSongSlots);
    return saveBoard (board) ? board.id : std::string();
}

bool Library::deleteBoard (const std::string& id)
{
    if (findBoard (id) == nullptr)
        return false;
    rootFolder.getChildFile ("boards").getChildFile (juce::String (id) + ".json").deleteFile();
    remember();
    allBoards.erase (std::remove_if (allBoards.begin(), allBoards.end(),
                                     [&id] (const guitarrero::Pedalboard& b) { return b.id == id; }), allBoards.end());
    return true;
}

void Library::installPresets()
{
    // What this library was last given is noted beside it, not in it: every
    // device installs for itself, and they all write the same files.
    const auto marker = rootFolder.getChildFile (".guitarrero").getChildFile ("presets.json");
    const int given = (int) juce::JSON::parse (marker)["version"];
    if (given >= guitarrero::presetVersion)
        return;

    for (const auto& tone : guitarrero::presetTones())
        if (guitarrero::presetIntroducedIn (tone.id) > given && findTone (tone.id) == nullptr)
            saveTone (tone);
    for (const auto& board : guitarrero::presetBoards())
        if (guitarrero::presetIntroducedIn (board.id) > given && findBoard (board.id) == nullptr)
            saveBoard (board);

    std::sort (allTones.begin(), allTones.end(),
               [] (const guitarrero::Tone& a, const guitarrero::Tone& b) { return juce::String (a.name).compareIgnoreCase (juce::String (b.name)) < 0; });
    std::sort (allBoards.begin(), allBoards.end(),
               [] (const guitarrero::Pedalboard& a, const guitarrero::Pedalboard& b) { return juce::String (a.name).compareIgnoreCase (juce::String (b.name)) < 0; });

    auto note = std::make_unique<juce::DynamicObject>();
    note->setProperty ("version", guitarrero::presetVersion);
    marker.getParentDirectory().createDirectory();
    marker.replaceWithText (juce::JSON::toString (juce::var (note.release())));
}

// --- audio ---------------------------------------------------------------------------

std::shared_ptr<const guitarrero::StemSet> Library::loadStems (const guitarrero::Song& song) const
{
    auto set = std::make_shared<guitarrero::StemSet>();
    set->bpm = song.bpm;
    set->audioOffsetSeconds = song.audioOffsetSeconds;
    for (const auto& stem : song.stems)
        set->clips.push_back (decode (songFolder (song.id).getChildFile (juce::String (stem.file)), false));
    return set;
}

juce::File Library::takesFolder (const std::string& songId) const
{
    return songFolder (songId).getChildFile ("takes");
}

juce::File Library::takeFile (const std::string& songId) const
{
    return takesFolder (songId).getChildFile ("guitar.flac");
}

bool Library::hasTake (const std::string& songId) const
{
    return ! songId.empty() && takeFile (songId).existsAsFile();
}

std::shared_ptr<guitarrero::AudioClip> Library::loadTake (const std::string& songId) const
{
    return hasTake (songId) ? decode (takeFile (songId), true) : nullptr;
}

bool Library::saveTake (const std::string& songId, const guitarrero::AudioClip& take) const
{
    return ! songId.empty() && writeFlac (takeFile (songId), take);
}

bool Library::writeFlac (const juce::File& target, const guitarrero::AudioClip& take)
{
    if (! take.isFloat() || take.pcmFloat.empty() || take.channels != 1)
        return false;

    target.getParentDirectory().createDirectory();
    const auto temp = target.getSiblingFile ("." + target.getFileName() + ".part");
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

namespace
{
    /// A take's file name as the groups keep it: a plain name, never a path out of the folder.
    bool isTakeName (const std::string& file)
    {
        return ! file.empty() && file.find_first_of ("/\\") == std::string::npos && file[0] != '.' && juce::String (file).endsWith (".flac");
    }
}

guitarrero::SongTakes Library::loadTakeGroups (const std::string& songId) const
{
    guitarrero::SongTakes takes;
    if (songId.empty())
        return takes;
    const auto file = takesFolder (songId).getChildFile ("takes.json");
    if (file.existsAsFile())
        guitarrero::parseSongTakes (file.loadFileAsString().toStdString(), takes);

    // Takes whose files are not (or not safely) named as takes are left out.
    for (auto& group : takes.groups)
        for (const auto& name : group.takes)
            if (! isTakeName (name))
                group.takes.clear();
    takes.groups.erase (std::remove_if (takes.groups.begin(), takes.groups.end(), [] (const auto& g) { return g.takes.empty(); }),
                        takes.groups.end());
    return takes;
}

bool Library::saveTakeGroups (const std::string& songId, const guitarrero::SongTakes& takes)
{
    if (songId.empty())
        return false;
    const auto file = takesFolder (songId).getChildFile ("takes.json");
    const bool written = takes.groups.empty() ? (! file.existsAsFile() || file.deleteFile())
                                              : writeText (file, guitarrero::toJson (takes));
    remember();
    return written;
}

std::shared_ptr<guitarrero::AudioClip> Library::loadTakeClip (const std::string& songId, const std::string& file) const
{
    const auto source = takesFolder (songId).getChildFile (juce::String (file));
    return ! songId.empty() && isTakeName (file) && source.existsAsFile() ? decode (source, true) : nullptr;
}

bool Library::saveTakeClip (const std::string& songId, const std::string& file, const guitarrero::AudioClip& clip) const
{
    return ! songId.empty() && isTakeName (file) && writeFlac (takesFolder (songId).getChildFile (juce::String (file)), clip);
}

bool Library::deleteTakeClip (const std::string& songId, const std::string& file) const
{
    const auto target = takesFolder (songId).getChildFile (juce::String (file));
    return ! songId.empty() && isTakeName (file) && target.existsAsFile() && target.deleteFile();
}

std::vector<std::string> Library::takeClipFiles (const std::string& songId) const
{
    std::vector<std::string> files;
    if (songId.empty())
        return files;
    for (const auto& file : takesFolder (songId).findChildFiles (juce::File::findFiles, false, "*.flac"))
        if (file != takeFile (songId) && isTakeName (file.getFileName().toStdString()))
            files.push_back (file.getFileName().toStdString());
    return files;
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

bool DiskSyncStorage::index (guitarrero::SyncIndex& out)
{
    const juce::ScopedLock sl (lock);
    out.device = device.toStdString();
    out.library = root.getFullPathName().toStdString();
    out.files.clear();

    // Cache: path -> size, modified, hash.
    const auto cacheFile = root.getChildFile (".guitarrero").getChildFile ("hashes.json");
    auto cached = juce::JSON::parse (cacheFile);
    auto* known = cached.getDynamicObject();
    auto fresh = std::make_unique<juce::DynamicObject>();

    for (const char* top : { "songs", "setlists", "tones", "boards" })
    {
        for (const auto& entry : juce::RangedDirectoryIterator (root.getChildFile (top), true, "*", juce::File::findFiles))
        {
            const auto file = entry.getFile();
            const auto path = file.getRelativePathFrom (root).replaceCharacter ('\\', '/').toStdString();
            if (! guitarrero::isSyncPath (path))
                continue;

            guitarrero::SyncFile item;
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
                guitarrero::ContentHash hash;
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
    if (! guitarrero::isSyncPath (path))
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
    if (! guitarrero::isSyncPath (path))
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
    if (! guitarrero::isSyncPath (path))
        return false;
    const auto file = fileFor (path);
    if (! file.existsAsFile())
        return false;

    // Sync never destroys anything outright: deleted files wait in the trash.
    const auto trash = root.getChildFile (".guitarrero").getChildFile ("trash")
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
    if (! guitarrero::isSyncPath (path))
        return;
    const auto target = root.getChildFile (".guitarrero").getChildFile ("conflicts")
                            .getChildFile (juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H.%M.%S"))
                            .getChildFile (juce::String::fromUTF8 (path.data(), (int) path.size()));
    target.getParentDirectory().createDirectory();
    target.replaceWithData (data.data(), data.size());
}
