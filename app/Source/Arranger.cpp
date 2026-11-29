#include "Arranger.h"

Arranger::Arranger (AudioHost& audioHost, SongDocument& document, Playhead& playheadToUse, juce::ChangeBroadcaster& screensToTell)
    : host (audioHost), doc (document), head (playheadToUse), screens (screensToTell)
{
}

// --- the range ----------------------------------------------------------------------

bool Arranger::giveRangeTo (int slot)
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

bool Arranger::rangePlays (int slot) const
{
    return head.hasRange() && guitarrero::slotsIn (doc.data().switches, head.range()) == std::vector<int> { slot };
}

namespace
{
    /// The pedal positions a fade goes between.
    std::pair<float, float> fadeEnds (Arranger::Fade fade) noexcept
    {
        switch (fade)
        {
            case Arranger::Fade::in:   return { 0.0f, guitarrero::fullVolume };
            case Arranger::Fade::out:  return { guitarrero::fullVolume, 0.0f };
            case Arranger::Fade::none: break;
        }
        return { guitarrero::fullVolume, guitarrero::fullVolume };
    }
}

bool Arranger::fadeRange (Fade fade)
{
    const auto range = head.range();
    if (range.isEmpty())
        return false;

    const auto [from, to] = fadeEnds (fade);
    doc.edit ([&] (guitarrero::SongUserData& data) { data.volume = guitarrero::fadeStretch (data.volume, range, from, to); });
    return true;
}

bool Arranger::rangeFades (Fade fade) const
{
    const auto [from, to] = fadeEnds (fade);
    return head.hasRange() && guitarrero::fadesAcross (doc.data().volume, head.range(), from, to);
}

guitarrero::BeatRange Arranger::levelStretchFor (guitarrero::BeatRange pad) const noexcept
{
    const auto range = head.range();
    constexpr double near = 1.0e-6;
    if (! range.isEmpty() && pad.start >= range.start - near && pad.end <= range.end + near)
        return range;
    return pad;
}

float Arranger::volumeAt (guitarrero::BeatRange range) const noexcept
{
    return guitarrero::valueAt (doc.data().volume, range.start, guitarrero::fullVolume, false);
}

guitarrero::BeatRange Arranger::copyRangeTo (double beat)
{
    const auto range = head.range();
    if (! doc.hasSong() || range.isEmpty() || head.isTakeRecording() || beat < 0.0 || std::abs (beat - range.start) < 1.0e-9)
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
    changed();
    return target;
}

bool Arranger::clearTakeInRange()
{
    const auto range = head.range();
    const auto playingTake = host.session().take();
    if (! doc.hasSong() || range.isEmpty() || head.isTakeRecording() || playingTake == nullptr)
        return false;

    auto next = std::make_shared<guitarrero::AudioClip> (*playingTake);
    if (! guitarrero::clearTakeStretch (*next, range, next->sampleRate * 60.0 / doc.song().bpm))
        return false;
    const SongDocument::Step step (doc);
    commitTakes (range);
    host.session().setTake (next);
    doc.edits().takeDirty = true;
    changed();
    return true;
}

bool Arranger::setVolumeAcross (guitarrero::BeatRange range, float position)
{
    if (! doc.hasSong() || range.isEmpty())
        return false;
    position = juce::jlimit (0.0f, guitarrero::fullVolume, position);
    doc.edit ([&] (guitarrero::SongUserData& data) { data.volume = guitarrero::fadeStretch (data.volume, range, position, position); });
    return true;
}

// --- automation ----------------------------------------------------------------------------

void Arranger::clearAutomation()
{
    doc.edit ([] (guitarrero::SongUserData& data)
    {
        data.switches.clear();
        data.lanes.clear();
        data.volume.clear();
    });
}

// --- drawing lanes ---------------------------------------------------------------------------

guitarrero::SongLanes Arranger::lanes() const
{
    return { doc.data(), [this] (int slot) { return doc.slotTone (slot); }, [this] (int slot) { return host.session().rack().chain (slot); } };
}

