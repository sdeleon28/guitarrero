#include "Controller.h"

using guitarrero::ToneRack;

namespace
{
    constexpr int ticksPerSecond = 30;
    constexpr int saveDelayTicks = ticksPerSecond;     // edits are written a second after the last one

    std::string toStd (const juce::String& s) { return s.toStdString(); }
}

Controller::Controller (AudioHost& audioHost, Library& libraryToUse, juce::PropertiesFile* settingsFile)
    : host (audioHost), lib (libraryToUse), props (settingsFile)
{
    lib.scan();
    lib.installPresets();

    if (props != nullptr)
    {
        currentMode = props->getIntValue ("mode", 0) == 1 ? Mode::live : Mode::practice;
        trim = (float) props->getDoubleValue ("inputTrim", 0.5);
        channelMask.store ((std::uint32_t) props->getIntValue ("programChannels", 0));
        launchDelay.store (props->getDoubleValue ("launchDelayMs", 0.0));
        recorder.setGrid (props->getDoubleValue ("recordGrid", 1.0));
        setlistId = toStd (props->getValue ("setlist"));
        expressionCc.store (props->getIntValue ("expressionController", 11));
    }

    if (lib.findSetlist (setlistId) == nullptr)
        setlistId.clear();

    host.session().rack().setInputTrim (trim);
    loadLevels();
    host.onProgramChange = [this] (int channel, int program) { handleProgramChange (channel, program); };
    host.onController = [this] (int channel, int controller, int value) { handleController (channel, controller, value); };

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
    stopTimer();
    cancelPendingUpdate();
    host.onProgramChange = nullptr;
    host.onController = nullptr;
    finishRecordingPass();
    finishTake();
    flushSongData();
    background.removeAllJobs (true, 5000);
    masterReference.clear();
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
        if (songs[(size_t) i]->id == currentSong.id)
            index = i;
    if (currentIndex >= 0 && currentIndex < (int) songs.size() && songs[(size_t) currentIndex]->id == currentSong.id)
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
    flushSongData();
    const std::string songId = currentSong.id;
    lib.scan();
    lib.installPresets();
    if (lib.findSetlist (setlistId) == nullptr)
        setlistId.clear();
    loadLevels();
    dropChains();       // tones may have changed on disk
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
        currentSong = *songs[(size_t) currentIndex];
        currentData = lib.loadUserData (currentSong.id);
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
    flushSongData();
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

guitarrero::SongUserData Controller::loadJamData() const
{
    guitarrero::SongUserData data;
    if (props != nullptr)
        guitarrero::parseSongUserData (toStd (props->getValue ("freePlay")), data);

    // Nothing chosen yet: start on a board that covers the usual ground, or failing that the first tones there are.
    if (data.slots.empty())
    {
        if (const auto* board = lib.findBoard ("metalcore-board"))
            data.slots = board->slots;
        else
            for (int i = 0; i < slotCount() && i < (int) lib.tones().size(); ++i)
                data.slots.push_back ({ lib.tones()[(size_t) i].id, 1.0f });
    }
    return data;
}

void Controller::loadSong (const guitarrero::Song* songToLoad, bool alreadyInSession)
{
    finishRecordingPass();
    recordArmed = false;
    finishTake();
    flushSongData();
    auditionId.clear();

    if (songToLoad != nullptr)
    {
        currentSong = *songToLoad;
        currentData = lib.loadUserData (currentSong.id);

        // A song that has never been set up starts with the player's usual tones.
        if (currentData.slots.empty())
            currentData.slots = loadJamData().slots;
    }
    else
    {
        currentSong = guitarrero::Song();
        currentSong.title = "Free play";
        currentData = loadJamData();
    }

    if (props != nullptr)
        props->setValue ("song", juce::String (currentSong.id));

    if (! alreadyInSession)
        host.session().loadSong (prepare (currentSong, currentData));

    host.session().setGuitarSource (guitarrero::Session::GuitarSource::live);
    refreshModTargets();
    lastFinishedCount = host.session().transport().finishedCount();
    loadBackingAndTake();
    sendChangeMessage();
}

namespace
{
    /// What decides whether a tone needs a new chain: its blocks and what its LFOs move, not their settings.
    std::string shapeOf (const guitarrero::Tone& tone)
    {
        std::string shape;
        for (const auto& block : tone.chain)
        {
            shape += block.id + ":" + block.type + ":" + block.choice;
            for (const auto& target : block.targets)
                shape += ">" + target;      // what an LFO moves is wired into the chain
            shape += "|";
        }
        return shape;
    }
}

std::shared_ptr<guitarrero::Chain> Controller::chainFor (const guitarrero::Tone& tone, const std::string& use)
{
    const double rate = host.getSampleRate();
    if (std::abs (rate - chainRate) > 0.5)
    {
        chains.clear();     // chains are built for a sample rate
        chainRate = rate;
    }

    auto& cached = chains[tone.id + "#" + use];
    const std::string shape = shapeOf (tone);
    if (cached.chain == nullptr || cached.shape != shape)
    {
        // Blocks that are the same as before carry over, tails and all.
        cached.chain = guitarrero::Chain::build (tone, host.resources(), rate, cached.chain);
        cached.shape = shape;
    }
    return cached.chain;
}

void Controller::dropChains()
{
    chains.clear();
}

std::shared_ptr<const guitarrero::PreparedSong> Controller::prepare (const guitarrero::Song& song, const guitarrero::SongUserData& data)
{
    // A tone used in two slots of one song needs a chain for each.
    std::map<std::string, int> uses;
    return guitarrero::prepareSong (song, data,
                                 [this] (const std::string& id) { return lib.findTone (id); },
                                 [this, &uses] (const guitarrero::Tone& tone, int) { return chainFor (tone, std::to_string (uses[tone.id]++)); });
}

void Controller::pushSongToSession (bool reload)
{
    const auto prepared = prepare (currentSong, currentData);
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

void Controller::editSongData (const std::function<void (guitarrero::SongUserData&)>& edit)
{
    edit (currentData);
    dataDirty = true;
    saveSongDataSoon();
    pushSongToSession (false);
    applyStemMix();
    sendChangeMessage();
}

void Controller::saveSongDataSoon()
{
    saveCountdown = saveDelayTicks;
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

void Controller::flushSongData()
{
    saveCountdown = 0;
    saveLevels();
    if (! dataDirty)
        return;
    dataDirty = false;

    if (hasSong())
        lib.saveUserData (currentSong.id, currentData);
    else if (props != nullptr)
        props->setValue ("freePlay", juce::String (guitarrero::toJson (currentData)));

    // Tones edited by hand were only changed in memory; write them out now, and
    // let the song's automation and the program change list take up their new values.
    for (const auto& tone : lib.tones())
        lib.saveTone (tone);

    if (auditionId.empty())
        pushSongToSession (false);
    rebuildLaunchList();
    if (onSaved)
        onSaved();
}

int Controller::programFor (int indexInList) const
{
    const juce::ScopedLock sl (launchLock);
    if (launchList == nullptr || indexInList < 0 || indexInList >= (int) launchList->programs.size())
        return 0;
    if (launchList->programs[(size_t) indexInList] > 0)
        return launchList->programs[(size_t) indexInList];

    // Its place in the list, unless another song has claimed that number for itself.
    return guitarrero::songForProgram (launchList->programs, indexInList + 1) == indexInList ? indexInList + 1 : 0;
}

void Controller::rebuildLaunchList()
{
    auto list = std::make_shared<LaunchList>();
    const auto jamSlots = loadJamData().slots;

    for (const auto* song : songList())
    {
        guitarrero::SongUserData data = song->id == currentSong.id ? currentData : lib.loadUserData (song->id);
        if (data.slots.empty())
            data.slots = jamSlots;
        list->songs.push_back (prepare (*song, data));
        list->programs.push_back (guitarrero::programChangeOf (*song, data));
        list->bpms.push_back (song->bpm);
    }

    const juce::ScopedLock sl (launchLock);
    launchList = std::move (list);
}

// --- transport ----------------------------------------------------------------------

bool Controller::isPlaying() const noexcept     { return host.session().transport().isPlaying(); }
double Controller::position() const noexcept    { return host.session().transport().position(); }

void Controller::togglePlay()
{
    if (isPlaying())
        stop();
    else if (hasSong())
        host.session().transport().play();
}

void Controller::play (double fromBeat)
{
    if (hasSong())
        host.session().transport().play (fromBeat);
}

void Controller::stop()
{
    host.session().transport().stop();
}

void Controller::padTapped (double beat)
{
    if (! hasSong())
        return;
    if (isPlaying())
        host.session().transport().seek (beat);
    else
        host.session().transport().play (beat);
}

guitarrero::BeatRange Controller::loop() const noexcept   { return host.session().transport().loop(); }
bool Controller::isLoopEnabled() const noexcept        { return host.session().transport().isLoopEnabled(); }

void Controller::setLoop (guitarrero::BeatRange range)
{
    host.session().transport().setLoop (range);
    host.session().transport().setLoopEnabled (! range.isEmpty());
}

void Controller::setLoopEnabled (bool enabled)
{
    host.session().transport().setLoopEnabled (enabled);
}

bool Controller::giveLoopTo (int slot)
{
    const auto range = loop();
    if (! isLoopEnabled() || range.isEmpty() || isRecording() || (slot != guitarrero::silentSlot && slotTone (slot) == nullptr))
        return false;

    editSongData ([&] (guitarrero::SongUserData& data) { data.switches = guitarrero::giveStretchTo (data.switches, range, slot); });

    // Standing inside the loop, the tone (or the silence) is heard at once rather than at the next play.
    if (range.contains (position()) && ! currentData.switches.empty())
        host.session().selectSlot (guitarrero::slotAt (currentData.switches, position()));
    return true;
}

bool Controller::loopPlays (int slot) const
{
    const auto range = loop();
    return isLoopEnabled() && ! range.isEmpty() && guitarrero::slotsIn (currentData.switches, range) == std::vector<int> { slot };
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

bool Controller::fadeLoop (Fade fade)
{
    const auto range = loop();
    if (! isLoopEnabled() || range.isEmpty() || isRecording())
        return false;

    const auto [from, to] = fadeEnds (fade);
    editSongData ([&] (guitarrero::SongUserData& data) { data.volume = guitarrero::fadeStretch (data.volume, range, from, to); });
    return true;
}

bool Controller::loopFades (Fade fade) const
{
    const auto range = loop();
    const auto [from, to] = fadeEnds (fade);
    return isLoopEnabled() && guitarrero::fadesAcross (currentData.volume, range, from, to);
}

guitarrero::BeatRange Controller::levelStretchFor (guitarrero::BeatRange pad) const noexcept
{
    const auto range = loop();
    constexpr double near = 1.0e-6;
    if (isLoopEnabled() && ! range.isEmpty() && pad.start >= range.start - near && pad.end <= range.end + near)
        return range;
    return pad;
}

float Controller::volumeAt (guitarrero::BeatRange range) const noexcept
{
    return guitarrero::valueAt (currentData.volume, range.start, guitarrero::fullVolume, false);
}

bool Controller::setVolumeAcross (guitarrero::BeatRange range, float position)
{
    if (! hasSong() || range.isEmpty() || isRecording())
        return false;
    position = juce::jlimit (0.0f, guitarrero::fullVolume, position);
    editSongData ([&] (guitarrero::SongUserData& data) { data.volume = guitarrero::fadeStretch (data.volume, range, position, position); });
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
    if (recorder.isRecording() && slot != ToneRack::noSlot)
        recorder.switchedTo (slot, position());
    sendChangeMessage();
}

const guitarrero::Tone* Controller::slotTone (int slot) const
{
    if (slot < 0 || slot >= (int) currentData.slots.size() || currentData.slots[(size_t) slot].tone.empty())
        return nullptr;
    return lib.findTone (currentData.slots[(size_t) slot].tone);
}

bool Controller::moveSlot (int from, int to)
{
    if (from == to || to < 0 || to >= slotCount() || isRecording() || slotTone (from) == nullptr)
        return false;

    const int live = liveSlot();
    editSongData ([&] (guitarrero::SongUserData& data) { guitarrero::swapSlots (data, from, to); });
    if (live == from || live == to)
        host.session().selectSlot (live == from ? to : from);
    return true;
}

bool Controller::duplicateSlot (int from, int to)
{
    if (from == to || to < 0 || to >= slotCount() || isRecording() || slotTone (from) == nullptr)
        return false;

    const auto copyId = lib.duplicateTone (slotTone (from)->id);
    if (copyId.empty())
        return false;
    libraryEdited();
    editSongData ([&] (guitarrero::SongUserData& data) { guitarrero::copySlot (data, from, to, copyId); });
    return true;
}

bool Controller::removeSlot (int slot)
{
    if (isRecording() || slot < 0 || slot >= (int) currentData.slots.size() || currentData.slots[(size_t) slot].tone.empty())
        return false;

    // The session puts what the song now plays where it is live as the slot empties: silence, inside its bars.
    editSongData ([&] (guitarrero::SongUserData& data) { guitarrero::clearSlot (data, slot); });
    return true;
}

void Controller::assignTone (int slot, const std::string& toneId)
{
    if (slot < 0 || slot >= slotCount())
        return;
    editSongData ([&] (guitarrero::SongUserData& data)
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
    return slot >= 0 && slot < (int) currentData.slots.size() ? currentData.slots[(size_t) slot].fader : 1.0f;
}

void Controller::setSlotFader (int slot, float gain)
{
    if (slot < 0 || slot >= (int) currentData.slots.size())
        return;
    // Straight to the rack for a smooth move; the song is saved shortly after.
    currentData.slots[(size_t) slot].fader = gain;
    host.session().rack().setFader (slot, gain);
    dataDirty = true;
    saveSongDataSoon();
}

void Controller::setGuitarFader (float gain)
{
    guitarLevel = juce::jlimit (0.0f, 4.0f, gain);
    host.session().rack().setLevel (guitarLevel);
    levelsDirty = true;
    saveSongDataSoon();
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

    if (recorder.isRecording())
    {
        // Captured as automation of this song; the tone itself is left as it is.
        recorder.paramMoved (slot, key, value, position());
        if (const auto chain = slotChain (slot))
        {
            int block = 0, param = 0;
            if (chain->resolve (key, block, param))
            {
                chain->setHeld (block, param, true);
                chain->setParam (block, param, value);
            }
        }
        return;
    }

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

    const bool reshaped = shapeOf (before) != shapeOf (after);
    if (reshaped)
    {
        // Blocks were added, removed, moved or changed variant: the tone needs
        // new chains wherever it plays, here and in the songs a program change
        // can launch.
        for (auto& [key, cached] : chains)
            if (key.rfind (toneId + "#", 0) == 0)
                chainFor (after, key.substr (toneId.size() + 1));
        pushSongToSession (false);
        rebuildLaunchList();
    }
    else
    {
        // Only settings changed: every chain of this tone takes them up as they are.
        for (auto& [key, cached] : chains)
        {
            if (key.rfind (toneId + "#", 0) != 0 || cached.chain == nullptr)
                continue;
            for (const auto& block : after.chain)
            {
                cached.chain->set (guitarrero::makeKey (block.id, "on"), block.on ? 1.0f : 0.0f);
                for (const auto& [param, value] : block.params)
                    cached.chain->set (guitarrero::makeKey (block.id, param), value);
            }
        }
    }

    refreshModTargets();

    // Written to disk a moment later.
    dataDirty = true;
    saveSongDataSoon();
    if (reshaped || before.name != after.name || before.mod.control != after.mod.control)
        sendChangeMessage();
}

void Controller::deleteTone (const std::string& toneId)
{
    if (auditionId == toneId)
        endAudition();
    lib.deleteTone (toneId);
    for (auto it = chains.begin(); it != chains.end();)
        it = it->first.rfind (toneId + "#", 0) == 0 ? chains.erase (it) : std::next (it);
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
    const auto it = chains.find (auditionId + "#audition");
    return ! auditionId.empty() && it != chains.end() ? it->second.chain : nullptr;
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
    const auto id = lib.createBoard (name.toStdString(), currentData.slots);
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
    editSongData ([&slots] (guitarrero::SongUserData& data)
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
    auto targets = std::make_shared<ModTargets>();
    for (int slot = 0; slot < slotCount(); ++slot)
    {
        // The slot an auditioned tone borrowed answers to that tone's mod control.
        const bool auditioned = ! auditionId.empty() && slot == auditionSlot;
        const auto* tone = auditioned ? lib.findTone (auditionId) : slotTone (slot);
        const auto chain = slotChain (slot);
        auto& target = targets->slots[(size_t) slot];
        if (tone == nullptr || chain == nullptr || ! tone->mod.isSet()
            || ! chain->resolve (tone->mod.control, target.block, target.param) || target.param == guitarrero::Chain::switchIndex)
            continue;
        target.chain = chain;
        target.key = tone->mod.control;
        target.range = tone->mod;
    }

    const juce::ScopedLock sl (modLock);
    modTargets = std::move (targets);
}

Controller::Mod Controller::mod (int slot) const
{
    Mod result;
    if (slot < 0 || slot >= slotCount())
        return result;

    std::shared_ptr<const ModTargets> targets;
    {
        const juce::ScopedLock sl (modLock);
        targets = modTargets;
    }
    if (targets == nullptr || targets->slots[(size_t) slot].chain == nullptr)
        return result;

    const auto& target = targets->slots[(size_t) slot];
    const auto& type = target.chain->blockType (target.block);
    const auto& spec = type.params[(size_t) target.param];
    const float value = target.chain->getParam (target.block, target.param);

    result.available = true;
    result.name = juce::String (type.name) + " " + spec.name;
    result.reading = juce::String (spec.text (value));
    result.position = target.range.positionOf (value);
    return result;
}

void Controller::setModPosition (int slot, float position)
{
    if (slot < 0 || slot >= slotCount())
        return;

    std::shared_ptr<const ModTargets> targets;
    {
        const juce::ScopedLock sl (modLock);
        targets = modTargets;
    }
    if (targets == nullptr || targets->slots[(size_t) slot].chain == nullptr)
        return;

    const auto& target = targets->slots[(size_t) slot];
    const float value = target.range.valueAt (position);

    // During a pass the move becomes automation of the song. Otherwise it is a
    // performance: heard now, and not written into the tone.
    if (recorder.isRecording())
        moveControl (slot, target.key, value);
    else
        target.chain->setParam (target.block, target.param, value);
}

void Controller::handleController (int /*channel*/, int controller, int value)
{
    lastCc.store (controller);
    lastCcValue.store (value);
    if (controller != expressionCc.load())
        return;

    std::shared_ptr<const ModTargets> targets;
    {
        const juce::ScopedLock sl (modLock);
        targets = modTargets;
    }
    const int slot = host.session().rack().liveSlot();
    if (targets == nullptr || slot < 0 || slot >= slotCount() || targets->slots[(size_t) slot].chain == nullptr)
        return;

    const auto& target = targets->slots[(size_t) slot];
    const float moved = target.range.valueAt ((float) value / 127.0f);
    target.chain->setParam (target.block, target.param, moved);

    // A recording pass notes it from the message thread, at the beat it happened on.
    pedalValue.store (moved);
    pedalBeat.store (position());
    pedalSlot.store (slot);
}

void Controller::setExpressionController (int controllerNumber)
{
    expressionCc.store (juce::jlimit (0, 127, controllerNumber));
    if (props != nullptr)
        props->setValue ("expressionController", expressionCc.load());
    sendChangeMessage();
}

juce::String Controller::lastControllerReceived() const
{
    const int controller = lastCc.load();
    return controller < 0 ? juce::String ("none yet") : "controller " + juce::String (controller) + " at " + juce::String (lastCcValue.load());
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

// --- recording automation ----------------------------------------------------------------

void Controller::setRecording (bool shouldRecord)
{
    if (shouldRecord == isRecording())
        return;

    if (shouldRecord)
    {
        if (! hasSong())
            return;
        setTakeRecording (false);
        recordArmed = true;     // the pass itself starts with playback, in the timer
    }
    else
    {
        recordArmed = false;
        finishRecordingPass();
    }
    sendChangeMessage();
}

void Controller::finishRecordingPass()
{
    if (! recorder.isRecording())
        return;

    const bool changed = recorder.finish (currentData, [this] (int slot, const std::string& key)
    {
        const auto* tone = slotTone (slot);
        return tone != nullptr ? tone->get (key, 0.5f) : 0.5f;
    });

    host.session().setSwitchPlayback (true);
    host.session().releaseAllControls();

    if (changed)
    {
        dataDirty = true;
        saveSongDataSoon();
        pushSongToSession (false);
    }
    sendChangeMessage();
}

void Controller::setRecordGrid (double beats)
{
    recorder.setGrid (beats);
    if (props != nullptr)
        props->setValue ("recordGrid", beats);
    sendChangeMessage();
}

void Controller::clearAutomation()
{
    editSongData ([] (guitarrero::SongUserData& data)
    {
        data.switches.clear();
        data.lanes.clear();
        data.volume.clear();
    });
}

// --- reference take -------------------------------------------------------------------------

void Controller::setTakeRecording (bool shouldRecord)
{
    if (shouldRecord == takeArmed)
        return;

    if (! shouldRecord)
    {
        finishTake();
        sendChangeMessage();
        return;
    }

    if (! hasSong())
        return;

    setRecording (false);
    auto& session = host.session();
    const double rate = host.getSampleRate();
    const auto needed = (size_t) ((currentSong.secondsAt (currentSong.lengthBeats) + 2.0) * rate);

    // Record over the existing take where it can be reused, so a section can be redone.
    auto take = session.take();
    if (take == nullptr || ! take->isFloat() || take->channels != 1 || std::abs (take->sampleRate - rate) > 0.5)
    {
        take = std::make_shared<guitarrero::AudioClip>();
        take->sampleRate = rate;
        take->pcmFloat.assign (needed, 0.0f);
    }
    else if (take->pcmFloat.size() < needed)
    {
        auto longer = std::make_shared<guitarrero::AudioClip> (*take);
        longer->pcmFloat.resize (needed, 0.0f);
        take = longer;
    }

    session.setGuitarSource (guitarrero::Session::GuitarSource::live);
    session.setTake (take);
    session.takeWasWritten();
    session.setTakeRecording (true);
    takeArmed = true;
    sendChangeMessage();
}

void Controller::finishTake()
{
    if (! takeArmed)
        return;
    takeArmed = false;

    auto& session = host.session();
    session.setTakeRecording (false);
    if (! session.takeWasWritten())
        return;

    takeAvailable = true;
    const auto take = session.take();
    const std::string songId = currentSong.id;
    Library* library = &lib;

    background.addJob ([take, songId, library]
    {
        // The audio thread may still be finishing the block it was writing.
        juce::Thread::sleep (100);
        const guitarrero::AudioClip copy = *take;
        library->saveTake (songId, copy);
    });
}

bool Controller::isPlayingTake() const noexcept
{
    return host.session().getGuitarSource() == guitarrero::Session::GuitarSource::take;
}

void Controller::setPlayingTake (bool shouldPlayTake)
{
    if (shouldPlayTake)
        setTakeRecording (false);
    host.session().setGuitarSource (shouldPlayTake && takeAvailable ? guitarrero::Session::GuitarSource::take
                                                                    : guitarrero::Session::GuitarSource::live);
    sendChangeMessage();
}

void Controller::deleteTake()
{
    setTakeRecording (false);
    setPlayingTake (false);
    host.session().setTake (nullptr);
    lib.deleteTake (currentSong.id);
    takeAvailable = false;
    sendChangeMessage();
}

// --- backing ------------------------------------------------------------------------------------

void Controller::setMode (Mode newMode)
{
    if (newMode == currentMode)
        return;
    currentMode = newMode;
    if (props != nullptr)
        props->setValue ("mode", currentMode == Mode::live ? 1 : 0);
    applyBackingLevel();

    // Live mode never loads the backing; practice needs it.
    if (currentMode == Mode::practice && host.session().stems().stems() == nullptr)
        loadBackingAndTake();
    sendChangeMessage();
}

guitarrero::StemMix Controller::stemMix (int stemIndex) const
{
    if (stemIndex < 0 || stemIndex >= (int) currentSong.stems.size())
        return {};
    return currentData.stemMix (currentSong.stems[(size_t) stemIndex].file);
}

void Controller::setStemMix (int stemIndex, guitarrero::StemMix mix)
{
    if (stemIndex < 0 || stemIndex >= (int) currentSong.stems.size())
        return;
    currentData.stems[currentSong.stems[(size_t) stemIndex].file] = mix;
    host.session().stems().setStemGain (stemIndex, mix.mute ? 0.0f : mix.gain);
    dataDirty = true;
    saveSongDataSoon();
}

std::uint32_t Controller::stemColour (int stemIndex) const
{
    if (stemIndex < 0 || stemIndex >= (int) currentSong.stems.size())
        return guitarrero::noColour;
    const auto chosen = stemMix (stemIndex).colour;
    return chosen != guitarrero::noColour ? chosen : currentSong.stems[(size_t) stemIndex].colour;
}

void Controller::setBackingFader (float gain)
{
    backingLevel = juce::jlimit (0.0f, 4.0f, gain);
    applyBackingLevel();
    levelsDirty = true;
    saveSongDataSoon();
}

void Controller::applyBackingLevel()
{
    // Live sends out the guitar alone, whatever the backing's fader says.
    host.session().stems().setLevel (currentMode == Mode::live ? 0.0f : backingLevel);
}

void Controller::applyStemMix()
{
    applyBackingLevel();
    for (int i = 0; i < (int) currentSong.stems.size(); ++i)
    {
        const auto mix = stemMix (i);
        host.session().stems().setStemGain (i, mix.mute ? 0.0f : mix.gain);
    }
}

void Controller::loadBackingAndTake()
{
    const int generation = ++loadGeneration;
    takeAvailable = lib.hasTake (currentSong.id);
    applyStemMix();

    const bool wantStems = currentMode == Mode::practice && ! currentSong.stems.empty();
    stemsLoading = wantStems;
    if (! wantStems && ! takeAvailable)
        return;

    const guitarrero::Song song = currentSong;
    Library* library = &lib;
    juce::WeakReference<Controller> weak (this);
    const bool wantTake = takeAvailable;

    background.addJob ([weak, library, song, generation, wantStems, wantTake]
    {
        auto stems = wantStems ? library->loadStems (song) : nullptr;
        auto take = wantTake ? library->loadTake (song.id) : nullptr;

        juce::MessageManager::callAsync ([weak, stems, take, generation, wantStems]
        {
            auto* self = weak.get();
            if (self == nullptr || generation != self->loadGeneration)
                return;     // another song was chosen while this one was loading

            if (wantStems)
                self->host.session().stems().setStems (stems);
            if (take != nullptr && ! self->takeArmed)
                self->host.session().setTake (take);
            self->stemsLoading = false;
            self->sendChangeMessage();
        });
    });
}

// --- program change --------------------------------------------------------------------------------

void Controller::handleProgramChange (int channel, int program)
{
    lastChannel.store (channel);
    lastProgram.store (program);
    if (host.getClickChannel() >= 0)
        host.clickMeter().arm();

    if (! guitarrero::listensToChannel (channelMask.load(), channel))
        return;

    auto& session = host.session();
    if (program == 0)
    {
        session.transport().stop();
        return;
    }

    std::shared_ptr<const LaunchList> list;
    {
        const juce::ScopedLock sl (launchLock);
        list = launchList;
    }
    if (list == nullptr)
        return;

    const int index = guitarrero::songForProgram (list->programs, program);
    if (index < 0)
        return;

    // The band's first beat falls a known time from the program change. After it, count in for
    // that long; before it, because the program change took a while to get here, start that far in.
    const double bpm = list->bpms[(size_t) index];
    session.loadSong (list->songs[(size_t) index]);
    session.transport().play (-launchDelay.load() / 1000.0 * bpm / 60.0);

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

void Controller::setProgramChannels (std::uint32_t mask)
{
    channelMask.store (mask & 0xffffu);
    if (props != nullptr)
        props->setValue ("programChannels", (int) (mask & 0xffffu));
    sendChangeMessage();
}

void Controller::setLaunchDelayMs (double ms)
{
    launchDelay.store (juce::jlimit (-5000.0, 10000.0, ms));
    if (props != nullptr)
        props->setValue ("launchDelayMs", launchDelay.load());
    sendChangeMessage();
}

juce::String Controller::lastProgramChange() const
{
    const int program = lastProgram.load();
    if (program < 0)
        return "none yet";
    return "program " + juce::String (program) + " on channel " + juce::String (lastChannel.load());
}

// --- device settings -----------------------------------------------------------------------------------

void Controller::setInputTrim (float value)
{
    trim = juce::jlimit (0.0f, 1.0f, value);
    host.session().rack().setInputTrim (trim);
    if (props != nullptr)
        props->setValue ("inputTrim", trim);
}

void Controller::setGuitarChannel (int index)
{
    // Whatever is on the newly chosen input is unknown: stay silent until the player unmutes.
    if (juce::jmax (0, index) != host.getInputChannel())
        host.setMuted (true);
    host.setInputChannel (juce::jmax (0, index));
    if (props != nullptr)
        props->setValue ("guitarChannel", juce::jmax (0, index));
    sendChangeMessage();
}

void Controller::setClickChannel (int index)
{
    host.setClickChannel (index);
    if (props != nullptr)
        props->setValue ("clickChannel", index);
    sendChangeMessage();
}

void Controller::setBufferSize (int samples)
{
    host.setBufferSize (samples);
    if (props != nullptr)
        props->setValue ("bufferSize", samples);
    sendChangeMessage();
}

void Controller::setInputDevice (const juce::String& id)
{
    host.selectInputDevice (id);
    if (props != nullptr)
        props->setValue ("inputDevice", id);
    sendChangeMessage();
}

void Controller::audioStarted()
{
    if (props != nullptr)
    {
        host.setInputChannel (props->getIntValue ("guitarChannel", 0));
        host.setClickChannel (props->getIntValue ("clickChannel", -1));
        const int buffer = props->getIntValue ("bufferSize", AudioHost::preferredBufferSize);
        if (buffer != host.getBufferSize())
            host.setBufferSize (buffer);
    }
    host.session().rack().setInputTrim (trim);

    // The device may run at another sample rate than the chains were built for.
    if (std::abs (host.getSampleRate() - chainRate) > 0.5)
    {
        dropChains();
        pushSongToSession (false);
        rebuildLaunchList();
    }
    sendChangeMessage();
}

// --- housekeeping ----------------------------------------------------------------------------------------

void Controller::timerCallback()
{
    const bool playing = isPlaying();
    const double beat = position();

    // Recording passes follow playback: one pass per continuous stretch.
    if (recorder.isRecording() && ! recorder.tick (beat, playing))
    {
        finishRecordingPass();
        if (! playing)
        {
            recordArmed = false;
            sendChangeMessage();
        }
    }
    if (recordArmed && playing && ! recorder.isRecording())
    {
        recorder.start (beat, juce::jmax (0, liveSlot()));
        host.session().setSwitchPlayback (false);
        sendChangeMessage();
    }

    // An expression pedal moved during a pass: note it as automation.
    if (const int slot = pedalSlot.exchange (-1); slot >= 0 && recorder.isRecording())
    {
        std::shared_ptr<const ModTargets> targets;
        {
            const juce::ScopedLock sl (modLock);
            targets = modTargets;
        }
        if (targets != nullptr && targets->slots[(size_t) slot].chain != nullptr)
        {
            const auto& target = targets->slots[(size_t) slot];
            recorder.paramMoved (slot, target.key, pedalValue.load(), pedalBeat.load());
            target.chain->setHeld (target.block, target.param, true);
        }
    }

    // A take is finished and saved when the song stops.
    if (takeArmed && wasPlaying && ! playing)
    {
        finishTake();
        sendChangeMessage();
    }

    // When a song plays through to its end, line up the next one.
    const int finished = host.session().transport().finishedCount();
    if (finished != lastFinishedCount)
    {
        lastFinishedCount = finished;
        if (currentIndex >= 0 && currentIndex + 1 < (int) songList().size())
            selectSong (currentIndex + 1);
    }

    if (playing != wasPlaying)
    {
        wasPlaying = playing;
        sendChangeMessage();
    }

    if (saveCountdown > 0 && --saveCountdown == 0)
        flushSongData();

    // Something else may have changed the library folder: the tone server taking
    // in another device's edits, the plugin, the prep tool. Not while there are
    // unsaved edits here, and not in the middle of a pass.
    if (++ticksUntilFolderCheck >= 2 * ticksPerSecond)
    {
        ticksUntilFolderCheck = 0;
        if (! dataDirty && ! levelsDirty && ! recorder.isRecording() && ! takeArmed && lib.changedOutside())
            reloadLibrary();
    }
}
