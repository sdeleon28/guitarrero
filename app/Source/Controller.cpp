#include "Controller.h"

#include "guitarrero/Bounce.h"
#include <cctype>

using guitarrero::ToneRack;

namespace
{
    constexpr int ticksPerSecond = 30;
    constexpr size_t maxUndoSteps = 200;
    constexpr size_t maxTakesInHistory = 8;            // reference takes the steps hold, each a whole song of audio
    constexpr juce::uint32 stepMergeMs = 1500;         // a fader moved again within this is still the same step
    constexpr int maxLoopTakes = 16;                   // takes kept from one recording round a loop
    constexpr double loopTakeSeconds = 6.0 * 60.0;     // and at most this much audio among them

    std::string toStd (const juce::String& s) { return s.toStdString(); }

    /// Writes a stereo bounce as a 24-bit WAV file, through a file beside it so a half written one is never left.
    bool writeWav (const juce::File& target, const guitarrero::Bounced& bounced)
    {
        target.getParentDirectory().createDirectory();
        const auto temp = target.getSiblingFile ("." + target.getFileName() + ".part");
        temp.deleteFile();
        {
            std::unique_ptr<juce::OutputStream> stream (temp.createOutputStream());
            if (stream == nullptr)
                return false;
            juce::WavAudioFormat wav;
            const auto options = juce::AudioFormatWriterOptions().withSampleRate (bounced.sampleRate).withNumChannels (2).withBitsPerSample (24);
            auto writer = wav.createWriterFor (stream, options);
            if (writer == nullptr)
                return false;
            const float* channels[] = { bounced.left.data(), bounced.right.data() };
            if (! writer->writeFromFloatArrays (channels, 2, (int) bounced.left.size()))
            {
                writer.reset();
                temp.deleteFile();
                return false;
            }
        }
        target.deleteFile();
        return temp.moveFileTo (target);
    }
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
        trim = (float) props->getDoubleValue ("inputTrim", 0.5);
        channelMask.store ((std::uint32_t) props->getIntValue ("programChannels", 0));
        launchDelay.store (props->getDoubleValue ("launchDelayMs", 0.0));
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
    bounceCancelled.store (true);
    bouncer.removeAllJobs (true, 20000);
    stopTimer();
    cancelPendingUpdate();
    host.onProgramChange = nullptr;
    host.onController = nullptr;
    finishTake();

    // What was not saved is left unsaved: the app asks before quitting. Takes still waiting to be written are written: they cannot be recorded again.
    for (int waited = 0; background.getNumJobs() > 0 && waited < 20000; waited += 10)
        juce::Thread::sleep (10);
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
    const std::string songId = currentSong.id;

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
        importedSong = *songs[(size_t) currentIndex];
        currentSong = importedSong;
        if (! dataDirty)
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
    finishTake();
    parkCurrentSong();
    auditionId.clear();

    if (songToLoad != nullptr)
        importedSong = *songToLoad;
    else
    {
        importedSong = guitarrero::Song();
        importedSong.title = "Free play";
    }
    currentSong = importedSong;

    // A song left with edits not saved comes back as it was left.
    std::shared_ptr<guitarrero::AudioClip> keptTake;
    if (unparkSong (currentSong.id))
    {
        keptTake = host.session().take();
    }
    else if (songToLoad != nullptr)
    {
        currentData = lib.loadUserData (currentSong.id);

        // A song that has never been set up starts with the player's usual tones.
        if (currentData.slots.empty())
            currentData.slots = loadJamData().slots;
        songTakes = lib.loadTakeGroups (currentSong.id);
        for (const auto& file : lib.takeClipFiles (currentSong.id))
            knownClips.insert (file);       // takes a save could not delete then go with the next one
        takeAvailable = lib.hasTake (currentSong.id);
    }
    else
    {
        currentData = loadJamData();
        takeAvailable = false;
    }

    if (props != nullptr)
        props->setValue ("song", juce::String (currentSong.id));

    currentSong = guitarrero::withStructure (importedSong, currentData);
    if (! alreadyInSession)
        host.session().loadSong (prepare (currentSong, currentData));
    if (keptTake != nullptr)
        host.session().setTake (keptTake);     // loading the song took it out
    currentRange = {};      // loading a song into the session clears the transport's loop
    loopOn = false;

