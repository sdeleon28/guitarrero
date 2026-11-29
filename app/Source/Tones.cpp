#include "Tones.h"

using guitarrero::ToneRack;

Tones::Tones (Library& libraryToUse, AudioHost& audioHost, guitarrero::MidiRemote& midiRemote,
              SongDocument& document, juce::ChangeBroadcaster& screensToTell)
    : lib (libraryToUse), host (audioHost), remote (midiRemote), doc (document), screens (screensToTell)
{
}

// --- the song's slots ------------------------------------------------------------------------

int Tones::liveSlot() const noexcept { return host.session().rack().liveSlot(); }

void Tones::selectSlot (int slot)
{
    if (slot != ToneRack::noSlot && slotTone (slot) == nullptr)
        return;
    tuning = false;     // choosing a tone ends tuning
    host.session().selectSlot (slot);
    changed();
}

void Tones::assignTone (int slot, const std::string& toneId)
{
    if (slot < 0 || slot >= ToneRack::numSlots)
        return;
    doc.edit ([&] (guitarrero::SongUserData& data)
    {
        if ((int) data.slots.size() <= slot)
            data.slots.resize ((size_t) slot + 1);
        data.slots[(size_t) slot].tone = toneId;

        // Trailing empty slots are not worth saving.
        while (! data.slots.empty() && data.slots.back().tone.empty())
            data.slots.pop_back();
    });
}

bool Tones::moveSlot (int from, int to)
{
    if (from == to || to < 0 || to >= ToneRack::numSlots || slotTone (from) == nullptr)
        return false;

    const int live = liveSlot();
    doc.edit ([&] (guitarrero::SongUserData& data) { guitarrero::swapSlots (data, from, to); });
    if (live == from || live == to)
        host.session().selectSlot (live == from ? to : from);
    return true;
}

bool Tones::duplicateSlot (int from, int to)
{
    if (from == to || to < 0 || to >= ToneRack::numSlots || slotTone (from) == nullptr)
        return false;

    const auto copyId = lib.duplicateTone (slotTone (from)->id);
    if (copyId.empty())
        return false;
    if (onLibraryEdited)
        onLibraryEdited();
    doc.edit ([&] (guitarrero::SongUserData& data) { guitarrero::copySlot (data, from, to, copyId); });
    return true;
}

bool Tones::removeSlot (int slot)
{
    const auto& slots = doc.data().slots;
    if (slot < 0 || slot >= (int) slots.size() || slots[(size_t) slot].tone.empty())
        return false;

    // The session puts what the song now plays where it is live as the slot empties: silence, inside its bars.
    doc.edit ([&] (guitarrero::SongUserData& data) { guitarrero::clearSlot (data, slot); });
    return true;
}

std::shared_ptr<guitarrero::Chain> Tones::slotChain (int slot) const
{
    return host.session().rack().chain (slot);
}

float Tones::controlValue (int slot, const std::string& key) const
{
    const auto chain = slotChain (slot);
    return chain != nullptr ? chain->get (key) : 0.0f;
}

void Tones::moveControl (int slot, const std::string& key, float value)
{
    if (const auto* tone = slotTone (slot))
        editTone (tone->id, [&key, value] (guitarrero::Tone& t) { t.set (key, value); });
}

// --- the library's tones ---------------------------------------------------------------------

void Tones::editTone (const std::string& toneId, const std::function<void (guitarrero::Tone&)>& edit)
{
    const auto* existing = lib.findTone (toneId);
    if (existing == nullptr)
        return;

    const guitarrero::Tone before = *existing;
    guitarrero::Tone after = before;
    edit (after);
    after.id = before.id;
    lib.saveTone (after, false);

    // Blocks added, removed, moved or given another variant need new chains wherever the
    // tone plays, here and in the songs a program change can launch; settings alone are
    // taken up by the chains there are.
    const bool reshaped = chains.toneEdited (before, after, host.resources());
    if (reshaped && onChainsChanged)
        onChainsChanged (true);

    refreshModTargets();

    // Written to disk with the next save.
    editedTones.insert (toneId);
    if (reshaped || before.name != after.name || before.mod.control != after.mod.control)
        changed();
}

void Tones::deleteTone (const std::string& toneId)
{
    if (auditionId == toneId)
        endAudition();
    lib.deleteTone (toneId);
    editedTones.erase (toneId);
    chains.forget (toneId);
    if (onChainsChanged)
        onChainsChanged (true);
    changed();
}

void Tones::auditionTone (const std::string& toneId)
{
    const auto* tone = lib.findTone (toneId);
    if (tone == nullptr)
        return;

    auto& rack = host.session().rack();
    if (auditionId.empty())
        auditionSlot = juce::jmax (0, rack.liveSlot());
    auditionId = toneId;
    rack.setChain (auditionSlot, chainFor (*tone, "audition"));
    rack.selectSlot (auditionSlot);
    refreshModTargets();
    changed();
}

std::shared_ptr<guitarrero::Chain> Tones::auditionChain() const
{
    return auditionId.empty() ? nullptr : chains.find (auditionId, "audition");
}

