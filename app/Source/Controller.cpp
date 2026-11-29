#include "Controller.h"

using guitarrero::ToneRack;

namespace
{
    constexpr int ticksPerSecond = 30;

    std::string toStd (const juce::String& s) { return s.toStdString(); }
}

Controller::Controller (AudioHost& audioHost, Library& libraryToUse, juce::PropertiesFile* settingsFile)
    : host (audioHost), lib (libraryToUse), props (settingsFile)
{
    lib.scan();
    lib.installPresets();

    if (props != nullptr)
    {
        // Saved as 0 practice, 1 live and 2 playback: live kept its number from before playback was added.
        const int saved = props->getIntValue ("mode", 0);
        currentMode = saved == 1 ? Mode::live : saved == 2 ? Mode::playback : Mode::practice;
        setlistId = toStd (props->getValue ("setlist"));
    }

    if (lib.findSetlist (setlistId) == nullptr)
        setlistId.clear();

    loadLevels();
    host.onProgramChange = [this] (int channel, int program) { handleProgramChange (channel, program); };
    host.onController = [this] (int channel, int controller, int value) { handleController (channel, controller, value); };
    bouncer.onFinished = [this] { sendChangeMessage(); };
    doc.onEdited = [this]
    {
        pushSongToSession (false);
        applyStemMix();
        sendChangeMessage();
    };

    // The takes' own files are written as soon as they are recorded, under names of their own.
    recorder.onNewClips = [this] (const guitarrero::TakeRecorder::NewClips& fresh) { store.saveClips (doc.song().id, fresh); };

    rebuildLaunchList();
    const auto songs = songList();
    const auto wanted = props != nullptr ? toStd (props->getValue ("song")) : std::string();
    int index = songs.empty() ? -1 : 0;
    for (int i = 0; i < (int) songs.size(); ++i)
        if (songs[(size_t) i]->id == wanted)
            index = i;
    selectSong (index);

    startTimerHz (ticksPerSecond);
}

Controller::~Controller()
{
    bouncer.cancel();
    stopTimer();
    cancelPendingUpdate();
    host.onProgramChange = nullptr;
    host.onController = nullptr;
    finishTake();

    // What was not saved is left unsaved: the app asks before quitting. Takes still being
    // written are written, as the store goes: they cannot be recorded again.
}

void Controller::libraryEdited()
{
    if (lib.findSetlist (setlistId) == nullptr)
        setlistId.clear();
    if (! levelsDirty)
        loadLevels();       // a sync may have brought the set's levels from another device

    // The current song may have moved within its setlist, or left it.
    const auto songs = songList();
    int index = -1;
    for (int i = 0; i < (int) songs.size() && index < 0; ++i)
        if (songs[(size_t) i]->id == doc.song().id)
            index = i;
    if (currentIndex >= 0 && currentIndex < (int) songs.size() && songs[(size_t) currentIndex]->id == doc.song().id)
        index = currentIndex;       // a song that is in the list twice keeps its place

    rebuildLaunchList();
    if (onSaved)
        onSaved();
    if (index < 0 && hasSong())
    {
        selectSong (songs.empty() ? -1 : 0);
        return;
    }
    currentIndex = index;
    pushSongToSession (false);
    sendChangeMessage();
}

void Controller::reloadLibrary()
{
    const std::string songId = doc.song().id;

    // Tones edited here and not saved yet stay as they were edited.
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
    if (lib.findSetlist (setlistId) == nullptr)
        setlistId.clear();
    loadLevels();
    chains.clear();     // tones may have changed on disk
    rebuildLaunchList();

    currentIndex = -1;
    const auto songs = songList();
    for (int i = 0; i < (int) songs.size(); ++i)
        if (songs[(size_t) i]->id == songId)
            currentIndex = i;

    const bool playing = isPlaying();
    if (currentIndex >= 0 && playing)
    {
        // Keep playing: take up whatever changed without restarting the song.
        doc.reimport (*songs[(size_t) currentIndex]);
        pushSongToSession (false);
        applyStemMix();
        sendChangeMessage();
    }
    else
    {
        selectSong (currentIndex >= 0 ? currentIndex : (songs.empty() ? -1 : 0));
    }
}

// --- setlist and song ------------------------------------------------------------

juce::String Controller::currentSetlistName() const
{
    if (const auto* setlist = lib.findSetlist (setlistId))
        return juce::String::fromUTF8 (setlist->name.c_str());
    return "All songs";
}

void Controller::selectSetlist (const std::string& id)
{
    saveLevels();       // they belong to the setlist being left
    setlistId = lib.findSetlist (id) != nullptr ? id : std::string();
    if (props != nullptr)
        props->setValue ("setlist", juce::String (setlistId));
    loadLevels();
    rebuildLaunchList();
    selectSong (songList().empty() ? -1 : 0);
}

std::vector<const guitarrero::Song*> Controller::songList() const
{
    std::vector<const guitarrero::Song*> list;
    if (const auto* setlist = lib.findSetlist (setlistId))
    {
        for (const auto& id : setlist->songs)
            if (const auto* song = lib.findSong (id))
                list.push_back (song);
    }
    else
    {
        for (const auto& song : lib.songs())
            list.push_back (&song);
    }
    return list;
}