    applyGuitarSource();
    refreshModTargets();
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
    const bool assets = host.hasAssets();
    if (std::abs (rate - chainRate) > 0.5 || assets != chainAssets)
    {
        chains.clear();     // chains are built for a sample rate, and with the captures and cabinets once they are there
        chainRate = rate;
        chainAssets = assets;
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
    return guitarrero::prepareSong (guitarrero::withStructure (song, data), data,
                                 [this] (const std::string& id) { return lib.findTone (id); },
                                 [this, &uses] (const guitarrero::Tone& tone, int) { return chainFor (tone, std::to_string (uses[tone.id]++)); });
}

void Controller::layOutSong()
{
    currentSong = guitarrero::withStructure (importedSong, currentData);
    if (hasRange() && currentRange.end > currentSong.lengthBeats)
    {
        currentRange.end = currentSong.lengthBeats;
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
    checkpoint();
    edit (currentData);
    dataDirty = true;
    pushSongToSession (false);
    applyStemMix();
    sendChangeMessage();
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
        const auto kept = parked.find (song->id);
        guitarrero::SongUserData data = song->id == currentSong.id ? currentData
                                      : kept != parked.end() ? kept->second.state.data
                                                             : lib.loadUserData (song->id);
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
    else if (! hasSong())
        return;
    else if (takeArmed)
    {
        // A recording starts at the range, or at the bar the playhead is in.
        const double bar = currentSong.beatsPerBar();
        const double here = position() >= currentSong.lengthBeats ? 0.0 : juce::jmax (0.0, position());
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
    if (takeArmed)
        startTakeFrom (fromBeat);
    else
        host.session().transport().play (fromBeat);
}

void Controller::startTakeFrom (double beat)
{
    beat = juce::jlimit (0.0, currentSong.lengthBeats, beat);
    setRecordWindow (hasRange() ? currentRange : guitarrero::BeatRange { beat, std::numeric_limits<double>::infinity() });
    host.session().setCountInClick (true);
    host.session().transport().play (beat - countInBars * currentSong.beatsPerBar());
}

void Controller::setRecordWindow (guitarrero::BeatRange window)
{
    recordWindow = window;
    recordReach = window.start;
    host.session().setTakeWindow (window);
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
    if (takeArmed && ! hasRange() && beat < recordWindow.start)
        setRecordWindow ({ beat, recordWindow.end });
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
        range.start = juce::jlimit (0.0, currentSong.lengthBeats, range.start);
        range.end = juce::jlimit (range.start, currentSong.lengthBeats, range.end);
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

    editSongData ([&] (guitarrero::SongUserData& data) { data.switches = guitarrero::giveStretchTo (data.switches, range, slot); });

    // Standing inside the loop, the tone (or the silence) is heard at once rather than at the next play.
    if (range.contains (position()) && ! currentData.switches.empty())
        host.session().selectSlot (guitarrero::slotAt (currentData.switches, position()));
    return true;
}

bool Controller::rangePlays (int slot) const
{
    return hasRange() && guitarrero::slotsIn (currentData.switches, currentRange) == std::vector<int> { slot };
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
    editSongData ([&] (guitarrero::SongUserData& data) { data.volume = guitarrero::fadeStretch (data.volume, range, from, to); });
    return true;
}

bool Controller::rangeFades (Fade fade) const
{
    const auto [from, to] = fadeEnds (fade);
    return hasRange() && guitarrero::fadesAcross (currentData.volume, currentRange, from, to);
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
    return guitarrero::valueAt (currentData.volume, range.start, guitarrero::fullVolume, false);
}

guitarrero::BeatRange Controller::copyRangeTo (double beat)
{
    const auto range = currentRange;
    if (! hasSong() || range.isEmpty() || takeArmed || beat < 0.0 || std::abs (beat - range.start) < 1.0e-9)
        return {};
    const guitarrero::BeatRange target { beat, std::min (beat + (range.end - range.start), currentSong.lengthBeats) };
    if (target.isEmpty())
        return {};
    const guitarrero::BeatRange from { range.start, range.start + (target.end - target.start) };
    const UndoStep step (*this);

    // Loop takes where the copy lands are settled as they sound, as recording over them would be.
    commitTakes (target);

    editSongData ([&] (guitarrero::SongUserData& data)
    {
        guitarrero::copyStretch (data, from, target.start, [this] (const guitarrero::AutomationLane& lane)
        {
            const auto* tone = slotTone (lane.slot);
            return tone != nullptr ? tone->get (lane.param) : 0.0f;
        });
    });

    // The take is copied into a copy of it, which then takes the place of the one being played.
    const auto current = host.session().take();
    if (current != nullptr && current->isFloat() && current->channels == 1)
    {
        auto next = std::make_shared<guitarrero::AudioClip> (*current);
        if (guitarrero::copyTakeStretch (*next, from, target.start, next->sampleRate * 60.0 / currentSong.bpm))
        {
            host.session().setTake (next);
            takeDirty = true;
        }
    }

    // Standing in the copy, its tone is heard at once rather than at the next play.
    if (target.contains (position()) && ! currentData.switches.empty())
        host.session().selectSlot (guitarrero::slotAt (currentData.switches, position()));
    sendChangeMessage();
    return target;
}

bool Controller::clearTakeInRange()
{
    const auto range = currentRange;
    const auto current = host.session().take();
    if (! hasSong() || range.isEmpty() || takeArmed || current == nullptr)
        return false;

    auto next = std::make_shared<guitarrero::AudioClip> (*current);
    if (! guitarrero::clearTakeStretch (*next, range, next->sampleRate * 60.0 / currentSong.bpm))
        return false;
    const UndoStep step (*this);
    commitTakes (range);
    host.session().setTake (next);
    takeDirty = true;
    sendChangeMessage();
    return true;
}

bool Controller::setVolumeAcross (guitarrero::BeatRange range, float position)
{
    if (! hasSong() || range.isEmpty())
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
    if (from == to || to < 0 || to >= slotCount() || slotTone (from) == nullptr)
        return false;

    const int live = liveSlot();
    editSongData ([&] (guitarrero::SongUserData& data) { guitarrero::swapSlots (data, from, to); });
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
    editSongData ([&] (guitarrero::SongUserData& data) { guitarrero::copySlot (data, from, to, copyId); });
    return true;
}

bool Controller::removeSlot (int slot)
{
    if (slot < 0 || slot >= (int) currentData.slots.size() || currentData.slots[(size_t) slot].tone.empty())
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
    // Straight to the rack for a smooth move; one move of the fader is one step to undo.
    checkpoint ("fader " + std::to_string (slot));
    currentData.slots[(size_t) slot].fader = gain;
    host.session().rack().setFader (slot, gain);
    dataDirty = true;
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

    // A performance: heard now, and not written into the tone.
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

// --- automation ----------------------------------------------------------------------------

void Controller::clearAutomation()
{
    editSongData ([] (guitarrero::SongUserData& data)
    {
        data.switches.clear();
        data.lanes.clear();
        data.volume.clear();
    });
}

// --- drawing lanes ---------------------------------------------------------------------------

std::vector<Controller::Lane> Controller::lanesIn (guitarrero::BeatRange stretch) const
{
    std::vector<Lane> found;
    for (int slot = 0; slot < guitarrero::maxSongSlots; ++slot)
        for (const auto& lane : currentData.lanes)
            if (lane.slot == slot && laneExists ({ slot, lane.param })
                && guitarrero::movesWithin (lane.points, stretch, laneBase ({ slot, lane.param }), laneSteps ({ slot, lane.param }) > 0))
                found.push_back ({ slot, lane.param });
    if (guitarrero::movesWithin (currentData.volume, stretch, guitarrero::fullVolume, false))
        found.push_back ({});
    return found;
}

bool Controller::anyControlMovesIn (guitarrero::BeatRange stretch) const
{
    for (const auto& lane : currentData.lanes)
        if (guitarrero::movesWithin (lane.points, stretch, laneBase ({ lane.slot, lane.param }), laneSteps ({ lane.slot, lane.param }) > 0)
            && laneExists ({ lane.slot, lane.param }))
            return true;
    return false;
}

bool Controller::laneExists (const Lane& lane) const
{
    if (lane.isVolume())
        return true;
    const auto chain = slotChain (lane.slot);
    int block = 0, param = 0;
    return slotTone (lane.slot) != nullptr && chain != nullptr && chain->resolve (lane.key, block, param);
}

std::vector<guitarrero::AutomationPoint> Controller::lanePoints (const Lane& lane) const
{
    if (lane.isVolume())
        return currentData.volume;
    if (const auto* found = currentData.findLane (lane.slot, lane.key))
        return found->points;
    return {};
}

float Controller::laneBase (const Lane& lane) const
{
    if (lane.isVolume())
        return guitarrero::fullVolume;
    const auto* tone = slotTone (lane.slot);
    return tone != nullptr ? tone->get (lane.key) : 0.0f;
}

int Controller::laneSteps (const Lane& lane) const
{
    if (lane.isVolume())
        return 0;
    if (guitarrero::isSwitchKey (lane.key))
        return 2;
    const auto chain = slotChain (lane.slot);
    int block = 0, param = 0;
    if (chain == nullptr || ! chain->resolve (lane.key, block, param) || param == guitarrero::Chain::switchIndex)
        return 0;
    return chain->blockType (block).params[(size_t) param].steps;
}

juce::String Controller::laneName (const Lane& lane) const
{
    if (lane.isVolume())
        return "Volume";
    const auto chain = slotChain (lane.slot);
    int block = 0, param = 0;
    if (chain == nullptr || ! chain->resolve (lane.key, block, param))
        return juce::String::fromUTF8 (lane.key.c_str());
    const auto& type = chain->blockType (block);

    // A second block of a kind is told apart by its number, as its id has it ("delay-2").
    juce::String blockName = juce::String::fromUTF8 (type.name);
    std::string blockId, paramId;
    if (guitarrero::splitKey (lane.key, blockId, paramId))
        if (const auto dash = blockId.rfind ('-'); dash != std::string::npos && dash + 1 < blockId.size()
                                                     && std::isdigit ((unsigned char) blockId[dash + 1]))
            blockName << " " << juce::String (blockId.substr (dash + 1));

    if (param == guitarrero::Chain::switchIndex)
        return blockName + " On";
    return blockName + " " + juce::String::fromUTF8 (type.params[(size_t) param].name);
}

juce::String Controller::laneReading (const Lane& lane, float value) const
{
    if (lane.isVolume())
    {
        const float gain = guitarrero::volumeGain (value);
        return gain <= 0.0f ? juce::String ("Off") : juce::String (juce::Decibels::gainToDecibels (gain), 1) + " dB";
    }
    if (laneSteps (lane) == 2 && guitarrero::isSwitchKey (lane.key))
        return value >= 0.5f ? "On" : "Off";
    const auto chain = slotChain (lane.slot);
    int block = 0, param = 0;
    if (chain == nullptr || ! chain->resolve (lane.key, block, param) || param == guitarrero::Chain::switchIndex)
        return juce::String (juce::roundToInt (value * 100.0f)) + "%";
    const auto& spec = chain->blockType (block).params[(size_t) param];
    return spec.text != nullptr ? juce::String::fromUTF8 (spec.text (value).c_str()) : juce::String (juce::roundToInt (value * 100.0f)) + "%";
}

namespace
{
    /// Puts a lane's new points in the song, taking the lane out when it has none left.
    void putLanePoints (guitarrero::SongUserData& data, const Controller::Lane& lane, std::vector<guitarrero::AutomationPoint> points)
    {
        if (lane.isVolume())
        {
            data.volume = std::move (points);
            return;
        }
        auto* found = data.findLane (lane.slot, lane.key);
        if (points.empty())
        {
            if (found != nullptr)
                data.lanes.erase (data.lanes.begin() + (found - data.lanes.data()));
            return;
        }
        if (found == nullptr)
        {
            data.lanes.push_back ({ lane.slot, lane.key, {} });
            found = &data.lanes.back();
        }
        found->points = std::move (points);
    }
}

bool Controller::drawLane (const Lane& lane, guitarrero::BeatRange stretch, const std::vector<guitarrero::AutomationPoint>& points)
{
    if (! hasSong() || takeArmed || stretch.isEmpty() || points.empty() || ! laneExists (lane))
        return false;
    stretch.end = std::min (stretch.end, currentSong.lengthBeats);
    if (stretch.isEmpty())
        return false;
    const auto drawn = guitarrero::writeStretch (lanePoints (lane), stretch, points, laneBase (lane), laneSteps (lane) > 0);
    editSongData ([&] (guitarrero::SongUserData& data) { putLanePoints (data, lane, drawn); });
    return true;
}

bool Controller::resetLane (const Lane& lane, guitarrero::BeatRange stretch)
{
    if (! hasSong() || takeArmed || stretch.isEmpty() || ! laneExists (lane))
        return false;
    const auto reset = guitarrero::resetStretch (lanePoints (lane), stretch, laneBase (lane), laneSteps (lane) > 0);
    editSongData ([&] (guitarrero::SongUserData& data) { putLanePoints (data, lane, reset); });
    return true;
}

bool Controller::setLanePoints (const Lane& lane, std::vector<guitarrero::AutomationPoint> points)
{
    if (! hasSong() || takeArmed || ! laneExists (lane))
        return false;
    guitarrero::tidy (points);
    editSongData ([&] (guitarrero::SongUserData& data) { putLanePoints (data, lane, std::move (points)); });
    return true;
}

bool Controller::stepRange (int direction)
{
    if (! hasRange() || direction == 0)
        return false;
    const double bar = currentSong.beatsPerBar();
    const double length = std::max (bar, std::round ((currentRange.end - currentRange.start) / bar) * bar);
    const double start = std::round (currentRange.start / bar) * bar + (direction > 0 ? length : -length);
    if (start < -1.0e-9 || start >= currentSong.lengthBeats - 1.0e-9)
        return false;
    setRange ({ std::max (0.0, start), std::min (currentSong.lengthBeats, start + length) });
    return true;
}

// --- laying the song out ------------------------------------------------------------------

bool Controller::setSongLength (double lengthBeats)
{
    if (! hasSong() || takeArmed || lengthBeats < 1.0 - 1.0e-9
        || std::abs (lengthBeats - currentSong.lengthBeats) < 1.0e-9)
        return false;
    editSongData ([&] (guitarrero::SongUserData& data)
    {
        auto laid = guitarrero::structureOf (importedSong, data);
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
    editSongData ([&] (guitarrero::SongUserData& data)
    {
        auto laid = guitarrero::structureOf (importedSong, data);
        guitarrero::colourStretch (laid, range, colour);
        data.structure = std::move (laid);
    });
    return true;
}

std::uint32_t Controller::rangeColour() const
{
    if (! hasRange() || currentSong.sections.empty())
        return guitarrero::noColour;
    const auto& sections = currentSong.sections;
    const int first = currentSong.sectionAt (currentRange.start + 1.0e-6);
    const auto colour = sections[(size_t) first].colour;
    for (size_t i = (size_t) first + 1; i < sections.size() && sections[i].beat < currentRange.end - 1.0e-6; ++i)
        if (sections[i].colour != colour)
            return guitarrero::noColour;
    return colour;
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

    if (! hasSong() || currentMode != Mode::playback)
        return;

    auto& session = host.session();
    const double rate = host.getSampleRate();
    const auto needed = (size_t) ((currentSong.secondsAt (currentSong.lengthBeats) + 2.0) * rate);

    // Record over a copy of the existing take where it can be reused, so a section can be
    // redone, and the take as it was is still there to undo to.
    stateBeforeTake = currentState();
    auto take = session.take();
    if (take == nullptr || ! take->isFloat() || take->channels != 1 || std::abs (take->sampleRate - rate) > 0.5)
    {
        take = std::make_shared<guitarrero::AudioClip>();
        take->sampleRate = rate;
        take->pcmFloat.assign (needed, 0.0f);
    }
    else
    {
        take = std::make_shared<guitarrero::AudioClip> (*take);
        if (take->pcmFloat.size() < needed)
            take->pcmFloat.resize (needed, 0.0f);
    }

    // With the loop on, the passes go into takes of their own, as many as there is room for.
    if (loopOn && hasRange())
    {
        const double framesPerBeat = rate * 60.0 / currentSong.bpm;
        const auto startFrame = std::llround (currentRange.start * framesPerBeat);
        const auto frames = juce::jmax<std::int64_t> (1, std::llround (currentRange.end * framesPerBeat) - startFrame);
        const int room = juce::jlimit (1, maxLoopTakes, (int) (loopTakeSeconds * rate / (double) frames));
        loopTakes = std::make_shared<guitarrero::LoopRecording> (currentRange, startFrame, frames, rate, room);
        session.setLoopRecording (loopTakes);
    }

    // Armed while playing it punches in now, or at the range; from stopped, Play sets where.
    const double here = juce::jmax (0.0, position());
    setRecordWindow (hasRange() ? currentRange : guitarrero::BeatRange { here, std::numeric_limits<double>::infinity() });
    session.setTake (take);
    session.takeWasWritten();
    session.setTakeRecording (true);
    takeArmed = true;
    applyGuitarSource();
    sendChangeMessage();
}

void Controller::rearmTake()
{
    // The range or the loop changed under an armed recording. While playing, what was
    // recorded is kept and recording stops; stopped, it is armed again for the new set-up.
    if (! takeArmed)
        return;
    const bool playing = isPlaying();
    setTakeRecording (false);
    if (! playing)
        setTakeRecording (true);
}

void Controller::finishTake()
{
    if (! takeArmed)
        return;
    takeArmed = false;

    auto& session = host.session();
    session.setTakeRecording (false);
    session.setCountInClick (false);
    applyGuitarSource();
    const bool written = session.takeWasWritten();

    if (loopTakes != nullptr)
    {
        // Once the session lets go of it (after the block it is in), the passes are ours to read.
        const auto loop = loopTakes;
        session.setLoopRecording (nullptr);
        loopTakes.reset();
        keepLoopTakes (*loop);
        return;
    }

    if (! written)
    {
        host.session().setTake (stateBeforeTake.take);      // nothing was recorded into the copy
        stateBeforeTake = {};
        return;
    }

    // Groups the recording went over are settled as they sound now, the new playing in them.
    pushUndo (std::move (stateBeforeTake));
    stateBeforeTake = {};
    commitGroupsOverlapping ({ recordWindow.start, juce::jmin (recordWindow.end, recordReach) });
    takeAvailable = true;
    takeDirty = true;
}

void Controller::saveTakeOf (const std::string& songId, std::shared_ptr<guitarrero::AudioClip> take)
{
    if (take == nullptr || songId.empty())
        return;
    Library* library = &lib;

    background.addJob ([take, songId, library]
    {
        // The audio thread may still be finishing the block it was writing.
        juce::Thread::sleep (100);
        const guitarrero::AudioClip copy = *take;
        library->saveTake (songId, copy);
    });
}

void Controller::keepLoopTakes (const guitarrero::LoopRecording& loop)
{
    const auto passes = loop.completePasses();
    if (passes.empty())
    {
        host.session().setTake (stateBeforeTake.take);
        stateBeforeTake = {};
        return;
    }
    pushUndo (std::move (stateBeforeTake));
    stateBeforeTake = {};

    // A group over another stretch that this loop overlaps is settled first.
    const auto range = loop.loop();
    commitGroupsOverlapping (range, range);

    const int index = songTakes.addTakes (range, (int) passes.size());
    const auto& group = songTakes.groups[(size_t) index];
    const size_t firstNew = group.takes.size() - passes.size();

    std::vector<std::pair<std::string, std::shared_ptr<const guitarrero::AudioClip>>> fresh;
    for (size_t i = 0; i < passes.size(); ++i)
    {
        const auto& file = group.takes[firstNew + i];
        const std::shared_ptr<const guitarrero::AudioClip> clip = loop.takeOf (passes[i]);
        takeClips[file] = clip;
        takeClipPeaks[file] = guitarrero::TakePeaks::of (*clip);
        knownClips.insert (file);
        fresh.emplace_back (file, clip);
    }

    renderGroup (index);
    takeAvailable = true;
    takeDirty = takesDirty = true;

    // The takes' own files are written now, under names of their own; the groups that
    // point at them and the reference take wait for the save.

    const std::string songId = currentSong.id;
    Library* library = &lib;
    background.addJob ([fresh, songId, library]
    {
        for (const auto& [file, clip] : fresh)
            library->saveTakeClip (songId, file, *clip);
    });
}

bool Controller::renderGroup (int index)
{
    if (index < 0 || index >= (int) songTakes.groups.size() || ! hasSong())
        return false;
    const auto& group = songTakes.groups[(size_t) index];

    // Into a copy, which then takes the place of the take being played.
    const auto current = host.session().take();
    auto next = std::make_shared<guitarrero::AudioClip>();
    if (current != nullptr && current->isFloat() && current->channels == 1)
    {
        *next = *current;
    }
    else
    {
        next->sampleRate = host.getSampleRate();
        next->pcmFloat.assign ((size_t) ((currentSong.secondsAt (currentSong.lengthBeats) + 2.0) * next->sampleRate), 0.0f);
    }

    std::vector<std::shared_ptr<const guitarrero::AudioClip>> clips;
    for (const auto& file : group.takes)
    {
        const auto found = takeClips.find (file);
        clips.push_back (found != takeClips.end() ? found->second : nullptr);
    }
    if (! guitarrero::renderComp (*next, group, clips, next->sampleRate * 60.0 / currentSong.bpm))
        return false;
    host.session().setTake (next);
    return true;
}

std::shared_ptr<const guitarrero::TakePeaks> Controller::peaksOfTake (const std::string& file) const
{
    const auto found = takeClipPeaks.find (file);
    return found != takeClipPeaks.end() ? found->second : nullptr;
}

bool Controller::chooseTake (int group, guitarrero::BeatRange stretch, int take)
{
    if (takeArmed || group < 0 || group >= (int) songTakes.groups.size())
        return false;
    auto& chosen = songTakes.groups[(size_t) group];
    if (take < 0 || take >= (int) chosen.takes.size())
        return false;
    checkpoint();
    chosen.choose (stretch, take);
    renderGroup (group);
    takeDirty = takesDirty = true;
    sendChangeMessage();
    return true;
}

bool Controller::hasTakesIn (guitarrero::BeatRange stretch) const
{
    return ! songTakes.groupsOverlapping (stretch).empty();
}

int Controller::commitTakes (guitarrero::BeatRange stretch)
{
    if (takeArmed)
        return 0;
    const auto groups = songTakes.groupsOverlapping (stretch);
    if (groups.empty())
        return 0;

    // The reference take has every choice in it already; the takes go when it is saved.
    const UndoStep step (*this);
    for (const int index : groups)
        commitGroup (index);
    sendChangeMessage();
    return (int) groups.size();
}

void Controller::commitGroup (int index)
{
    if (index < 0 || index >= (int) songTakes.groups.size())
        return;

    // The reference take already has the chosen takes in it; the rest go when the song is
    // saved, unless the commit is undone first.
    songTakes.groups.erase (songTakes.groups.begin() + index);
    takesDirty = true;
}

void Controller::commitGroupsOverlapping (guitarrero::BeatRange stretch, guitarrero::BeatRange keepingRange)
{
    // From last to first, so the indexes still hold as groups go.
    for (const int index : songTakes.groupsOverlapping (stretch))
    {
        const auto& range = songTakes.groups[(size_t) index].range;
        const bool same = std::abs (range.start - keepingRange.start) < 1.0e-6 && std::abs (range.end - keepingRange.end) < 1.0e-6;
        if (! same)
            commitGroup (index);
    }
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
    const auto title = juce::String::fromUTF8 (currentSong.title.c_str()).trim();
    const auto name = (title.isNotEmpty() ? title : juce::String (currentSong.id)) + (kind == BounceKind::fullMix ? " - full mix" : " - guitar");
    return lib.root().getChildFile ("bounces").getChildFile (juce::File::createLegalFileName (name) + ".wav");
}

juce::String Controller::bounce (BounceKind kind)
{
    if (! hasSong())
        return "Choose a song to bounce";
    if (bouncing)
        return "A bounce is already running";
    if (takeArmed)
        return "Stop recording to bounce";

    // What is in memory is newer than what is on disk; what is not loaded yet is read on the bounce's thread.
    const bool full = kind == BounceKind::fullMix;
    auto take = host.session().take();
    const bool takeOnDisk = take == nullptr && takeAvailable;
    if (take == nullptr && ! takeOnDisk && (! full || currentSong.stems.empty()))
        return full ? "Nothing to bounce: the song has no backing and no take" : "Record a take to bounce the guitar";
    auto stems = full ? host.session().stems().stems() : nullptr;
    const bool stemsOnDisk = full && stems == nullptr && ! currentSong.stems.empty();

    guitarrero::BounceSource source;
    source.take = take;
    source.stems = stems;
    source.guitarLevel = guitarLevel;
    source.backingLevel = backingLevel;
    for (int i = 0; i < (int) currentSong.stems.size(); ++i)
    {
        const auto mix = stemMix (i);
        source.stemGains.push_back (mix.mute ? 0.0f : mix.gain);
    }

    // The song's tones as they are now, built afresh on the bounce's thread at its sample rate.
    auto tones = std::make_shared<std::map<std::string, guitarrero::Tone>>();
    for (const auto& slot : currentData.slots)
        if (const auto* tone = slot.tone.empty() ? nullptr : lib.findTone (slot.tone))
            (*tones)[slot.tone] = *tone;

    const auto target = bounceFile (kind);
    const double deviceRate = host.getSampleRate();
    const guitarrero::Song song = currentSong;
    const guitarrero::SongUserData data = currentData;
    const guitarrero::Resources* resources = &host.resources();
    Library* library = &lib;
    std::atomic<float>* done = &bounceDone;
    std::atomic<bool>* cancelled = &bounceCancelled;
    juce::WeakReference<Controller> weak (this);

    bouncing = true;
    bouncedFile = juce::File();
    bounceError.clear();
    bounceDone.store (0.0f);
    bounceCancelled.store (false);
    sendChangeMessage();

    bouncer.addJob ([=, source = std::move (source)]() mutable
    {
        if (takeOnDisk)
            source.take = library->loadTake (song.id);
        if (stemsOnDisk)
            source.stems = library->loadStems (song);

        const double rate = source.take != nullptr ? source.take->sampleRate : deviceRate > 0.0 ? deviceRate : 48000.0;
        source.song = guitarrero::prepareSong (song, data,
                                               [tones] (const std::string& id) -> const guitarrero::Tone*
                                               {
                                                   const auto found = tones->find (id);
                                                   return found != tones->end() ? &found->second : nullptr;
                                               },
                                               guitarrero::freshChains (*resources, rate));

        const auto bounced = guitarrero::bounceSong (source, rate, 8.0, [done, cancelled] (float progress)
        {
            done->store (progress);
            return ! cancelled->load();
        });

        juce::String error;
        if (bounced.cancelled)
            error = "Bounce stopped";
        else if (bounced.left.empty() || ! writeWav (target, bounced))
            error = "Could not write " + target.getFileName();

        juce::MessageManager::callAsync ([weak, target, error]
        {
            auto* self = weak.get();
            if (self == nullptr)
                return;
            self->bouncing = false;
            self->bouncedFile = error.isEmpty() ? target : juce::File();
            self->bounceError = error;
            self->sendChangeMessage();
        });
    });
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
    if (stemIndex < 0 || stemIndex >= (int) currentSong.stems.size())
        return {};
    return currentData.stemMix (currentSong.stems[(size_t) stemIndex].file);
}

void Controller::setStemMix (int stemIndex, guitarrero::StemMix mix)
{
    if (stemIndex < 0 || stemIndex >= (int) currentSong.stems.size())
        return;
    checkpoint ("stem " + std::to_string (stemIndex));
    currentData.stems[currentSong.stems[(size_t) stemIndex].file] = mix;
    host.session().stems().setStemGain (stemIndex, mix.mute ? 0.0f : mix.gain);
    dataDirty = true;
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
    applyStemMix();

    // What is already in memory is newer than what is on disk, which may still be being written.
    const bool wantStems = currentMode != Mode::live && ! currentSong.stems.empty();
    const bool wantTake = takeAvailable && host.session().take() == nullptr;
    std::vector<std::string> wantClips;
    for (const auto& group : songTakes.groups)
        for (const auto& file : group.takes)
            if (takeClips.find (file) == takeClips.end())
                wantClips.push_back (file);

    stemsLoading = wantStems;
    if (! wantStems && ! wantTake && wantClips.empty())
        return;

    const guitarrero::Song song = currentSong;
    Library* library = &lib;
    juce::WeakReference<Controller> weak (this);

    background.addJob ([weak, library, song, generation, wantStems, wantTake, wantClips]
    {
        auto stems = wantStems ? library->loadStems (song) : nullptr;
        auto take = wantTake ? library->loadTake (song.id) : nullptr;

        using Clip = std::pair<std::shared_ptr<const guitarrero::AudioClip>, std::shared_ptr<const guitarrero::TakePeaks>>;
        auto clips = std::make_shared<std::map<std::string, Clip>>();
        for (const auto& file : wantClips)
            if (auto clip = library->loadTakeClip (song.id, file))
                (*clips)[file] = { clip, guitarrero::TakePeaks::of (*clip) };

        juce::MessageManager::callAsync ([weak, stems, take, clips, generation, wantStems]
        {
            auto* self = weak.get();
            if (self == nullptr || generation != self->loadGeneration)
                return;     // another song was chosen while this one was loading

            if (wantStems)
                self->host.session().stems().setStems (stems);
            if (take != nullptr && ! self->takeArmed && self->host.session().take() == nullptr)
                self->host.session().setTake (take);
            for (const auto& [file, clip] : *clips)
                if (self->takeClips.find (file) == self->takeClips.end())
                {
                    self->takeClips[file] = clip.first;
                    self->takeClipPeaks[file] = clip.second;
                }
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

    // Program 0 launches nothing, and stops nothing either: the song plays on.
    auto& session = host.session();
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

    // The device may run at another sample rate than the chains were built for, and the
    // chains built before it started have no amp captures or cabinets: they only load now.
    if (std::abs (host.getSampleRate() - chainRate) > 0.5 || host.hasAssets() != chainAssets)
    {
        dropChains();
        pushSongToSession (false);
        rebuildLaunchList();
    }
    sendChangeMessage();
}

// --- undo and save -------------------------------------------------------------------------------------

Controller::SongState Controller::currentState() const
{
    return { currentData, host.session().take(), takeAvailable, songTakes };
}

void Controller::checkpoint (const std::string& key)
{
    if (stepDepth > 0)
        return;     // inside a step that is already kept

    // A fader moved again straight away goes on with the same step.
    const auto now = juce::Time::getMillisecondCounter();
    const bool same = ! key.empty() && key == history.lastKey && now - history.lastAt < stepMergeMs && ! history.undo.empty();
    history.lastAt = now;
    if (same)
        return;
    pushUndo (currentState());
    history.lastKey = key;
}

void Controller::pushUndo (SongState before)
{
    history.undo.push_back (std::move (before));
    history.redo.clear();
    history.lastKey.clear();

    // The oldest steps go first, past so many or once they hold too many takes.
    const auto takesHeld = [this]
    {
        std::set<const guitarrero::AudioClip*> takes;
        for (const auto& state : history.undo)
            if (state.take != nullptr)
                takes.insert (state.take.get());
        return takes.size();
    };
    while (history.undo.size() > maxUndoSteps || (history.undo.size() > 1 && takesHeld() > maxTakesInHistory))
        history.undo.erase (history.undo.begin());
}

bool Controller::undo()
{
    if (! canUndo())
        return false;
    auto state = std::move (history.undo.back());
    history.undo.pop_back();
    history.redo.push_back (currentState());
    history.lastKey.clear();
    restoreState (std::move (state));
    return true;
}

bool Controller::redo()
{
    if (! canRedo())
        return false;
    auto state = std::move (history.redo.back());
    history.redo.pop_back();
    history.undo.push_back (currentState());
    history.lastKey.clear();
    restoreState (std::move (state));
    return true;
}

void Controller::restoreState (SongState state)
{
    currentData = std::move (state.data);
    state.takes.nextGroup = juce::jmax (state.takes.nextGroup, songTakes.nextGroup);     // names are never given twice
    songTakes = std::move (state.takes);
    dataDirty = takesDirty = true;

    // A step taken before the take had loaded from disk leaves it alone.
    const bool notLoadedYet = state.take == nullptr && state.takeAvailable;
    if (! notLoadedYet && (state.take != host.session().take() || state.takeAvailable != takeAvailable))
    {
        host.session().setTake (state.take);
        takeAvailable = state.takeAvailable;
        takeDirty = true;
    }

    pushSongToSession (false);
    applyStemMix();
    if (! currentData.switches.empty())
        host.session().selectSlot (guitarrero::slotAt (currentData.switches, juce::jmax (0.0, position())));
    rebuildLaunchList();
    sendChangeMessage();
}

Controller::SongEdits Controller::takeCurrentEdits()
{
    SongEdits edits;
    edits.state = currentState();
    edits.history = std::move (history);
    edits.dataDirty = dataDirty;
    edits.takeDirty = takeDirty;
    edits.takesDirty = takesDirty;
    edits.clips = std::move (takeClips);
    edits.peaks = std::move (takeClipPeaks);
    edits.knownClips = std::move (knownClips);
    history = {};
    dataDirty = takeDirty = takesDirty = false;
    takeClips.clear();
    takeClipPeaks.clear();
    knownClips.clear();
    songTakes = {};
    return edits;
}

void Controller::putCurrentEdits (SongEdits edits)
{
    currentData = std::move (edits.state.data);
    songTakes = std::move (edits.state.takes);
    takeAvailable = edits.state.takeAvailable;
    if (edits.state.take != host.session().take())
        host.session().setTake (edits.state.take);
    history = std::move (edits.history);
    dataDirty = edits.dataDirty;
    takeDirty = edits.takeDirty;
    takesDirty = edits.takesDirty;
    takeClips = std::move (edits.clips);
    takeClipPeaks = std::move (edits.peaks);
    knownClips = std::move (edits.knownClips);
}

void Controller::parkCurrentSong()
{
    auto edits = takeCurrentEdits();
    if (edits.dirty() || ! edits.history.undo.empty() || ! edits.history.redo.empty())
        parked[currentSong.id] = std::move (edits);
}

bool Controller::unparkSong (const std::string& songId)
{
    const auto found = parked.find (songId);
    if (found == parked.end())
        return false;
    auto edits = std::move (found->second);
    parked.erase (found);

    // What was saved may have been changed by a sync since.
    if (! edits.dataDirty && ! songId.empty())
        edits.state.data = lib.loadUserData (songId);
    putCurrentEdits (std::move (edits));
    return true;
}

bool Controller::hasUnsavedChanges() const
{
    if (dataDirty || takeDirty || takesDirty || levelsDirty || ! editedTones.empty())
        return true;
    for (const auto& [id, edits] : parked)
        if (edits.dirty())
            return true;
    return false;
}

void Controller::writeSong (const std::string& songId, SongEdits& edits)
{
    if (edits.dataDirty)
    {
        if (! songId.empty())
            lib.saveUserData (songId, edits.state.data);
        else if (props != nullptr)
            props->setValue ("freePlay", juce::String (guitarrero::toJson (edits.state.data)));
    }
    edits.dataDirty = false;
    if (songId.empty())
        return;

    if (edits.takeDirty)
    {
        if (edits.state.take != nullptr)
            saveTakeOf (songId, edits.state.take);
        else if (! edits.state.takeAvailable)
        {
            Library* library = &lib;
            background.addJob ([songId, library] { library->deleteTake (songId); });
        }
        edits.takeDirty = false;
    }

    if (edits.takesDirty)
    {
        lib.saveTakeGroups (songId, edits.state.takes);
        edits.takesDirty = false;
    }

    // The takes no group has any more, and no step can bring back, go: after the files
    // waiting to be written, as the file work is done in turn.
    std::set<std::string> wanted;
    const auto want = [&wanted] (const guitarrero::SongTakes& takes)
    {
        for (const auto& group : takes.groups)
            wanted.insert (group.takes.begin(), group.takes.end());
    };
    want (edits.state.takes);
    for (const auto& state : edits.history.undo)
        want (state.takes);
    for (const auto& state : edits.history.redo)
        want (state.takes);

    std::vector<std::string> gone;
    for (const auto& file : edits.knownClips)
        if (wanted.count (file) == 0)
            gone.push_back (file);
    if (gone.empty())
        return;
    for (const auto& file : gone)
    {
        edits.knownClips.erase (file);
        edits.clips.erase (file);
        edits.peaks.erase (file);
    }
    Library* library = &lib;
    background.addJob ([gone, songId, library]
    {
        for (const auto& file : gone)
            library->deleteTakeClip (songId, file);
    });
}

void Controller::save()
{
    saveLevels();

    for (const auto& id : editedTones)
        if (const auto* tone = lib.findTone (id))
            lib.saveTone (*tone);
    editedTones.clear();

    // A take being recorded is left out until it is finished.
    auto edits = takeCurrentEdits();
    const bool takeWaits = takeArmed && edits.takeDirty;
    edits.takeDirty = edits.takeDirty && ! takeWaits;
    writeSong (currentSong.id, edits);
    edits.takeDirty = edits.takeDirty || takeWaits;
    putCurrentEdits (std::move (edits));

    for (auto& [id, edits] : parked)
        writeSong (id, edits);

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

    if (takeArmed && playing)
        recordReach = juce::jmax (recordReach, beat);

    // A take is finished and saved when the song stops.
    if (takeArmed && wasPlaying && ! playing)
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
        if (! hasUnsavedChanges() && ! takeArmed && lib.changedOutside())
            reloadLibrary();
    }
}
