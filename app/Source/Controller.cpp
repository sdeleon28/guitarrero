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

    faders.setBackingHeard (currentMode != Mode::live);
    faders.loadLevels (setlistId);
    head.allowRecording (currentMode == Mode::playback);
    host.onProgramChange = [this] (int channel, int program) { handleProgramChange (channel, program); };
    host.onController = [this] (int channel, int controller, int value) { handleController (channel, controller, value); };
    bouncer.onFinished = [this] { sendChangeMessage(); };
    desk.onChainsChanged = [this] (bool everySong)
    {
        pushSongToSession (false);
        if (everySong)
            rebuildLaunchList();
    };
    desk.onLibraryEdited = [this] { libraryEdited(); };
    doc.onEdited = [this]
    {
        pushSongToSession (false);
        faders.applyStemMix();
        sendChangeMessage();
    };

    // The takes' own files are written as soon as they are recorded, under names of their own.
    head.recorder().onNewClips = [this] (const guitarrero::TakeRecorder::NewClips& fresh) { store.saveClips (doc.song().id, fresh); };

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
    head.finishTake();

    // What was not saved is left unsaved: the app asks before quitting. Takes still being
    // written are written, as the store goes: they cannot be recorded again.
}

void Controller::libraryEdited()
{
    if (lib.findSetlist (setlistId) == nullptr)
        setlistId.clear();
    if (! faders.levelsUnsaved())
        faders.loadLevels (setlistId);       // a sync may have brought the set's levels from another device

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
    desk.rescanLibrary();
    if (lib.findSetlist (setlistId) == nullptr)
        setlistId.clear();
    faders.loadLevels (setlistId);
    rebuildLaunchList();

    currentIndex = -1;
    const auto songs = songList();
    for (int i = 0; i < (int) songs.size(); ++i)
        if (songs[(size_t) i]->id == songId)
            currentIndex = i;

    const bool playing = head.isPlaying();
    if (currentIndex >= 0 && playing)
    {
        // Keep playing: take up whatever changed without restarting the song.
        doc.reimport (*songs[(size_t) currentIndex]);
        pushSongToSession (false);
        faders.applyStemMix();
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
    faders.loadLevels (setlistId);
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
    head.finishTake();
    store.park (doc.song().id, doc.close());
    desk.forgetAudition();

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
        host.session().loadSong (desk.prepare (doc.song(), doc.data()));
    if (keptTake != nullptr)
        host.session().setTake (keptTake);     // loading the song took it out
    head.songLoaded();

    applyGuitarSource();
    desk.refreshModTargets();
    loadBackingAndTake();
    sendChangeMessage();
}

void Controller::layOutSong()
{
    doc.layOut();
    head.songLaidOut();
}

void Controller::pushSongToSession (bool reload)
{
    layOutSong();
    const auto prepared = desk.prepare (doc.song(), doc.data());
    if (reload)
        host.session().loadSong (prepared);
    else
        host.session().replaceSong (prepared);

    desk.songPushed();
}

void Controller::saveLevels()
{
    if (faders.saveLevels (setlistId) && onSaved)
        onSaved();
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
        list->songs.push_back (desk.prepare (*song, data));
        list->programs.push_back (guitarrero::programChangeOf (*song, data));
        list->bpms.push_back (song->bpm);
    }

    remote.setLaunchList (std::move (list));
}

// --- the range ----------------------------------------------------------------------

bool Controller::giveRangeTo (int slot)
{
    const auto range = head.range();
    if (range.isEmpty() || (slot != guitarrero::silentSlot && doc.slotTone (slot) == nullptr))
        return false;

    doc.edit ([&] (guitarrero::SongUserData& data) { data.switches = guitarrero::giveStretchTo (data.switches, range, slot); });

    // Standing inside the loop, the tone (or the silence) is heard at once rather than at the next play.
    if (range.contains (head.position()) && ! doc.data().switches.empty())
        host.session().selectSlot (guitarrero::slotAt (doc.data().switches, head.position()));
    return true;
}

bool Controller::rangePlays (int slot) const
{
    return head.hasRange() && guitarrero::slotsIn (doc.data().switches, head.range()) == std::vector<int> { slot };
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
    const auto range = head.range();
    if (range.isEmpty())
        return false;

    const auto [from, to] = fadeEnds (fade);
    doc.edit ([&] (guitarrero::SongUserData& data) { data.volume = guitarrero::fadeStretch (data.volume, range, from, to); });
    return true;
}

bool Controller::rangeFades (Fade fade) const
{
    const auto [from, to] = fadeEnds (fade);
    return head.hasRange() && guitarrero::fadesAcross (doc.data().volume, head.range(), from, to);
}

guitarrero::BeatRange Controller::levelStretchFor (guitarrero::BeatRange pad) const noexcept
{
    const auto range = head.range();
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
    const auto range = head.range();
    if (! hasSong() || range.isEmpty() || head.isTakeRecording() || beat < 0.0 || std::abs (beat - range.start) < 1.0e-9)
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
            const auto* tone = doc.slotTone (lane.slot);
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
    if (target.contains (head.position()) && ! doc.data().switches.empty())
        host.session().selectSlot (guitarrero::slotAt (doc.data().switches, head.position()));
    sendChangeMessage();
    return target;
}