void Tones::endAudition()
{
    if (auditionId.empty())
        return;
    auditionId.clear();

    // Put the song's own tone back in the slot that was borrowed.
    if (onChainsChanged)
        onChainsChanged (false);
    changed();
}

void Tones::saveEdits()
{
    for (const auto& id : editedTones)
        if (const auto* tone = lib.findTone (id))
            lib.saveTone (*tone);
    editedTones.clear();
}

void Tones::rescanLibrary()
{
    std::vector<guitarrero::Tone> edited;
    for (const auto& id : editedTones)
        if (const auto* tone = lib.findTone (id))
            edited.push_back (*tone);
    lib.scan();
    lib.installPresets();
    editedTones.clear();
    for (const auto& tone : edited)
        if (lib.findTone (tone.id) != nullptr && lib.saveTone (tone, false))
            editedTones.insert (tone.id);
    chains.clear();     // tones may have changed on disk
}

// --- pedalboards ---------------------------------------------------------------------------------

std::string Tones::saveBoard (const juce::String& name)
{
    const auto id = lib.createBoard (name.toStdString(), doc.data().slots);
    if (onLibraryEdited)
        onLibraryEdited();
    changed();
    return id;
}

void Tones::loadBoard (const std::string& boardId)
{
    const auto* board = lib.findBoard (boardId);
    if (board == nullptr)
        return;

    const auto slots = board->slots;
    doc.edit ([&slots] (guitarrero::SongUserData& data)
    {
        // A fader's colour belongs to the song's mixer, not to the board.
        const auto before = data.slots;
        data.slots = slots;
        for (size_t i = 0; i < data.slots.size() && i < before.size(); ++i)
            data.slots[i].colour = before[i].colour;
    });

    // The live slot may now be empty, or hold something else entirely: start on the board's first tone.
    for (int i = 0; i < ToneRack::numSlots; ++i)
        if (slotTone (i) != nullptr)
        {
            host.session().selectSlot (i);
            break;
        }
    changed();
}

void Tones::deleteBoard (const std::string& boardId)
{
    lib.deleteBoard (boardId);
    if (onLibraryEdited)
        onLibraryEdited();
    changed();
}

// --- the mod strip -----------------------------------------------------------------------------------

void Tones::refreshModTargets()
{
    guitarrero::MidiRemote::ModTargets targets;
    for (int slot = 0; slot < ToneRack::numSlots; ++slot)
    {
        // The slot an auditioned tone borrowed answers to that tone's mod control.
        const bool auditioned = ! auditionId.empty() && slot == auditionSlot;
        const auto* tone = auditioned ? lib.findTone (auditionId) : slotTone (slot);
        targets[(size_t) slot] = guitarrero::MidiRemote::targetFor (tone, slotChain (slot));
    }
    remote.setModTargets (targets);
}

Tones::Mod Tones::mod (int slot) const
{
    const auto reading = remote.mod (slot);
    return { reading.available, juce::String::fromUTF8 (reading.name.c_str()),
             juce::String::fromUTF8 (reading.reading.c_str()), reading.position };
}

void Tones::setModPosition (int slot, float position)
{
    // A performance: heard now, and not written into the tone.
    remote.setModPosition (slot, position);
}

// --- tuning --------------------------------------------------------------------------------------------

void Tones::setTuning (bool shouldTune)
{
    if (shouldTune == tuning)
        return;
    tuning = shouldTune;

    auto& rack = host.session().rack();
    if (tuning)
    {
        slotBeforeTuning = rack.liveSlot();
        rack.selectSlot (ToneRack::noSlot);
    }
    else if (rack.liveSlot() == ToneRack::noSlot)
    {
        // Unless a recorded switch or a program change picked a tone meanwhile.
        rack.selectSlot (slotBeforeTuning);
    }
    changed();
}

// --- chains --------------------------------------------------------------------------------------------

guitarrero::ChainCache::Target Tones::chainTarget() const
{
    return { host.getSampleRate(), host.hasAssets() };
}

bool Tones::chainsAreStale() const
{
    return chains.isStale (chainTarget());
}

std::shared_ptr<guitarrero::Chain> Tones::chainFor (const guitarrero::Tone& tone, const std::string& use)
{
    return chains.chainFor (tone, use, host.resources(), chainTarget());
}

std::shared_ptr<const guitarrero::PreparedSong> Tones::prepare (const guitarrero::Song& song, const guitarrero::SongUserData& data)
{
    // A tone used in two slots of one song needs a chain for each.
    std::map<std::string, int> uses;
    return guitarrero::prepareSong (guitarrero::withStructure (song, data), data,
                                    [this] (const std::string& id) { return lib.findTone (id); },
                                    [this, &uses] (const guitarrero::Tone& tone, int) { return chainFor (tone, std::to_string (uses[tone.id]++)); });
}

void Tones::songPushed()
{
    if (! auditionId.empty())
        if (const auto* tone = lib.findTone (auditionId))
            host.session().rack().setChain (auditionSlot, chainFor (*tone, "audition"));
    refreshModTargets();
}