void Controller::selectSong (int index)
{
    const auto songs = songList();
    if (index < 0 || index >= (int) songs.size())
    {
        currentIndex = -1;
        loadSong (nullptr, false);
    }
    else
    {
        currentIndex = index;
        loadSong (songs[(size_t) index], false);
    }
}

void Controller::selectSongById (const std::string& id)
{
    const auto songs = songList();
    for (int i = 0; i < (int) songs.size(); ++i)
        if (songs[(size_t) i]->id == id)
            return selectSong (i);
}

void Controller::loadSong (const guitarrero::Song* songToLoad, bool alreadyInSession)
{
    finishTake();
    store.park (doc.song().id, doc.close());
    auditionId.clear();

    guitarrero::Song song;
    if (songToLoad != nullptr)
        song = *songToLoad;
    else
        song.title = "Free play";

    // A song left with edits not saved comes back as it was left.
    auto kept = store.unpark (song.id);
    doc.open (song, kept.has_value() ? std::move (*kept) : store.open (songToLoad));
    const auto keptTake = host.session().take();

    if (props != nullptr)
        props->setValue ("song", juce::String (song.id));

    if (! alreadyInSession)
        host.session().loadSong (prepare (doc.song(), doc.data()));
    if (keptTake != nullptr)
        host.session().setTake (keptTake);     // loading the song took it out
    currentRange = {};      // loading a song into the session clears the transport's loop
    loopOn = false;

    applyGuitarSource();
    refreshModTargets();
    loadBackingAndTake();
    sendChangeMessage();
}

guitarrero::ChainCache::Target Controller::chainTarget() const
{
    return { host.getSampleRate(), host.hasAssets() };
}

std::shared_ptr<guitarrero::Chain> Controller::chainFor (const guitarrero::Tone& tone, const std::string& use)
{
    return chains.chainFor (tone, use, host.resources(), chainTarget());
}

std::shared_ptr<const guitarrero::PreparedSong> Controller::prepare (const guitarrero::Song& song, const guitarrero::SongUserData& data)
{
    // A tone used in two slots of one song needs a chain for each.
    std::map<std::string, int> uses;
    return guitarrero::prepareSong (guitarrero::withStructure (song, data), data,
                                 [this] (const std::string& id) { return lib.findTone (id); },
                                 [this, &uses] (const guitarrero::Tone& tone, int) { return chainFor (tone, std::to_string (uses[tone.id]++)); });
}

void Controller::layOutSong()
{
    doc.layOut();
    if (hasRange() && currentRange.end > doc.song().lengthBeats)
    {
        currentRange.end = doc.song().lengthBeats;
        if (currentRange.isEmpty())
        {
            currentRange = {};
            loopOn = false;
        }
        auto& transport = host.session().transport();
        transport.setLoop (currentRange);
        transport.setLoopEnabled (loopOn);
    }
}

void Controller::pushSongToSession (bool reload)
{
    layOutSong();
    const auto prepared = prepare (doc.song(), doc.data());
    if (reload)
        host.session().loadSong (prepared);
    else
        host.session().replaceSong (prepared);

    // An auditioned tone keeps the slot it borrowed.
    if (! auditionId.empty())
        if (const auto* tone = lib.findTone (auditionId))
            host.session().rack().setChain (auditionSlot, chainFor (*tone, "audition"));
    refreshModTargets();
}

void Controller::loadLevels()
{
    if (const auto* setlist = lib.findSetlist (setlistId))
    {
        guitarLevel = setlist->guitarLevel;
        backingLevel = setlist->backingLevel;
    }
    else if (props != nullptr)
    {
        guitarLevel = juce::jlimit (0.0f, 4.0f, (float) props->getDoubleValue ("guitarLevel", 1.0));
        backingLevel = juce::jlimit (0.0f, 4.0f, (float) props->getDoubleValue ("backingLevel", 1.0));
    }
    levelsDirty = false;
    host.session().rack().setLevel (guitarLevel);
    applyBackingLevel();
}

void Controller::saveLevels()
{
    if (! levelsDirty)
        return;
    levelsDirty = false;

    if (const auto* setlist = lib.findSetlist (setlistId))
    {
        auto changed = *setlist;
        changed.guitarLevel = guitarLevel;
        changed.backingLevel = backingLevel;
        lib.saveSetlist (changed);
        if (onSaved)
            onSaved();
    }
    else if (props != nullptr)
    {
        props->setValue ("guitarLevel", guitarLevel);
        props->setValue ("backingLevel", backingLevel);
    }
}

int Controller::programFor (int indexInList) const
{
    return remote.programFor (indexInList);
}

void Controller::rebuildLaunchList()
{
    auto list = std::make_shared<guitarrero::MidiRemote::LaunchList>();
    const auto jamSlots = store.freePlayData().slots;

    for (const auto* song : songList())
    {
        const auto* kept = store.parkedData (song->id);
        guitarrero::SongUserData data = song->id == doc.song().id ? doc.data()
                                      : kept != nullptr ? *kept
                                                        : lib.loadUserData (song->id);
        if (data.slots.empty())
            data.slots = jamSlots;
        list->songs.push_back (prepare (*song, data));
        list->programs.push_back (guitarrero::programChangeOf (*song, data));
        list->bpms.push_back (song->bpm);
    }

    remote.setLaunchList (std::move (list));
}

