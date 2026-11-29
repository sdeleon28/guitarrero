#include "SongStore.h"

#include "guitarrero/ToneRack.h"

SongStore::SongStore (Library& libraryToUse, juce::PropertiesFile* settingsFile)
    : lib (libraryToUse), props (settingsFile)
{
}

SongStore::~SongStore()
{
    for (int waited = 0; files.getNumJobs() > 0 && waited < 20000; waited += 10)
        juce::Thread::sleep (10);
    files.removeAllJobs (true, 5000);
    masterReference.clear();
}

guitarrero::SongEdits SongStore::open (const guitarrero::Song* song) const
{
    guitarrero::SongEdits edits;
    if (song == nullptr)
    {
        edits.data = freePlayData();
        return edits;
    }

    edits.data = lib.loadUserData (song->id);

    // A song that has never been set up starts with the player's usual tones.
    if (edits.data.slots.empty())
        edits.data.slots = freePlayData().slots;
    edits.takes = lib.loadTakeGroups (song->id);
    for (const auto& file : lib.takeClipFiles (song->id))
        edits.knownClips.insert (file);       // takes a save could not delete then go with the next one
    edits.takeAvailable = lib.hasTake (song->id);
    return edits;
}

guitarrero::SongUserData SongStore::freePlayData() const
{
    guitarrero::SongUserData data;
    if (props != nullptr)
        guitarrero::parseSongUserData (props->getValue ("freePlay").toStdString(), data);

    if (data.slots.empty())
    {
        if (const auto* board = lib.findBoard ("metalcore-board"))
            data.slots = board->slots;
        else
            for (int i = 0; i < guitarrero::ToneRack::numSlots && i < (int) lib.tones().size(); ++i)
                data.slots.push_back ({ lib.tones()[(size_t) i].id, 1.0f });
    }
    return data;
}

// --- songs switched away from ------------------------------------------------------------

void SongStore::park (const std::string& songId, guitarrero::SongEdits edits)
{
    if (edits.isWorthKeeping())
        parked[songId] = std::move (edits);
}

std::optional<guitarrero::SongEdits> SongStore::unpark (const std::string& songId)
{
    const auto found = parked.find (songId);
    if (found == parked.end())
        return std::nullopt;
    auto edits = std::move (found->second);
    parked.erase (found);

    if (! edits.dataDirty && ! songId.empty())
        edits.data = lib.loadUserData (songId);
    return edits;
}

const guitarrero::SongUserData* SongStore::parkedData (const std::string& songId) const
{
    const auto found = parked.find (songId);
    return found != parked.end() ? &found->second.data : nullptr;
}

bool SongStore::anyParkedUnsaved() const
{
    for (const auto& [id, edits] : parked)
        if (edits.dirty())
            return true;
    return false;
}

// --- writing -------------------------------------------------------------------------------

void SongStore::write (const std::string& songId, guitarrero::SongEdits& edits)
{
    if (edits.dataDirty)
    {
        if (! songId.empty())
            lib.saveUserData (songId, edits.data);
        else if (props != nullptr)
            props->setValue ("freePlay", juce::String (guitarrero::toJson (edits.data)));
    }
    edits.dataDirty = false;
    if (songId.empty())
        return;

    if (edits.takeDirty)
    {
        if (edits.take != nullptr)
            saveTake (songId, edits.take);
        else if (! edits.takeAvailable)
        {
            Library* library = &lib;
            files.addJob ([songId, library] { library->deleteTake (songId); });
        }
        edits.takeDirty = false;
    }

    if (edits.takesDirty)
    {
        lib.saveTakeGroups (songId, edits.takes);
        edits.takesDirty = false;
    }

    // The takes no group has any more, and no step can bring back, go: after the files
    // waiting to be written, as the file work is done in turn.
    const auto gone = edits.clipsNoLongerWanted();
    if (gone.empty())
        return;
    edits.forgetClips (gone);
    Library* library = &lib;
    files.addJob ([gone, songId, library]
    {
        for (const auto& file : gone)
            library->deleteTakeClip (songId, file);
    });
}

void SongStore::writeParked()
{
    for (auto& [id, edits] : parked)
        write (id, edits);
}

void SongStore::saveTake (const std::string& songId, std::shared_ptr<guitarrero::AudioClip> take)
{
    Library* library = &lib;
    files.addJob ([take, songId, library]
    {
        // The audio thread may still be finishing the block it was writing.
        juce::Thread::sleep (100);
        const guitarrero::AudioClip copy = *take;
        library->saveTake (songId, copy);
    });
}

void SongStore::saveClips (const std::string& songId, const guitarrero::TakeRecorder::NewClips& clips)
{
    Library* library = &lib;
    files.addJob ([clips, songId, library]
    {
        for (const auto& [file, clip] : clips)
            library->saveTakeClip (songId, file, *clip);
    });
}

// --- reading ---------------------------------------------------------------------------------

void SongStore::load (const guitarrero::Song& song, Wanted wanted, std::function<void (Loaded)> done)
{
    Library* library = &lib;
    juce::WeakReference<SongStore> weak (this);

    files.addJob ([weak, library, song, wanted = std::move (wanted), done = std::move (done)]
    {
        auto loaded = std::make_shared<Loaded>();
        if (wanted.stems)
            loaded->stems = library->loadStems (song);
        if (wanted.take)
            loaded->take = library->loadTake (song.id);
        for (const auto& file : wanted.clips)
            if (auto clip = library->loadTakeClip (song.id, file))
            {
                loaded->peaks[file] = guitarrero::TakePeaks::of (*clip);
                loaded->clips[file] = std::move (clip);
            }

        juce::MessageManager::callAsync ([weak, loaded, done]
        {
            if (weak.get() != nullptr)
                done (std::move (*loaded));
        });
    });
}
