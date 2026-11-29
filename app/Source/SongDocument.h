#pragma once

#include <functional>

#include "guitarrero/Session.h"
#include "guitarrero/SongEdits.h"

#include "Library.h"

/// The song being played and worked on: as the library has it, as the player laid it out
/// from its data (see guitarrero::withStructure), and what the player changed in it, with
/// the steps to undo. Its reference take is the session's.
///
/// Every change to the song's data goes through it, as a step that can be undone.
/// Used from the message thread.
class SongDocument final
{
public:
    SongDocument (const Library& library, guitarrero::Session& session);

    /// False for free play, the stand-in that still has tone slots so the app is always a playable amp.
    bool hasSong() const noexcept { return ! laidOut.id.empty(); }

    /// The song as the player laid it out.
    const guitarrero::Song& song() const noexcept { return laidOut; }

    /// The song as the library has it.
    const guitarrero::Song& imported() const noexcept { return importedSong; }

    const guitarrero::SongUserData& data() const noexcept { return current.data; }
    guitarrero::SongEdits& edits() noexcept { return current; }
    const guitarrero::SongEdits& edits() const noexcept { return current; }

    /// The tone in a slot, or nullptr for an empty slot.
    const guitarrero::Tone* slotTone (int slot) const;

    // --- which song ------------------------------------------------------------------------

    /// Makes a song current with its edits, its take going into the session.
    void open (guitarrero::Song song, guitarrero::SongEdits edits);

    /// Hands over the current song's edits, its take with them, and is left with none.
    guitarrero::SongEdits close();

    /// The library read the current song again: takes it up, and what was saved of its
    /// data, unless that has edits.
    void reimport (guitarrero::Song song);

    /// Lays the song out again from its data.
    void layOut();

    // --- edits -------------------------------------------------------------------------------

    /// Changes the song's data as a step that can be undone; onEdited then brings what
    /// plays up to date.
    void edit (const std::function<void (guitarrero::SongUserData&)>& change);

    /// Changes the song's data as it is moved smoothly, a fader say: moves with the same key
    /// in quick succession are one step, and onEdited is not called.
    void tweak (const std::string& key, const std::function<void (guitarrero::SongUserData&)>& change);

    std::function<void()> onEdited;

    /// Keeps the song as it is now as a step to undo to, unless a Step is under way. Moves
    /// with the same non-empty key in quick succession are one step.
    void checkpoint (const std::string& key = {});

    /// Every edit made while one lives is one step to undo.
    class Step
    {
    public:
        explicit Step (SongDocument& d) : doc (d) { doc.checkpoint(); ++doc.stepDepth; }
        ~Step() { --doc.stepDepth; }
        Step (const Step&) = delete;
        Step& operator= (const Step&) = delete;

    private:
        SongDocument& doc;
    };

    /// The song as it is now, take included.
    guitarrero::SongState state() const;

    /// Puts the song back as it was at a step. A step kept before the take had loaded from
    /// disk leaves the take alone.
    void restore (guitarrero::SongState state);

private:
    const Library& lib;
    guitarrero::Session& session;
    guitarrero::Song importedSong, laidOut;
    guitarrero::SongEdits current;
    int stepDepth = 0;
};