// --- transport ----------------------------------------------------------------------

bool Controller::isPlaying() const noexcept     { return host.session().transport().isPlaying(); }
double Controller::position() const noexcept    { return host.session().transport().position(); }

void Controller::togglePlay()
{
    if (isPlaying())
        stop();
    else if (! hasSong())
        return;
    else if (recorder.isArmed())
    {
        // A recording starts at the range, or at the bar the playhead is in.
        const double bar = doc.song().beatsPerBar();
        const double here = position() >= doc.song().lengthBeats ? 0.0 : juce::jmax (0.0, position());
        startTakeFrom (hasRange() ? currentRange.start : std::floor (here / bar + 1.0e-9) * bar);
    }
    else
    {
        host.session().transport().play();
    }
}

void Controller::play (double fromBeat)
{
    if (! hasSong())
        return;
    if (recorder.isArmed())
        startTakeFrom (fromBeat);
    else
        host.session().transport().play (fromBeat);
}

void Controller::startTakeFrom (double beat)
{
    host.session().transport().play (recorder.startFrom (beat, doc.song(), currentRange));
}

void Controller::stop()
{
    host.session().transport().stop();
}

void Controller::padTapped (double beat)
{
    if (! hasSong())
        return;
    if (! isPlaying())
    {
        play (beat);
        return;
    }

    // Recording the song from a point on, jumping back records from there too.
    recorder.jumpedBackTo (beat);
    host.session().transport().seek (beat);
}

void Controller::setRange (guitarrero::BeatRange range)
{
    if (! hasSong() || range.isEmpty())
    {
        range = {};
        loopOn = false;
    }
    else
    {
        // Within the song, as the transport keeps it.
        range.start = juce::jlimit (0.0, doc.song().lengthBeats, range.start);
        range.end = juce::jlimit (range.start, doc.song().lengthBeats, range.end);
        if (range.isEmpty())
            loopOn = false;
    }
    currentRange = range;
    auto& transport = host.session().transport();
    transport.setLoop (currentRange);
    transport.setLoopEnabled (loopOn);
    rearmTake();
    sendChangeMessage();
}

void Controller::setLoopEnabled (bool enabled)
{
    if (loopOn == (enabled && hasRange()))
        return;
    loopOn = enabled && hasRange();
    host.session().transport().setLoopEnabled (loopOn);
    rearmTake();
    sendChangeMessage();
}

bool Controller::giveRangeTo (int slot)
{
    const auto range = currentRange;
    if (range.isEmpty() || (slot != guitarrero::silentSlot && slotTone (slot) == nullptr))
        return false;

    doc.edit ([&] (guitarrero::SongUserData& data) { data.switches = guitarrero::giveStretchTo (data.switches, range, slot); });

    // Standing inside the loop, the tone (or the silence) is heard at once rather than at the next play.
    if (range.contains (position()) && ! doc.data().switches.empty())
        host.session().selectSlot (guitarrero::slotAt (doc.data().switches, position()));
    return true;
}

bool Controller::rangePlays (int slot) const
{
    return hasRange() && guitarrero::slotsIn (doc.data().switches, currentRange) == std::vector<int> { slot };
}

namespace
{
    /// The pedal positions a fade goes between.
    std::pair<float, float> fadeEnds (Controller::Fade fade) noexcept
    {
        switch (fade)
        {
            case Controller::Fade::in:   return { 0.0f, guitarrero::fullVolume };
            case Controller::Fade::out:  return { guitarrero::fullVolume, 0.0f };
            case Controller::Fade::none: break;
        }
        return { guitarrero::fullVolume, guitarrero::fullVolume };
    }
}

bool Controller::fadeRange (Fade fade)
{
    const auto range = currentRange;
    if (range.isEmpty())
        return false;

    const auto [from, to] = fadeEnds (fade);
    doc.edit ([&] (guitarrero::SongUserData& data) { data.volume = guitarrero::fadeStretch (data.volume, range, from, to); });
    return true;
}

bool Controller::rangeFades (Fade fade) const
{
    const auto [from, to] = fadeEnds (fade);
    return hasRange() && guitarrero::fadesAcross (doc.data().volume, currentRange, from, to);
}

guitarrero::BeatRange Controller::levelStretchFor (guitarrero::BeatRange pad) const noexcept
{
    const auto range = currentRange;
    constexpr double near = 1.0e-6;
    if (! range.isEmpty() && pad.start >= range.start - near && pad.end <= range.end + near)
        return range;
    return pad;
}

float Controller::volumeAt (guitarrero::BeatRange range) const noexcept
{
    return guitarrero::valueAt (doc.data().volume, range.start, guitarrero::fullVolume, false);
}