bool Controller::clearTakeInRange()
{
    const auto range = head.range();
    const auto playingTake = host.session().take();
    if (! hasSong() || range.isEmpty() || head.isTakeRecording() || playingTake == nullptr)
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
    return { doc.data(), [this] (int slot) { return doc.slotTone (slot); }, [this] (int slot) { return desk.slotChain (slot); } };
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
    if (! hasSong() || head.isTakeRecording() || stretch.isEmpty() || points.empty() || ! laneExists (lane))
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
    if (! hasSong() || head.isTakeRecording() || stretch.isEmpty() || ! laneExists (lane))
        return false;
    const auto reset = guitarrero::resetStretch (lanePoints (lane), stretch, laneBase (lane), laneSteps (lane) > 0);
    doc.edit ([&] (guitarrero::SongUserData& data) { guitarrero::putLanePoints (data, lane, reset); });
    return true;
}

bool Controller::setLanePoints (const Lane& lane, std::vector<guitarrero::AutomationPoint> points)
{
    if (! hasSong() || head.isTakeRecording() || ! laneExists (lane))
        return false;
    guitarrero::tidy (points);
    doc.edit ([&] (guitarrero::SongUserData& data) { guitarrero::putLanePoints (data, lane, std::move (points)); });
    return true;
}

// --- laying the song out ------------------------------------------------------------------

bool Controller::setSongLength (double lengthBeats)
{
    if (! hasSong() || head.isTakeRecording() || lengthBeats < 1.0 - 1.0e-9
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
    if (! hasSong() || ! head.hasRange() || rangeColour() == colour)
        return false;
    const auto range = head.range();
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
    if (! head.hasRange() || doc.song().sections.empty())
        return guitarrero::noColour;
    const auto& sections = doc.song().sections;
    const int first = doc.song().sectionAt (head.range().start + 1.0e-6);
    const auto colour = sections[(size_t) first].colour;
    for (size_t i = (size_t) first + 1; i < sections.size() && sections[i].beat < head.range().end - 1.0e-6; ++i)
        if (sections[i].colour != colour)
            return guitarrero::noColour;
    return colour;
}

// --- reference take -------------------------------------------------------------------------

bool Controller::renderGroup (int index)
{
    return hasSong() && head.recorder().renderGroup (index, doc.song(), host.getSampleRate());
}

std::shared_ptr<const guitarrero::TakePeaks> Controller::peaksOfTake (const std::string& file) const
{
    const auto found = doc.edits().peaks.find (file);
    return found != doc.edits().peaks.end() ? found->second : nullptr;
}

bool Controller::chooseTake (int group, guitarrero::BeatRange stretch, int take)
{
    if (head.isTakeRecording() || group < 0 || group >= (int) doc.edits().takes.groups.size())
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
    if (head.isTakeRecording())
        return 0;
    const auto groups = doc.edits().takes.groupsOverlapping (stretch);
    if (groups.empty())
        return 0;

    // The reference take has every choice in it already; the takes go when it is saved.
    const SongDocument::Step step (doc);
    for (const int index : groups)
        head.recorder().commitGroup (index);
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
    if (head.isTakeRecording())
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

    source.guitarLevel = faders.guitarFader();
    source.backingLevel = faders.backingFader();
    for (int i = 0; i < (int) doc.song().stems.size(); ++i)
    {
        const auto stem = faders.stemMix (i);
        source.stemGains.push_back (stem.mute ? 0.0f : stem.gain);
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
    head.allowRecording (newMode == Mode::playback);       // the take is only recorded in playback
    currentMode = newMode;
    if (props != nullptr)
        props->setValue ("mode", currentMode == Mode::live ? 1 : currentMode == Mode::playback ? 2 : 0);
    faders.setBackingHeard (currentMode != Mode::live);
    applyGuitarSource();

    // Live mode never loads the backing; practice and playback need it.
    if (currentMode != Mode::live && host.session().stems().stems() == nullptr)
        loadBackingAndTake();
    sendChangeMessage();
}

void Controller::loadBackingAndTake()
{
    const int generation = ++loadGeneration;
    faders.applyStemMix();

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
        if (loaded.take != nullptr && ! head.isTakeRecording() && host.session().take() == nullptr)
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

void Controller::handleController (int /*channel*/, int controller, int value)
{
    remote.controller (controller, value);
}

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
    if (desk.chainsAreStale())
    {
        desk.forgetChains();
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
    faders.applyStemMix();
    if (! doc.data().switches.empty())
        host.session().selectSlot (guitarrero::slotAt (doc.data().switches, juce::jmax (0.0, head.position())));
    rebuildLaunchList();
    sendChangeMessage();
}

bool Controller::hasUnsavedChanges() const
{
    return doc.edits().dirty() || faders.levelsUnsaved() || desk.hasUnsavedEdits() || store.anyParkedUnsaved();
}

void Controller::save()
{
    saveLevels();

    desk.saveEdits();

    // A take being recorded is left out until it is finished.
    auto edits = doc.close();
    const bool takeWaits = head.isTakeRecording() && edits.takeDirty;
    edits.takeDirty = edits.takeDirty && ! takeWaits;
    store.write (doc.song().id, edits);
    edits.takeDirty = edits.takeDirty || takeWaits;
    doc.open (doc.imported(), std::move (edits));
    store.writeParked();

    if (desk.auditionedTone().empty())
        pushSongToSession (false);
    rebuildLaunchList();
    if (onSaved)
        onSaved();
    sendChangeMessage();
}

// --- housekeeping ----------------------------------------------------------------------------------------

void Controller::timerCallback()
{
    head.tick();

    // Something else may have changed the library folder: the tone server taking
    // in another device's edits, the plugin, the prep tool. Not while there are
    // unsaved edits here, and not in the middle of a pass.
    if (++ticksUntilFolderCheck >= 2 * ticksPerSecond)
    {
        ticksUntilFolderCheck = 0;
        if (! hasUnsavedChanges() && ! head.isTakeRecording() && lib.changedOutside())
            reloadLibrary();
    }
}