std::vector<Arranger::Lane> Arranger::lanesIn (guitarrero::BeatRange stretch) const { return lanes().lanesIn (stretch); }
bool Arranger::anyControlMovesIn (guitarrero::BeatRange stretch) const              { return lanes().anyControlMovesIn (stretch); }
bool Arranger::laneExists (const Lane& lane) const                                  { return lanes().exists (lane); }
std::vector<guitarrero::AutomationPoint> Arranger::lanePoints (const Lane& lane) const { return lanes().points (lane); }
float Arranger::laneBase (const Lane& lane) const                                   { return lanes().base (lane); }
int Arranger::laneSteps (const Lane& lane) const                                    { return lanes().steps (lane); }

juce::String Arranger::laneName (const Lane& lane) const
{
    return juce::String::fromUTF8 (lanes().name (lane).c_str());
}

juce::String Arranger::laneReading (const Lane& lane, float value) const
{
    return juce::String::fromUTF8 (lanes().reading (lane, value).c_str());
}

bool Arranger::drawLane (const Lane& lane, guitarrero::BeatRange stretch, const std::vector<guitarrero::AutomationPoint>& points)
{
    if (! doc.hasSong() || head.isTakeRecording() || stretch.isEmpty() || points.empty() || ! laneExists (lane))
        return false;
    stretch.end = std::min (stretch.end, doc.song().lengthBeats);
    if (stretch.isEmpty())
        return false;
    const auto drawn = guitarrero::writeStretch (lanePoints (lane), stretch, points, laneBase (lane), laneSteps (lane) > 0);
    doc.edit ([&] (guitarrero::SongUserData& data) { guitarrero::putLanePoints (data, lane, drawn); });
    return true;
}

bool Arranger::resetLane (const Lane& lane, guitarrero::BeatRange stretch)
{
    if (! doc.hasSong() || head.isTakeRecording() || stretch.isEmpty() || ! laneExists (lane))
        return false;
    const auto reset = guitarrero::resetStretch (lanePoints (lane), stretch, laneBase (lane), laneSteps (lane) > 0);
    doc.edit ([&] (guitarrero::SongUserData& data) { guitarrero::putLanePoints (data, lane, reset); });
    return true;
}

bool Arranger::setLanePoints (const Lane& lane, std::vector<guitarrero::AutomationPoint> points)
{
    if (! doc.hasSong() || head.isTakeRecording() || ! laneExists (lane))
        return false;
    guitarrero::tidy (points);
    doc.edit ([&] (guitarrero::SongUserData& data) { guitarrero::putLanePoints (data, lane, std::move (points)); });
    return true;
}

// --- laying the song out ------------------------------------------------------------------

bool Arranger::setSongLength (double lengthBeats)
{
    if (! doc.hasSong() || head.isTakeRecording() || lengthBeats < 1.0 - 1.0e-9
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

bool Arranger::colourRange (std::uint32_t colour)
{
    if (! doc.hasSong() || ! head.hasRange() || rangeColour() == colour)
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

std::uint32_t Arranger::rangeColour() const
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

bool Arranger::renderGroup (int index)
{
    return doc.hasSong() && head.recorder().renderGroup (index, doc.song(), host.getSampleRate());
}

std::shared_ptr<const guitarrero::TakePeaks> Arranger::peaksOfTake (const std::string& file) const
{
    const auto found = doc.edits().peaks.find (file);
    return found != doc.edits().peaks.end() ? found->second : nullptr;
}

bool Arranger::chooseTake (int group, guitarrero::BeatRange stretch, int take)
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
    changed();
    return true;
}

bool Arranger::hasTakesIn (guitarrero::BeatRange stretch) const
{
    return ! doc.edits().takes.groupsOverlapping (stretch).empty();
}

int Arranger::commitTakes (guitarrero::BeatRange stretch)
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
    changed();
    return (int) groups.size();
}