guitarrero::BeatRange Controller::copyRangeTo (double beat)
{
    const auto range = currentRange;
    if (! hasSong() || range.isEmpty() || recorder.isArmed() || beat < 0.0 || std::abs (beat - range.start) < 1.0e-9)
        return {};
    const guitarrero::BeatRange target { beat, std::min (beat + (range.end - range.start), doc.song().lengthBeats) };
    if (target.isEmpty())
        return {};
    const guitarrero::BeatRange from { range.start, range.start + (target.end - target.start) };
    const SongDocument::Step step (doc);

    // Loop takes where the copy lands are settled as they sound, as recording over them would be.
    commitTakes (target);

    doc.edit ([&] (guitarrero::SongUserData& data)
    {
        guitarrero::copyStretch (data, from, target.start, [this] (const guitarrero::AutomationLane& lane)
        {
            const auto* tone = slotTone (lane.slot);
            return tone != nullptr ? tone->get (lane.param) : 0.0f;
        });
    });

    // The take is copied into a copy of it, which then takes the place of the one being played.
    const auto playingTake = host.session().take();
    if (playingTake != nullptr && playingTake->isFloat() && playingTake->channels == 1)
    {
        auto next = std::make_shared<guitarrero::AudioClip> (*playingTake);
        if (guitarrero::copyTakeStretch (*next, from, target.start, next->sampleRate * 60.0 / doc.song().bpm))
        {
            host.session().setTake (next);
            doc.edits().takeDirty = true;
        }
    }

    // Standing in the copy, its tone is heard at once rather than at the next play.
    if (target.contains (position()) && ! doc.data().switches.empty())
        host.session().selectSlot (guitarrero::slotAt (doc.data().switches, position()));
    sendChangeMessage();
    return target;
}

bool Controller::clearTakeInRange()
{
    const auto range = currentRange;
    const auto playingTake = host.session().take();
    if (! hasSong() || range.isEmpty() || recorder.isArmed() || playingTake == nullptr)
        return false;

    auto next = std::make_shared<guitarrero::AudioClip> (*playingTake);
    if (! guitarrero::clearTakeStretch (*next, range, next->sampleRate * 60.0 / doc.song().bpm))
        return false;
    const SongDocument::Step step (doc);
    commitTakes (range);
    host.session().setTake (next);
    doc.edits().takeDirty = true;
    sendChangeMessage();
    return true;
}

bool Controller::setVolumeAcross (guitarrero::BeatRange range, float position)
{
    if (! hasSong() || range.isEmpty())
        return false;
    position = juce::jlimit (0.0f, guitarrero::fullVolume, position);
    doc.edit ([&] (guitarrero::SongUserData& data) { data.volume = guitarrero::fadeStretch (data.volume, range, position, position); });
    return true;
}

// --- tones -----------------------------------------------------------------------------

int Controller::liveSlot() const noexcept { return host.session().rack().liveSlot(); }

void Controller::selectSlot (int slot)
{
    if (slot != ToneRack::noSlot && slotTone (slot) == nullptr)
        return;
    tuning = false;     // choosing a tone ends tuning
    host.session().selectSlot (slot);
    sendChangeMessage();
}

const guitarrero::Tone* Controller::slotTone (int slot) const
{
    return doc.slotTone (slot);
}

bool Controller::moveSlot (int from, int to)
{
    if (from == to || to < 0 || to >= slotCount() || slotTone (from) == nullptr)
        return false;

    const int live = liveSlot();
    doc.edit ([&] (guitarrero::SongUserData& data) { guitarrero::swapSlots (data, from, to); });
    if (live == from || live == to)
        host.session().selectSlot (live == from ? to : from);
    return true;
}

bool Controller::duplicateSlot (int from, int to)
{
    if (from == to || to < 0 || to >= slotCount() || slotTone (from) == nullptr)
        return false;

    const auto copyId = lib.duplicateTone (slotTone (from)->id);
    if (copyId.empty())
        return false;
    libraryEdited();
    doc.edit ([&] (guitarrero::SongUserData& data) { guitarrero::copySlot (data, from, to, copyId); });
    return true;
}

bool Controller::removeSlot (int slot)
{
    if (slot < 0 || slot >= (int) doc.data().slots.size() || doc.data().slots[(size_t) slot].tone.empty())
        return false;

    // The session puts what the song now plays where it is live as the slot empties: silence, inside its bars.
    doc.edit ([&] (guitarrero::SongUserData& data) { guitarrero::clearSlot (data, slot); });
    return true;
}

void Controller::assignTone (int slot, const std::string& toneId)
{
    if (slot < 0 || slot >= slotCount())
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

float Controller::slotFader (int slot) const
{
    return slot >= 0 && slot < (int) doc.data().slots.size() ? doc.data().slots[(size_t) slot].fader : 1.0f;
}

void Controller::setSlotFader (int slot, float gain)
{
    if (slot < 0 || slot >= (int) doc.data().slots.size())
        return;
    // Straight to the rack for a smooth move; one move of the fader is one step to undo.
    doc.tweak ("fader " + std::to_string (slot), [slot, gain] (guitarrero::SongUserData& data) { data.slots[(size_t) slot].fader = gain; });
    host.session().rack().setFader (slot, gain);
}

void Controller::setGuitarFader (float gain)
{
    guitarLevel = juce::jlimit (0.0f, 4.0f, gain);
    host.session().rack().setLevel (guitarLevel);
    levelsDirty = true;
}

std::shared_ptr<guitarrero::Chain> Controller::slotChain (int slot) const
{
    return host.session().rack().chain (slot);
}

float Controller::controlValue (int slot, const std::string& key) const
{
    const auto chain = slotChain (slot);
    return chain != nullptr ? chain->get (key) : 0.0f;
}

void Controller::moveControl (int slot, const std::string& key, float value)
{
    const auto* tone = slotTone (slot);
    if (tone == nullptr)
        return;

    editTone (tone->id, [&key, value] (guitarrero::Tone& t) { t.set (key, value); });
}

void Controller::editTone (const std::string& toneId, const std::function<void (guitarrero::Tone&)>& edit)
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
    if (reshaped)
    {
        pushSongToSession (false);
        rebuildLaunchList();
    }

    refreshModTargets();

    // Written to disk with the next save.
    editedTones.insert (toneId);
    if (reshaped || before.name != after.name || before.mod.control != after.mod.control)
        sendChangeMessage();
}

