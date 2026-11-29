#include "SongDocument.h"

SongDocument::SongDocument (const Library& library, guitarrero::Session& sessionToUse)
    : lib (library), session (sessionToUse)
{
}

const guitarrero::Tone* SongDocument::slotTone (int slot) const
{
    if (slot < 0 || slot >= (int) current.data.slots.size() || current.data.slots[(size_t) slot].tone.empty())
        return nullptr;
    return lib.findTone (current.data.slots[(size_t) slot].tone);
}

// --- which song ----------------------------------------------------------------------------

void SongDocument::open (guitarrero::Song song, guitarrero::SongEdits edits)
{
    importedSong = std::move (song);
    if (edits.take != session.take())
        session.setTake (edits.take);
    edits.take.reset();
    current = std::move (edits);
    layOut();
}

guitarrero::SongEdits SongDocument::close()
{
    guitarrero::SongEdits edits = std::move (current);
    edits.take = session.take();
    current = {};
    return edits;
}

void SongDocument::reimport (guitarrero::Song song)
{
    importedSong = std::move (song);
    if (! current.dataDirty)
        current.data = lib.loadUserData (importedSong.id);
    layOut();
}

void SongDocument::layOut()
{
    laidOut = guitarrero::withStructure (importedSong, current.data);
}

// --- edits ---------------------------------------------------------------------------------

void SongDocument::edit (const std::function<void (guitarrero::SongUserData&)>& change)
{
    checkpoint();
    change (current.data);
    current.dataDirty = true;
    if (onEdited)
        onEdited();
}

void SongDocument::tweak (const std::string& key, const std::function<void (guitarrero::SongUserData&)>& change)
{
    checkpoint (key);
    change (current.data);
    current.dataDirty = true;
}

void SongDocument::checkpoint (const std::string& key)
{
    if (stepDepth > 0)
        return;     // inside a step that is already kept
    current.history.checkpoint ([this] { return state(); }, key, juce::Time::getMillisecondCounter());
}

guitarrero::SongState SongDocument::state() const
{
    return { current.data, session.take(), current.takeAvailable, current.takes };
}

void SongDocument::restore (guitarrero::SongState state)
{
    current.data = std::move (state.data);
    state.takes.nextGroup = std::max (state.takes.nextGroup, current.takes.nextGroup);     // names are never given twice
    current.takes = std::move (state.takes);
    current.dataDirty = current.takesDirty = true;

    const bool notLoadedYet = state.take == nullptr && state.takeAvailable;
    if (! notLoadedYet && (state.take != session.take() || state.takeAvailable != current.takeAvailable))
    {
        session.setTake (state.take);
        current.takeAvailable = state.takeAvailable;
        current.takeDirty = true;
    }
}