void Controller::deleteTone (const std::string& toneId)
{
    if (auditionId == toneId)
        endAudition();
    lib.deleteTone (toneId);
    editedTones.erase (toneId);
    chains.forget (toneId);
    pushSongToSession (false);
    rebuildLaunchList();
    sendChangeMessage();
}

void Controller::auditionTone (const std::string& toneId)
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
    sendChangeMessage();
}

std::shared_ptr<guitarrero::Chain> Controller::auditionChain() const
{
    return auditionId.empty() ? nullptr : chains.find (auditionId, "audition");
}

void Controller::endAudition()
{
    if (auditionId.empty())
        return;
    auditionId.clear();

    // Put the song's own tone back in the slot that was borrowed.
    pushSongToSession (false);
    sendChangeMessage();
}

// --- pedalboards -----------------------------------------------------------------------

std::string Controller::saveBoard (const juce::String& name)
{
    const auto id = lib.createBoard (name.toStdString(), doc.data().slots);
    if (onSaved)
        onSaved();
    sendChangeMessage();
    return id;
}

void Controller::loadBoard (const std::string& boardId)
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
    for (int i = 0; i < slotCount(); ++i)
        if (slotTone (i) != nullptr)
        {
            host.session().selectSlot (i);
            break;
        }
    sendChangeMessage();
}

void Controller::deleteBoard (const std::string& boardId)
{
    lib.deleteBoard (boardId);
    if (onSaved)
        onSaved();
    sendChangeMessage();
}

// --- the mod strip ------------------------------------------------------------------------

void Controller::refreshModTargets()
{
    guitarrero::MidiRemote::ModTargets targets;
    for (int slot = 0; slot < slotCount(); ++slot)
    {
        // The slot an auditioned tone borrowed answers to that tone's mod control.
        const bool auditioned = ! auditionId.empty() && slot == auditionSlot;
        const auto* tone = auditioned ? lib.findTone (auditionId) : slotTone (slot);
        targets[(size_t) slot] = guitarrero::MidiRemote::targetFor (tone, slotChain (slot));
    }
    remote.setModTargets (targets);
}

Controller::Mod Controller::mod (int slot) const
{
    const auto reading = remote.mod (slot);
    return { reading.available, juce::String::fromUTF8 (reading.name.c_str()),
             juce::String::fromUTF8 (reading.reading.c_str()), reading.position };
}

void Controller::setModPosition (int slot, float position)
{
    // A performance: heard now, and not written into the tone.
    remote.setModPosition (slot, position);
}

void Controller::handleController (int /*channel*/, int controller, int value)
{
    remote.controller (controller, value);
}

void Controller::setTuning (bool shouldTune)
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
    sendChangeMessage();
}

// --- automation ----------------------------------------------------------------------------

void Controller::clearAutomation()
{
    doc.edit ([] (guitarrero::SongUserData& data)
    {
        data.switches.clear();
        data.lanes.clear();
        data.volume.clear();
    });
}

// --- drawing lanes ---------------------------------------------------------------------------

guitarrero::SongLanes Controller::lanes() const
{
    return { doc.data(), [this] (int slot) { return slotTone (slot); }, [this] (int slot) { return slotChain (slot); } };
}

std::vector<Controller::Lane> Controller::lanesIn (guitarrero::BeatRange stretch) const { return lanes().lanesIn (stretch); }
bool Controller::anyControlMovesIn (guitarrero::BeatRange stretch) const              { return lanes().anyControlMovesIn (stretch); }
bool Controller::laneExists (const Lane& lane) const                                  { return lanes().exists (lane); }
std::vector<guitarrero::AutomationPoint> Controller::lanePoints (const Lane& lane) const { return lanes().points (lane); }
float Controller::laneBase (const Lane& lane) const                                   { return lanes().base (lane); }
int Controller::laneSteps (const Lane& lane) const                                    { return lanes().steps (lane); }

juce::String Controller::laneName (const Lane& lane) const
{
    return juce::String::fromUTF8 (lanes().name (lane).c_str());
}

juce::String Controller::laneReading (const Lane& lane, float value) const
{
    return juce::String::fromUTF8 (lanes().reading (lane, value).c_str());
}

bool Controller::drawLane (const Lane& lane, guitarrero::BeatRange stretch, const std::vector<guitarrero::AutomationPoint>& points)
{
    if (! hasSong() || recorder.isArmed() || stretch.isEmpty() || points.empty() || ! laneExists (lane))
        return false;
    stretch.end = std::min (stretch.end, doc.song().lengthBeats);
    if (stretch.isEmpty())
        return false;
    const auto drawn = guitarrero::writeStretch (lanePoints (lane), stretch, points, laneBase (lane), laneSteps (lane) > 0);
    doc.edit ([&] (guitarrero::SongUserData& data) { guitarrero::putLanePoints (data, lane, drawn); });
    return true;
}

bool Controller::resetLane (const Lane& lane, guitarrero::BeatRange stretch)
{
    if (! hasSong() || recorder.isArmed() || stretch.isEmpty() || ! laneExists (lane))
        return false;
    const auto reset = guitarrero::resetStretch (lanePoints (lane), stretch, laneBase (lane), laneSteps (lane) > 0);
    doc.edit ([&] (guitarrero::SongUserData& data) { guitarrero::putLanePoints (data, lane, reset); });
    return true;
}

bool Controller::setLanePoints (const Lane& lane, std::vector<guitarrero::AutomationPoint> points)
{
    if (! hasSong() || recorder.isArmed() || ! laneExists (lane))
        return false;
    guitarrero::tidy (points);
    doc.edit ([&] (guitarrero::SongUserData& data) { guitarrero::putLanePoints (data, lane, std::move (points)); });
    return true;
}

bool Controller::stepRange (int direction)
{
    if (! hasRange() || direction == 0)
        return false;
    const double bar = doc.song().beatsPerBar();
    const double length = std::max (bar, std::round ((currentRange.end - currentRange.start) / bar) * bar);
    const double start = std::round (currentRange.start / bar) * bar + (direction > 0 ? length : -length);
    if (start < -1.0e-9 || start >= doc.song().lengthBeats - 1.0e-9)
        return false;
    setRange ({ std::max (0.0, start), std::min (doc.song().lengthBeats, start + length) });
    return true;
}

// --- laying the song out ------------------------------------------------------------------

bool Controller::setSongLength (double lengthBeats)
{
    if (! hasSong() || recorder.isArmed() || lengthBeats < 1.0 - 1.0e-9
        || std::abs (lengthBeats - doc.song().lengthBeats) < 1.0e-9)
        return false;
    doc.edit ([&] (guitarrero::SongUserData& data)
    {
        auto laid = guitarrero::structureOf (doc.imported(), data);
        guitarrero::setLength (laid, lengthBeats);
        data.structure = std::move (laid);
    });
    return true;
}

bool Controller::colourRange (std::uint32_t colour)
{
    if (! hasSong() || ! hasRange() || rangeColour() == colour)
        return false;
    const auto range = currentRange;
    doc.edit ([&] (guitarrero::SongUserData& data)
    {
        auto laid = guitarrero::structureOf (doc.imported(), data);
        guitarrero::colourStretch (laid, range, colour);
        data.structure = std::move (laid);
    });
    return true;
}

std::uint32_t Controller::rangeColour() const
{
    if (! hasRange() || doc.song().sections.empty())
        return guitarrero::noColour;
    const auto& sections = doc.song().sections;
    const int first = doc.song().sectionAt (currentRange.start + 1.0e-6);
    const auto colour = sections[(size_t) first].colour;
    for (size_t i = (size_t) first + 1; i < sections.size() && sections[i].beat < currentRange.end - 1.0e-6; ++i)
        if (sections[i].colour != colour)
            return guitarrero::noColour;
    return colour;
}

// --- reference take -------------------------------------------------------------------------

void Controller::setTakeRecording (bool shouldRecord)
{
    if (shouldRecord == recorder.isArmed())
        return;

    if (! shouldRecord)
    {
        finishTake();
        sendChangeMessage();
        return;
    }

    if (! hasSong() || currentMode != Mode::playback)
        return;
    recorder.arm (doc.song(), host.getSampleRate(), currentRange, loopOn, position());
    applyGuitarSource();
    sendChangeMessage();
}

void Controller::rearmTake()
{
    // The range or the loop changed under an armed recording. While playing, what was
    // recorded is kept and recording stops; stopped, it is armed again for the new set-up.
    if (! recorder.isArmed())
        return;
    const bool playing = isPlaying();
    setTakeRecording (false);
    if (! playing)
        setTakeRecording (true);
}

void Controller::finishTake()
{
    if (! recorder.isArmed())
        return;
    recorder.finish();
    applyGuitarSource();
}

bool Controller::renderGroup (int index)
{
    return hasSong() && recorder.renderGroup (index, doc.song(), host.getSampleRate());
}

std::shared_ptr<const guitarrero::TakePeaks> Controller::peaksOfTake (const std::string& file) const
{
    const auto found = doc.edits().peaks.find (file);
    return found != doc.edits().peaks.end() ? found->second : nullptr;
}

bool Controller::chooseTake (int group, guitarrero::BeatRange stretch, int take)
{
    if (recorder.isArmed() || group < 0 || group >= (int) doc.edits().takes.groups.size())
        return false;
    auto& chosen = doc.edits().takes.groups[(size_t) group];
    if (take < 0 || take >= (int) chosen.takes.size())
        return false;
    doc.checkpoint();
    chosen.choose (stretch, take);
    renderGroup (group);
    doc.edits().takeDirty = doc.edits().takesDirty = true;
    sendChangeMessage();
    return true;
}

bool Controller::hasTakesIn (guitarrero::BeatRange stretch) const
{
    return ! doc.edits().takes.groupsOverlapping (stretch).empty();
}

int Controller::commitTakes (guitarrero::BeatRange stretch)
{
    if (recorder.isArmed())
        return 0;
    const auto groups = doc.edits().takes.groupsOverlapping (stretch);
    if (groups.empty())
        return 0;

    // The reference take has every choice in it already; the takes go when it is saved.
    const SongDocument::Step step (doc);
    for (const int index : groups)
        recorder.commitGroup (index);
    sendChangeMessage();
    return (int) groups.size();
}

void Controller::applyGuitarSource()
{
    // Playback feeds the tones from the take; while one is being recorded, the
    // session gives them the guitar wherever it is being written.
    const bool fromTake = currentMode == Mode::playback;
    host.session().setGuitarSource (fromTake ? guitarrero::Session::GuitarSource::take : guitarrero::Session::GuitarSource::live);
}

// --- bouncing -----------------------------------------------------------------------------------

juce::File Controller::bounceFile (BounceKind kind) const
{
    const auto title = juce::String::fromUTF8 (doc.song().title.c_str()).trim();
    const auto name = (title.isNotEmpty() ? title : juce::String (doc.song().id)) + (kind == BounceKind::fullMix ? " - full mix" : " - guitar");
    return lib.root().getChildFile ("bounces").getChildFile (juce::File::createLegalFileName (name) + ".wav");
}

juce::String Controller::bounce (BounceKind kind)
{
    if (! hasSong())
        return "Choose a song to bounce";
    if (isBouncing())
        return "A bounce is already running";
    if (recorder.isArmed())
        return "Stop recording to bounce";

    // What is in memory is newer than what is on disk; what is not loaded yet is read on the bounce's thread.
    const bool full = kind == BounceKind::fullMix;
    Bouncer::Request request;
    auto& source = request.source;
    source.take = host.session().take();
    request.takeOnDisk = source.take == nullptr && doc.edits().takeAvailable;
    if (source.take == nullptr && ! request.takeOnDisk && (! full || doc.song().stems.empty()))
        return full ? "Nothing to bounce: the song has no backing and no take" : "Record a take to bounce the guitar";
    source.stems = full ? host.session().stems().stems() : nullptr;
    request.stemsOnDisk = full && source.stems == nullptr && ! doc.song().stems.empty();

    source.guitarLevel = guitarLevel;
    source.backingLevel = backingLevel;
    for (int i = 0; i < (int) doc.song().stems.size(); ++i)
    {
        const auto mix = stemMix (i);
        source.stemGains.push_back (mix.mute ? 0.0f : mix.gain);
    }
    for (const auto& slot : doc.data().slots)
        if (const auto* tone = slot.tone.empty() ? nullptr : lib.findTone (slot.tone))
            request.tones[slot.tone] = *tone;

    request.song = doc.song();
    request.data = doc.data();
    request.deviceRate = host.getSampleRate();
    request.target = bounceFile (kind);
    bouncer.start (std::move (request));
    sendChangeMessage();
    return {};
}

// --- backing ------------------------------------------------------------------------------------

void Controller::setMode (Mode newMode)
{
    if (newMode == currentMode)
        return;
    if (newMode != Mode::playback)
        setTakeRecording (false);       // the take is only recorded in playback
    currentMode = newMode;
    if (props != nullptr)
        props->setValue ("mode", currentMode == Mode::live ? 1 : currentMode == Mode::playback ? 2 : 0);
    applyBackingLevel();
    applyGuitarSource();

    // Live mode never loads the backing; practice and playback need it.
    if (currentMode != Mode::live && host.session().stems().stems() == nullptr)
        loadBackingAndTake();
    sendChangeMessage();
}

guitarrero::StemMix Controller::stemMix (int stemIndex) const
{
    if (stemIndex < 0 || stemIndex >= (int) doc.song().stems.size())
        return {};
    return doc.data().stemMix (doc.song().stems[(size_t) stemIndex].file);
}

void Controller::setStemMix (int stemIndex, guitarrero::StemMix mix)
{
    if (stemIndex < 0 || stemIndex >= (int) doc.song().stems.size())
        return;
    const auto& file = doc.song().stems[(size_t) stemIndex].file;
    doc.tweak ("stem " + std::to_string (stemIndex), [&file, mix] (guitarrero::SongUserData& data) { data.stems[file] = mix; });
    host.session().stems().setStemGain (stemIndex, mix.mute ? 0.0f : mix.gain);
}

std::uint32_t Controller::stemColour (int stemIndex) const
{
    if (stemIndex < 0 || stemIndex >= (int) doc.song().stems.size())
        return guitarrero::noColour;
    const auto chosen = stemMix (stemIndex).colour;
    return chosen != guitarrero::noColour ? chosen : doc.song().stems[(size_t) stemIndex].colour;
}

void Controller::setBackingFader (float gain)
{
    backingLevel = juce::jlimit (0.0f, 4.0f, gain);
    applyBackingLevel();
    levelsDirty = true;
}

void Controller::applyBackingLevel()
{
    // Live sends out the guitar alone, whatever the backing's fader says.
    host.session().stems().setLevel (currentMode == Mode::live ? 0.0f : backingLevel);
}

void Controller::applyStemMix()
{
    applyBackingLevel();
    for (int i = 0; i < (int) doc.song().stems.size(); ++i)
    {
        const auto mix = stemMix (i);
        host.session().stems().setStemGain (i, mix.mute ? 0.0f : mix.gain);
    }
}

void Controller::loadBackingAndTake()
{
    const int generation = ++loadGeneration;
    applyStemMix();

    // What is already in memory is newer than what is on disk, which may still be being written.
    const bool wantStems = currentMode != Mode::live && ! doc.song().stems.empty();
    const bool wantTake = doc.edits().takeAvailable && host.session().take() == nullptr;
    std::vector<std::string> wantClips;
    for (const auto& group : doc.edits().takes.groups)
        for (const auto& file : group.takes)
            if (doc.edits().clips.find (file) == doc.edits().clips.end())
                wantClips.push_back (file);

    stemsLoading = wantStems;
    if (! wantStems && ! wantTake && wantClips.empty())
        return;

    store.load (doc.song(), { wantStems, wantTake, wantClips }, [this, generation, wantStems] (SongStore::Loaded loaded)
    {
        if (generation != loadGeneration)
            return;     // another song was chosen while this one was loading

        if (wantStems)
            host.session().stems().setStems (loaded.stems);
        if (loaded.take != nullptr && ! recorder.isArmed() && host.session().take() == nullptr)
            host.session().setTake (loaded.take);
        for (const auto& [file, clip] : loaded.clips)
            if (doc.edits().clips.find (file) == doc.edits().clips.end())
            {
                doc.edits().clips[file] = clip;
                doc.edits().peaks[file] = loaded.peaks[file];
            }
        stemsLoading = false;
        sendChangeMessage();
    });
}

// --- program change --------------------------------------------------------------------------------

void Controller::handleProgramChange (int channel, int program)
{
    if (host.getClickChannel() >= 0)
        host.clickMeter().arm();

    const int index = remote.programChange (channel, program);
    if (index < 0)
        return;
    launchedIndex.store (index);
    triggerAsyncUpdate();
}

void Controller::handleAsyncUpdate()
{
    // A program change launched a song on the MIDI thread; catch the interface up.
    const int index = launchedIndex.exchange (-1);
    const auto songs = songList();
    if (index < 0 || index >= (int) songs.size())
        return;

    currentIndex = index;
    loadSong (songs[(size_t) index], true);
}

void Controller::audioStarted()
{
    rig.applyToDevice();

    // The device may run at another sample rate than the chains were built for, and the
    // chains built before it started have no amp captures or cabinets: they only load now.
    if (chains.isStale (chainTarget()))
    {
        chains.clear();
        pushSongToSession (false);
        rebuildLaunchList();
    }
    sendChangeMessage();
}

// --- undo and save -------------------------------------------------------------------------------------

bool Controller::undo()
{
    if (! canUndo())
        return false;
    restoreState (doc.edits().history.undo (doc.state()));
    return true;
}

bool Controller::redo()
{
    if (! canRedo())
        return false;
    restoreState (doc.edits().history.redo (doc.state()));
    return true;
}

void Controller::restoreState (guitarrero::SongState state)
{
    doc.restore (std::move (state));
    pushSongToSession (false);
    applyStemMix();
    if (! doc.data().switches.empty())
        host.session().selectSlot (guitarrero::slotAt (doc.data().switches, juce::jmax (0.0, position())));
    rebuildLaunchList();
    sendChangeMessage();
}

bool Controller::hasUnsavedChanges() const
{
    return doc.edits().dirty() || levelsDirty || ! editedTones.empty() || store.anyParkedUnsaved();
}

void Controller::save()
{
    saveLevels();

    for (const auto& id : editedTones)
        if (const auto* tone = lib.findTone (id))
            lib.saveTone (*tone);
    editedTones.clear();

    // A take being recorded is left out until it is finished.
    auto edits = doc.close();
    const bool takeWaits = recorder.isArmed() && edits.takeDirty;
    edits.takeDirty = edits.takeDirty && ! takeWaits;
    store.write (doc.song().id, edits);
    edits.takeDirty = edits.takeDirty || takeWaits;
    doc.open (doc.imported(), std::move (edits));
    store.writeParked();

    if (auditionId.empty())
        pushSongToSession (false);
    rebuildLaunchList();
    if (onSaved)
        onSaved();
    sendChangeMessage();
}

// --- housekeeping ----------------------------------------------------------------------------------------

void Controller::timerCallback()
{
    const bool playing = isPlaying();
    const double beat = position();

    if (playing)
        recorder.reached (beat);

    // A take is finished and saved when the song stops.
    if (recorder.isArmed() && wasPlaying && ! playing)
    {
        finishTake();
        sendChangeMessage();
    }

    if (playing != wasPlaying)
    {
        wasPlaying = playing;
        sendChangeMessage();
    }

    // Something else may have changed the library folder: the tone server taking
    // in another device's edits, the plugin, the prep tool. Not while there are
    // unsaved edits here, and not in the middle of a pass.
    if (++ticksUntilFolderCheck >= 2 * ticksPerSecond)
    {
        ticksUntilFolderCheck = 0;
        if (! hasUnsavedChanges() && ! recorder.isArmed() && lib.changedOutside())
            reloadLibrary();
    }
}
