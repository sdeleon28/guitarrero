#include "guitarrero/SongData.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "JsonUtil.h"
#include "guitarrero/Block.h"

namespace guitarrero
{

using jsonutil::Json;

namespace
{
    /// Points as [beat, value] pairs; anything else is skipped.
    std::vector<AutomationPoint> readPoints (const Json& array)
    {
        std::vector<AutomationPoint> points;
        for (const auto& point : array)
            if (point.is_array() && point.size() == 2 && point[0].is_number() && point[1].is_number())
                points.push_back ({ point[0].get<double>(), point[1].get<float>() });
        return points;
    }

    Json writePoints (const std::vector<AutomationPoint>& points)
    {
        Json array = Json::array();
        for (const auto& point : points)
            array.push_back (Json::array ({ point.beat, point.value }));
        return array;
    }

    bool sameValue (float a, float b) noexcept { return std::fabs (a - b) < 1.0e-6f; }

    /// The value a lane arrives at a beat with: where a jump lands on the beat,
    /// the value before the jump. base before the first point.
    float valueArriving (const std::vector<AutomationPoint>& points, double beat, float base) noexcept
    {
        const auto atOrAfter = std::lower_bound (points.begin(), points.end(), beat,
                                                 [] (const AutomationPoint& p, double b) { return p.beat < b; });
        if (atOrAfter == points.begin())
            return base;
        const auto& before = *(atOrAfter - 1);
        if (atOrAfter == points.end())
            return before.value;
        const double span = atOrAfter->beat - before.beat;
        const double t = span > 0.0 ? (beat - before.beat) / span : 1.0;
        return before.value + (float) t * (atOrAfter->value - before.value);
    }

    /// Before its first point a lane holds base and jumps at the point. An edit that writes
    /// points before it, ending at `end`, holds base up to it too, or the lane would glide
    /// from the edit into it.
    void holdBaseUpToFirstPoint (std::vector<AutomationPoint>& out, const std::vector<AutomationPoint>& existing,
                                 double end, float base)
    {
        if (! existing.empty() && existing.front().beat > end)
            out.push_back ({ existing.front().beat, base });
    }

    /// Drops the points of a tidied, gliding lane that change nothing: one between two
    /// others of the same value, a first one at the base value that nothing glides
    /// away from, and a last one that only holds the value before it.
    void dropRedundantPoints (std::vector<AutomationPoint>& points, float base)
    {
        for (bool dropped = true; dropped;)
        {
            dropped = false;
            for (size_t i = 1; i + 1 < points.size(); ++i)
                if (sameValue (points[i - 1].value, points[i].value) && sameValue (points[i].value, points[i + 1].value))
                {
                    points.erase (points.begin() + (std::ptrdiff_t) i);
                    dropped = true;
                    break;
                }

            if (! points.empty() && sameValue (points.front().value, base)
                && (points.size() == 1 || points[1].beat == points[0].beat || sameValue (points[1].value, base)))
            {
                points.erase (points.begin());
                dropped = true;
            }

            if (points.size() >= 2 && sameValue (points.back().value, points[points.size() - 2].value))
            {
                points.pop_back();
                dropped = true;
            }
        }
    }
}

AutomationLane* SongUserData::findLane (int slot, const std::string& param) noexcept
{
    for (auto& lane : lanes)
        if (lane.slot == slot && lane.param == param)
            return &lane;
    return nullptr;
}

const AutomationLane* SongUserData::findLane (int slot, const std::string& param) const noexcept
{
    for (const auto& lane : lanes)
        if (lane.slot == slot && lane.param == param)
            return &lane;
    return nullptr;
}

StemMix SongUserData::stemMix (const std::string& file) const
{
    const auto it = stems.find (file);
    return it != stems.end() ? it->second : StemMix();
}

bool parseSongUserData (const std::string& text, SongUserData& data, std::string* errorMessage)
{
    Json doc;
    if (! jsonutil::parseObject (text, doc, errorMessage))
        return false;

    SongUserData d;

    const int pc = (int) jsonutil::numberOr (doc, "programChange", 0.0);
    d.programChange = pc >= 1 && pc <= 127 ? pc : 0;

    if (const auto slots = doc.find ("slots"); slots != doc.end() && slots->is_array())
    {
        for (const auto& item : *slots)
        {
            if ((int) d.slots.size() >= maxSongSlots)
                break;
            SlotAssignment slot;
            if (item.is_object())
            {
                slot.tone = jsonutil::stringOr (item, "tone");
                slot.fader = std::clamp ((float) jsonutil::numberOr (item, "fader", 1.0), 0.0f, 4.0f);
                slot.colour = parseColour (jsonutil::stringOr (item, "color"), noColour);
            }
            d.slots.push_back (std::move (slot));
        }
    }

    // The groups' levels belong to the setlist; a song keeps only the colours of their faders.
    // A "fader" here was written when each song had levels of its own, and is let go.
    if (const auto guitars = doc.find ("guitars"); guitars != doc.end() && guitars->is_object())
        d.guitarColour = parseColour (jsonutil::stringOr (*guitars, "color"), noColour);
    if (const auto backing = doc.find ("backing"); backing != doc.end() && backing->is_object())
        d.backingColour = parseColour (jsonutil::stringOr (*backing, "color"), noColour);

    if (const auto switches = doc.find ("switches"); switches != doc.end() && switches->is_array())
        for (const auto& item : *switches)
            if (item.is_object() && item.contains ("beat") && item["beat"].is_number())
                d.switches.push_back ({ item["beat"].get<double>(), (int) jsonutil::numberOr (item, "slot", 0.0) });
    tidy (d.switches);

    if (const auto lanes = doc.find ("automation"); lanes != doc.end() && lanes->is_array())
    {
        for (const auto& item : *lanes)
        {
            if (! item.is_object())
                continue;
            AutomationLane lane;
            lane.slot = (int) jsonutil::numberOr (item, "slot", -1.0);
            lane.param = jsonutil::stringOr (item, "param");
            if (lane.slot < 0 || lane.slot >= maxSongSlots || lane.param.empty())
                continue;

            // From before tones became chains: "delayMix" is now "delay.mix".
            if (lane.param.find ('.') == std::string::npos)
                if (const auto key = legacyKey (lane.param); ! key.empty())
                    lane.param = key;

            if (const auto points = item.find ("points"); points != item.end() && points->is_array())
                lane.points = readPoints (*points);
            tidy (lane.points);

            if (! lane.points.empty() && d.findLane (lane.slot, lane.param) == nullptr)
                d.lanes.push_back (std::move (lane));
        }
    }

    if (const auto volume = doc.find ("volume"); volume != doc.end() && volume->is_array())
    {
        d.volume = readPoints (*volume);
        tidy (d.volume);
        dropRedundantPoints (d.volume, fullVolume);
    }

    if (const auto stems = doc.find ("stems"); stems != doc.end() && stems->is_object())
    {
        for (const auto& [file, item] : stems->items())
        {
            if (! item.is_object())
                continue;
            StemMix mix;
            mix.gain = std::clamp ((float) jsonutil::numberOr (item, "gain", 1.0), 0.0f, 4.0f);
            mix.mute = jsonutil::boolOr (item, "mute", false);
            mix.colour = parseColour (jsonutil::stringOr (item, "color"), noColour);
            d.stems[file] = mix;
        }
    }

    if (const auto click = doc.find ("click"); click != doc.end() && click->is_object())
    {
        d.click.gain = std::clamp ((float) jsonutil::numberOr (*click, "gain", 1.0), 0.0f, 4.0f);
        d.click.mute = jsonutil::boolOr (*click, "mute", true);
        d.click.colour = parseColour (jsonutil::stringOr (*click, "color"), noColour);
    }

    if (const auto names = doc.find ("sectionNames"); names != doc.end() && names->is_array())
        for (const auto& item : *names)
            if (item.is_object())
                if (const auto name = jsonutil::stringOr (item, "name"); ! name.empty())
                    d.sectionNames[jsonutil::numberOr (item, "beat", 0.0)] = name;


    // The structure laid out here, kept only when it covers the song from its first beat.
    if (const auto structure = doc.find ("structure"); structure != doc.end() && structure->is_object())
    {
        SongStructure laid;
        laid.lengthBeats = jsonutil::numberOr (*structure, "lengthBeats", 0.0);
        if (const auto sections = structure->find ("sections"); sections != structure->end() && sections->is_array())
            for (const auto& item : *sections)
                if (item.is_object())
                    laid.sections.push_back ({ jsonutil::stringOr (item, "name"),
                                               std::max (0.0, jsonutil::numberOr (item, "beat", 0.0)),
                                               parseColour (jsonutil::stringOr (item, "color")) });
        std::stable_sort (laid.sections.begin(), laid.sections.end(),
                          [] (const Section& a, const Section& b) { return a.beat < b.beat; });
        if (! laid.sections.empty() && laid.lengthBeats > 0.0)
        {
            laid.sections.front().beat = 0.0;
            setLength (laid, laid.lengthBeats);
            d.structure = std::move (laid);
        }
    }

    d.extra = jsonutil::unknownKeys (doc, { "format", "programChange", "slots", "guitars", "backing", "switches", "automation", "volume", "stems", "click", "sectionNames", "structure" });
    data = std::move (d);
    return true;
}

std::string toJson (const SongUserData& data)
{
    Json doc = jsonutil::startDocument (data.extra);

    if (data.programChange >= 1 && data.programChange <= 127)
        doc["programChange"] = data.programChange;

    Json slots = Json::array();
    for (const auto& slot : data.slots)
    {
        Json item = { { "tone", slot.tone }, { "fader", slot.fader } };
        if (slot.colour != noColour)
            item["color"] = colourToString (slot.colour);
        slots.push_back (std::move (item));
    }
    doc["slots"] = std::move (slots);

    if (data.guitarColour != noColour)
        doc["guitars"] = { { "color", colourToString (data.guitarColour) } };
    if (data.backingColour != noColour)
        doc["backing"] = { { "color", colourToString (data.backingColour) } };

    Json switches = Json::array();
    for (const auto& s : data.switches)
        switches.push_back ({ { "beat", s.beat }, { "slot", s.slot } });
    doc["switches"] = std::move (switches);

    Json lanes = Json::array();
    for (const auto& lane : data.lanes)
    {
        if (lane.points.empty())
            continue;
        lanes.push_back ({ { "slot", lane.slot }, { "param", lane.param }, { "points", writePoints (lane.points) } });
    }
    doc["automation"] = std::move (lanes);

    if (! data.volume.empty())
        doc["volume"] = writePoints (data.volume);

    Json stems = Json::object();
    for (const auto& [file, mix] : data.stems)
    {
        stems[file] = { { "gain", mix.gain }, { "mute", mix.mute } };
        if (mix.colour != noColour)
            stems[file]["color"] = colourToString (mix.colour);
    }
    doc["stems"] = std::move (stems);

    // A click left silent at unity says nothing.
    const StemMix quiet { 1.0f, true };
    if (data.click.gain != quiet.gain || data.click.mute != quiet.mute || data.click.colour != noColour)
    {
        doc["click"] = { { "gain", data.click.gain }, { "mute", data.click.mute } };
        if (data.click.colour != noColour)
            doc["click"]["color"] = colourToString (data.click.colour);
    }

    if (! data.sectionNames.empty())
    {
        Json names = Json::array();
        for (const auto& [beat, name] : data.sectionNames)
            names.push_back ({ { "beat", beat }, { "name", name } });
        doc["sectionNames"] = std::move (names);
    }
    if (data.structure.has_value())
    {
        Json sections = Json::array();
        for (const auto& section : data.structure->sections)
            sections.push_back ({ { "name", section.name }, { "beat", section.beat }, { "color", colourToString (section.colour) } });
        doc["structure"] = { { "lengthBeats", data.structure->lengthBeats }, { "sections", std::move (sections) } };
    }

    return jsonutil::write (doc);
}

int programChangeOf (const Song& song, const SongUserData& data) noexcept
{
    return data.programChange > 0 ? data.programChange : song.programChange;
}

int slotAt (const std::vector<ToneSwitch>& switches, double beat) noexcept
{
    int slot = 0;
    for (const auto& s : switches)
    {
        if (s.beat > beat)
            break;
        slot = s.slot;
    }
    return slot;
}

double nextSwitchAfter (const std::vector<ToneSwitch>& switches, double beat) noexcept
{
    for (const auto& s : switches)
        if (s.beat > beat)
            return s.beat;
    return -1.0;
}

std::vector<int> slotsIn (const std::vector<ToneSwitch>& switches, BeatRange range)
{
    std::vector<int> slots { slotAt (switches, range.start) };
    for (const auto& s : switches)
        if (s.beat > range.start && s.beat < range.end
            && std::find (slots.begin(), slots.end(), s.slot) == slots.end())
            slots.push_back (s.slot);
    return slots;
}

float valueAt (const std::vector<AutomationPoint>& points, double beat, float base, bool isSwitch) noexcept
{
    if (points.empty() || beat < points.front().beat)
        return base;

    // The last point at or before the beat.
    const auto after = std::upper_bound (points.begin(), points.end(), beat,
                                         [] (double b, const AutomationPoint& p) { return b < p.beat; });
    const auto& here = *(after - 1);
    if (after == points.end() || isSwitch)
        return here.value;

    const double span = after->beat - here.beat;
    if (span <= 0.0)
        return after->value;
    const double t = (beat - here.beat) / span;
    return here.value + (float) t * (after->value - here.value);
}

double quantizeBeat (double beat, double grid) noexcept
{
    return grid > 0.0 ? std::round (beat / grid) * grid : beat;
}

void tidy (std::vector<ToneSwitch>& switches)
{
    for (auto& s : switches)
        s.beat = std::max (0.0, s.beat);

    switches.erase (std::remove_if (switches.begin(), switches.end(),
                                    [] (const ToneSwitch& s) { return s.slot < silentSlot || s.slot >= maxSongSlots; }),
                    switches.end());

    std::stable_sort (switches.begin(), switches.end(),
                      [] (const ToneSwitch& a, const ToneSwitch& b) { return a.beat < b.beat; });

    std::vector<ToneSwitch> kept;
    for (size_t i = 0; i < switches.size(); ++i)
    {
        // Of several on one beat only the last has any effect.
        if (i + 1 < switches.size() && switches[i + 1].beat == switches[i].beat)
            continue;
        const int before = kept.empty() ? 0 : kept.back().slot;
        if (switches[i].slot != before)
            kept.push_back (switches[i]);
    }
    switches = std::move (kept);
}

void tidy (std::vector<AutomationPoint>& points)
{
    for (auto& p : points)
    {
        p.beat = std::max (0.0, p.beat);
        p.value = std::clamp (p.value, 0.0f, 1.0f);
    }

    std::stable_sort (points.begin(), points.end(),
                      [] (const AutomationPoint& a, const AutomationPoint& b) { return a.beat < b.beat; });

    std::vector<AutomationPoint> kept;
    for (size_t i = 0; i < points.size();)
    {
        size_t last = i;
        while (last + 1 < points.size() && points[last + 1].beat == points[i].beat)
            ++last;
        kept.push_back (points[i]);
        if (last != i && points[last].value != points[i].value)
            kept.push_back (points[last]);
        i = last + 1;
    }
    points = std::move (kept);
}

std::vector<ToneSwitch> commitSwitchPass (const std::vector<ToneSwitch>& existing, BeatRange range,
                                          int slotAtStart, const std::vector<ToneSwitch>& performed)
{
    const double start = std::max (0.0, range.start);
    double end = std::max (start, range.end);

    // A switch tapped just before stopping can snap to a beat past the stop:
    // the pass reaches as far as its last switch.
    for (const auto& s : performed)
        end = std::max (end, s.beat);

    std::vector<ToneSwitch> out;
    for (const auto& s : existing)
        if (s.beat < start || s.beat >= end)
            out.push_back (s);

    // Order matters for entries on the same beat: tidy() keeps the last one.
    std::vector<ToneSwitch> pass;
    pass.push_back ({ end, slotAt (existing, end) });   // carry on as before after the pass
    pass.push_back ({ start, slotAtStart });
    for (const auto& s : performed)
        pass.push_back ({ std::max (start, s.beat), s.slot });

    // The pass goes after what was there, so on a shared beat the pass wins.
    out.insert (out.end(), pass.begin(), pass.end());
    tidy (out);
    return out;
}

std::vector<ToneSwitch> giveStretchTo (const std::vector<ToneSwitch>& existing, BeatRange range, int slot)
{
    if (range.isEmpty())
        return existing;
    return commitSwitchPass (existing, range, slot, {});
}

namespace
{
    bool validSongSlot (int slot) noexcept { return slot >= 0 && slot < maxSongSlots; }

    void dropTrailingEmptySlots (SongUserData& data)
    {
        while (! data.slots.empty() && data.slots.back().tone.empty())
            data.slots.pop_back();
    }
}

void swapSlots (SongUserData& data, int a, int b)
{
    if (a == b || ! validSongSlot (a) || ! validSongSlot (b))
        return;
    if ((int) data.slots.size() <= std::max (a, b))
        data.slots.resize ((size_t) std::max (a, b) + 1);
    std::swap (data.slots[(size_t) a], data.slots[(size_t) b]);

    const auto other = [a, b] (int slot) { return slot == a ? b : slot == b ? a : slot; };

    // Before its first switch a song plays slot 0; say so outright, since slot 0 may be moving.
    if (! data.switches.empty() && data.switches.front().beat > 0.0)
        data.switches.insert (data.switches.begin(), { 0.0, 0 });
    for (auto& s : data.switches)
        s.slot = other (s.slot);
    tidy (data.switches);

    for (auto& lane : data.lanes)
        lane.slot = other (lane.slot);
    dropTrailingEmptySlots (data);
}

void clearSlot (SongUserData& data, int slot)
{
    if (! validSongSlot (slot) || slot >= (int) data.slots.size())
        return;
    data.slots[(size_t) slot] = {};
    data.lanes.erase (std::remove_if (data.lanes.begin(), data.lanes.end(), [slot] (const AutomationLane& l) { return l.slot == slot; }),
                      data.lanes.end());

    // Before its first switch a song plays slot 0; say so outright, since slot 0 may be the one going.
    if (! data.switches.empty() && data.switches.front().beat > 0.0)
        data.switches.insert (data.switches.begin(), { 0.0, 0 });
    for (auto& s : data.switches)
        if (s.slot == slot)
            s.slot = silentSlot;
    tidy (data.switches);
    dropTrailingEmptySlots (data);
}

void copySlot (SongUserData& data, int from, int to, const std::string& toneId)
{
    if (from == to || ! validSongSlot (from) || ! validSongSlot (to) || from >= (int) data.slots.size())
        return;
    if ((int) data.slots.size() <= to)
        data.slots.resize ((size_t) to + 1);
    data.slots[(size_t) to] = data.slots[(size_t) from];
    data.slots[(size_t) to].tone = toneId;

    data.lanes.erase (std::remove_if (data.lanes.begin(), data.lanes.end(), [to] (const AutomationLane& l) { return l.slot == to; }),
                      data.lanes.end());
    std::vector<AutomationLane> copies;
    for (const auto& lane : data.lanes)
        if (lane.slot == from)
            copies.push_back ({ to, lane.param, lane.points });
    data.lanes.insert (data.lanes.end(), copies.begin(), copies.end());
    dropTrailingEmptySlots (data);
}

std::vector<AutomationPoint> commitLanePass (const std::vector<AutomationPoint>& existing, BeatRange range,
                                             const std::vector<AutomationPoint>& performed, float base, bool isSwitch)
{
    if (performed.empty())
        return existing;

    const double start = std::max (0.0, range.start);
    double end = std::max (start, range.end);
    for (const auto& p : performed)
        end = std::max (end, p.beat);

    const float valueBeforePass = valueAt (existing, start, base, isSwitch);
    const float valueAfterPass = valueAt (existing, end, base, isSwitch);

    std::vector<AutomationPoint> out;
    bool hadEarlierPoints = false;
    for (const auto& p : existing)
    {
        if (p.beat < start)
        {
            out.push_back (p);
            hadEarlierPoints = true;
        }
    }

    // Hold the earlier automation up to the pass, so it does not start gliding
    // towards the first recorded value from wherever its last point was.
    if (hadEarlierPoints)
        out.push_back ({ start, valueBeforePass });

    float lastValue = valueBeforePass;
    for (const auto& p : performed)
    {
        out.push_back ({ std::max (start, p.beat), p.value });
        lastValue = p.value;
    }

    // Hold the last recorded value to the end of the pass, then return to what
    // the lane did there before.
    out.push_back ({ end, lastValue });
    out.push_back ({ end, valueAfterPass });
    if (! isSwitch)
        holdBaseUpToFirstPoint (out, existing, end, base);

    for (const auto& p : existing)
        if (p.beat > end)
            out.push_back (p);

    tidy (out);
    return out;
}

const std::vector<std::uint32_t>& sectionPalette()
{
    static const std::vector<std::uint32_t> colours {
        0x545452, 0x7a7a7a, 0xc8c8c8, 0x8688aa, 0xa27840, 0xc69e6e, 0x5660c6, 0x848ae0, 0x9448ca,
        0xd8386e, 0xd82e22, 0xfe5604, 0xd89c0e, 0x729812, 0x009c44, 0x00a692, 0x0098d6, 0xbc76f0,
        0xe0668e, 0xec6054, 0xfe823c, 0xe4b64c, 0xa0c04a, 0x3eb860, 0x42d2b6, 0x44c8fe, 0xd0b8da,
    };
    return colours;
}

SongStructure structureOf (const Song& song, const SongUserData& data)
{
    if (data.structure.has_value())
        return *data.structure;
    return { song.lengthBeats, song.sections };
}

Song withStructure (Song song, const SongUserData& data)
{
    if (data.structure.has_value())
    {
        song.lengthBeats = data.structure->lengthBeats;
        song.sections = data.structure->sections;
    }
    return song;
}

namespace
{
    constexpr double sameBeat = 1.0e-6;

    /// The section a beat falls in.
    size_t sectionIndexAt (const SongStructure& structure, double beat)
    {
        size_t index = 0;
        for (size_t i = 1; i < structure.sections.size(); ++i)
            if (structure.sections[i].beat <= beat + sameBeat)
                index = i;
        return index;
    }
}

void colourStretch (SongStructure& structure, BeatRange range, std::uint32_t colour)
{
    range.start = std::clamp (range.start, 0.0, structure.lengthBeats);
    range.end = std::clamp (range.end, range.start, structure.lengthBeats);
    if (range.isEmpty() || structure.sections.empty())
        return;

    // The section a cut falls in goes on on the other side of it, under the same name.
    const auto cut = [&structure] (double beat)
    {
        if (beat >= structure.lengthBeats - sameBeat)
            return;
        const size_t index = sectionIndexAt (structure, beat);
        if (std::abs (structure.sections[index].beat - beat) <= sameBeat)
            return;
        auto piece = structure.sections[index];
        piece.beat = beat;
        structure.sections.insert (structure.sections.begin() + (std::ptrdiff_t) index + 1, piece);
    };
    cut (range.end);
    cut (range.start);

    for (auto& section : structure.sections)
        if (section.beat >= range.start - sameBeat && section.beat < range.end - sameBeat)
            section.colour = colour;

    // Where the stretch now meets the same section, there is no cut any more.
    const auto heal = [&structure] (double beat)
    {
        for (size_t i = 1; i < structure.sections.size(); ++i)
            if (std::abs (structure.sections[i].beat - beat) <= sameBeat)
            {
                const auto& before = structure.sections[i - 1];
                if (before.name == structure.sections[i].name && before.colour == structure.sections[i].colour)
                    structure.sections.erase (structure.sections.begin() + (std::ptrdiff_t) i);
                return;
            }
    };
    heal (range.end);
    heal (range.start);
}

void setLength (SongStructure& structure, double lengthBeats)
{
    structure.lengthBeats = std::max (1.0, lengthBeats);
    if (structure.sections.empty())
        structure.sections.push_back ({});
    structure.sections.front().beat = 0.0;
    structure.sections.erase (std::remove_if (structure.sections.begin() + 1, structure.sections.end(),
                                              [&structure] (const Section& section)
                                              { return section.beat >= structure.lengthBeats - sameBeat; }),
                              structure.sections.end());
}

std::vector<AutomationPoint> fadeStretch (const std::vector<AutomationPoint>& existing, BeatRange range, float from, float to)
{
    if (range.isEmpty())
        return existing;

    const double start = std::max (0.0, range.start), end = std::max (start, range.end);
    from = std::clamp (from, 0.0f, 1.0f);
    to = std::clamp (to, 0.0f, 1.0f);

    // Whatever led up to the stretch arrives as it did, then jumps to the start of the
    // line; at its end the volume jumps back to what it did there before.
    std::vector<AutomationPoint> out;
    for (const auto& p : existing)
        if (p.beat < start)
            out.push_back (p);
    out.push_back ({ start, valueArriving (existing, start, fullVolume) });
    out.push_back ({ start, from });
    out.push_back ({ end, to });
    out.push_back ({ end, valueAt (existing, end, fullVolume, false) });
    holdBaseUpToFirstPoint (out, existing, end, fullVolume);
    for (const auto& p : existing)
        if (p.beat > end)
            out.push_back (p);

    tidy (out);
    dropRedundantPoints (out, fullVolume);
    return out;
}

bool fadesAcross (const std::vector<AutomationPoint>& points, BeatRange range, float from, float to) noexcept
{
    if (range.isEmpty())
        return false;
    for (const auto& p : points)
        if (p.beat > range.start && p.beat < range.end)
            return false;
    constexpr float near = 1.0e-4f;
    return std::fabs (valueAt (points, range.start, fullVolume, false) - from) < near
        && std::fabs (valueArriving (points, range.end, fullVolume) - to) < near;
}

void copyStretch (SongUserData& data, BeatRange from, double to,
                  const std::function<float (const AutomationLane&)>& baseOf)
{
    const double length = from.end - from.start;
    if (length <= 0.0 || to < 0.0)
        return;
    const BeatRange target { to, to + length };
    const double shift = to - from.start;
    const auto inside = [&from] (double beat) { return beat > from.start && beat < from.end; };

    // Which tone plays: the one live at the start of the stretch, then its switches.
    {
        std::vector<ToneSwitch> performed;
        for (const auto& s : data.switches)
            if (inside (s.beat))
                performed.push_back ({ s.beat + shift, s.slot });
        data.switches = commitSwitchPass (data.switches, target, slotAt (data.switches, from.start), performed);
    }

    // A lane as it goes across the stretch: from its value at the start, through its
    // points, to the value it arrives at the end with.
    const auto pass = [&] (const std::vector<AutomationPoint>& points, float base, bool isSwitch)
    {
        std::vector<AutomationPoint> performed { { target.start, valueAt (points, from.start, base, isSwitch) } };
        for (const auto& p : points)
            if (inside (p.beat))
                performed.push_back ({ p.beat + shift, p.value });

        const auto atOrAfter = std::lower_bound (points.begin(), points.end(), from.end,
                                                 [] (const AutomationPoint& p, double b) { return p.beat < b; });
        const float arriving = isSwitch ? (atOrAfter == points.begin() ? base : (atOrAfter - 1)->value)
                                        : valueArriving (points, from.end, base);
        performed.push_back ({ target.end, arriving });
        return commitLanePass (points, target, performed, base, isSwitch);
    };

    for (auto& lane : data.lanes)
        if (! lane.points.empty())
            lane.points = pass (lane.points, baseOf ? baseOf (lane) : 0.0f, isSwitchKey (lane.param));

    if (! data.volume.empty())
    {
        data.volume = pass (data.volume, fullVolume, false);
        dropRedundantPoints (data.volume, fullVolume);
    }
}

std::string sectionNameOf (const Song& song, const SongUserData& data, int index)
{
    if (index < 0 || index >= (int) song.sections.size())
        return {};
    const auto& section = song.sections[(size_t) index];
    const auto found = data.sectionNames.find (section.beat);
    return found != data.sectionNames.end() ? found->second : section.name;
}

void renameSection (const Song& song, SongUserData& data, int index, const std::string& name)
{
    if (index < 0 || index >= (int) song.sections.size())
        return;
    const auto& section = song.sections[(size_t) index];
    if (name.empty() || name == section.name)
        data.sectionNames.erase (section.beat);
    else
        data.sectionNames[section.beat] = name;
}

// --- Drawing automation -----------------------------------------------------------

float valueArrivingAt (const std::vector<AutomationPoint>& points, double beat, float base, bool stepped) noexcept
{
    if (! stepped)
        return valueArriving (points, beat, base);
    const auto atOrAfter = std::lower_bound (points.begin(), points.end(), beat,
                                             [] (const AutomationPoint& p, double b) { return p.beat < b; });
    return atOrAfter == points.begin() ? base : (atOrAfter - 1)->value;
}

std::vector<AutomationPoint> writeStretch (const std::vector<AutomationPoint>& existing, BeatRange range,
                                          std::vector<AutomationPoint> drawn, float base, bool stepped)
{
    if (range.isEmpty() || drawn.empty())
        return existing;

    const double start = std::max (0.0, range.start), end = std::max (start, range.end);
    for (auto& p : drawn)
    {
        p.beat = std::clamp (p.beat, start, end);
        p.value = std::clamp (p.value, 0.0f, 1.0f);
    }
    std::stable_sort (drawn.begin(), drawn.end(), [] (const AutomationPoint& a, const AutomationPoint& b) { return a.beat < b.beat; });

    // Whatever led up to the stretch arrives as it did, then jumps to the drawn line;
    // at its end the lane jumps back to what it did there before.
    std::vector<AutomationPoint> out;
    for (const auto& p : existing)
        if (p.beat < start)
            out.push_back (p);
    out.push_back ({ start, valueArrivingAt (existing, start, base, stepped) });
    if (drawn.front().beat > start)
        out.push_back ({ start, drawn.front().value });
    out.insert (out.end(), drawn.begin(), drawn.end());
    if (drawn.back().beat < end)
        out.push_back ({ end, drawn.back().value });
    out.push_back ({ end, valueAt (existing, end, base, stepped) });
    holdBaseUpToFirstPoint (out, existing, end, base);
    for (const auto& p : existing)
        if (p.beat > end)
            out.push_back (p);

    // Of several drawn points on one beat the first and last are kept, which is a jump.
    tidy (out);
    dropRedundantPoints (out, base);
    return out;
}

std::vector<AutomationPoint> resetStretch (const std::vector<AutomationPoint>& existing, BeatRange range,
                                          float base, bool stepped)
{
    if (range.isEmpty())
        return existing;
    const float arriving = valueArrivingAt (existing, std::max (0.0, range.start), base, stepped);
    return writeStretch (existing, range, { { range.start, arriving } }, base, stepped);
}

namespace
{
    /// Drops the points of a gliding line that stay within tolerance of the straight
    /// line between the ones either side of them (Ramer-Douglas-Peucker, measured in value).
    std::vector<AutomationPoint> simplified (const std::vector<AutomationPoint>& line, float tolerance)
    {
        if (line.size() < 3)
            return line;
        std::vector<bool> keep (line.size(), false);
        keep.front() = keep.back() = true;

        std::vector<std::pair<size_t, size_t>> spans { { 0, line.size() - 1 } };
        while (! spans.empty())
        {
            const auto [a, b] = spans.back();
            spans.pop_back();
            float furthest = 0.0f;
            size_t at = a;
            for (size_t i = a + 1; i < b; ++i)
            {
                const double span = line[b].beat - line[a].beat;
                const double t = span > 0.0 ? (line[i].beat - line[a].beat) / span : 0.0;
                const float onLine = line[a].value + (float) t * (line[b].value - line[a].value);
                const float off = std::fabs (line[i].value - onLine);
                if (off > furthest)
                {
                    furthest = off;
                    at = i;
                }
            }
            if (furthest > tolerance)
            {
                keep[at] = true;
                spans.push_back ({ a, at });
                spans.push_back ({ at, b });
            }
        }

        std::vector<AutomationPoint> out;
        for (size_t i = 0; i < line.size(); ++i)
            if (keep[i])
                out.push_back (line[i]);
        return out;
    }
}

DrawnStretch drawnStretch (const std::vector<AutomationPoint>& stroke, BeatRange within, double grid, int steps)
{
    if (stroke.empty() || within.isEmpty())
        return {};

    // With no grid the stroke is gathered into fine cells, then thinned out.
    constexpr double fineCell = 1.0 / 32.0;
    const bool free = grid <= 0.0;
    const double cell = free ? fineCell : grid;
    const double length = within.end - within.start;
    const int numCells = std::max (1, (int) std::ceil (length / cell - 1.0e-9));
    const auto cellOf = [&] (double beat) { return std::clamp ((int) std::floor ((beat - within.start) / cell + 1.0e-9), 0, numCells - 1); };
    const auto cellStart = [&] (int k) { return within.start + k * cell; };

    // The last value the stroke had in each cell it touched.
    std::map<int, float> touched;
    for (const auto& p : stroke)
        touched[cellOf (p.beat)] = std::clamp (p.value, 0.0f, 1.0f);

    // Cells skipped over by a quick stroke take a value on the way between their neighbours.
    const int first = touched.begin()->first, last = touched.rbegin()->first;
    std::vector<float> values ((size_t) (last - first + 1));
    for (auto it = touched.begin(); it != touched.end(); ++it)
    {
        values[(size_t) (it->first - first)] = it->second;
        const auto next = std::next (it);
        if (next == touched.end())
            break;
        for (int k = it->first + 1; k < next->first; ++k)
        {
            const float t = (float) (k - it->first) / (float) (next->first - it->first);
            values[(size_t) (k - first)] = it->second + t * (next->second - it->second);
        }
    }

    DrawnStretch drawn;
    drawn.stretch = { cellStart (first), std::min (within.end, cellStart (last + 1)) };

    if (steps >= 2)
    {
        // A choice holds across its cells, and the lane jumps from one to the next.
        float previous = -1.0f;
        for (size_t i = 0; i < values.size(); ++i)
        {
            const float v = stepValue (stepOf (values[i], steps), steps);
            const double at = cellStart (first + (int) i);
            if (previous >= 0.0f && v != previous)
                drawn.points.push_back ({ at, previous });
            if (v != previous)
                drawn.points.push_back ({ at, v });
            previous = v;
        }
        drawn.points.push_back ({ drawn.stretch.end, previous });
        return drawn;
    }

    for (size_t i = 0; i < values.size(); ++i)
        drawn.points.push_back ({ cellStart (first + (int) i), values[i] });
    drawn.points.push_back ({ drawn.stretch.end, values.back() });
    if (free)
        drawn.points = simplified (drawn.points, 0.01f);
    return drawn;
}

int addPoint (std::vector<AutomationPoint>& points, double beat, float base, bool stepped, BeatRange keep)
{
    beat = std::max (0.0, beat);

    // Pins the lane at a beat without changing how it sounds.
    const auto pin = [&] (double at)
    {
        if (points.empty())
        {
            points.push_back ({ at, base });
            return;
        }
        for (const auto& p : points)
            if (p.beat == at)
                return;
        if (at < points.front().beat)
        {
            // Before the first point the lane holds base and jumps there; it still must.
            const auto firstBeat = points.front().beat;
            std::vector<AutomationPoint> out { { at, base }, { firstBeat, base } };
            out.insert (out.end(), points.begin(), points.end());
            points = std::move (out);
            tidy (points);
            return;
        }
        const AutomationPoint added { at, valueAt (points, at, base, stepped) };
        points.insert (std::upper_bound (points.begin(), points.end(), at,
                                         [] (double b, const AutomationPoint& p) { return b < p.beat; }), added);
    };

    if (! keep.isEmpty())
    {
        pin (std::max (0.0, keep.start));
        pin (std::max (0.0, keep.end));
    }
    pin (beat);

    for (size_t i = 0; i < points.size(); ++i)
        if (points[i].beat == beat)
            return (int) i;
    return -1;
}

void movePoint (std::vector<AutomationPoint>& points, int index, double beat, float value)
{
    if (index < 0 || index >= (int) points.size())
        return;
    const auto i = (size_t) index;
    double lowest = 0.0, highest = beat;
    if (i > 0)
        lowest = points[i - 1].beat;
    if (i + 1 < points.size())
        highest = points[i + 1].beat;
    points[i].beat = std::clamp (beat, lowest, std::max (lowest, highest));
    points[i].value = std::clamp (value, 0.0f, 1.0f);
}

void shiftSegment (std::vector<AutomationPoint>& points, int index, float delta)
{
    if (index < 0 || index + 1 >= (int) points.size())
        return;
    // Both ends move by the same amount, as far as the nearer of them can go.
    auto& a = points[(size_t) index];
    auto& b = points[(size_t) index + 1];
    delta = std::clamp (delta, -std::min (a.value, b.value), 1.0f - std::max (a.value, b.value));
    a.value += delta;
    b.value += delta;
}

bool movesWithin (const std::vector<AutomationPoint>& points, BeatRange range, float base, bool stepped) noexcept
{
    if (range.isEmpty() || points.empty())
        return false;
    const float atStart = valueAt (points, range.start, base, stepped);
    if (! sameValue (atStart, valueArrivingAt (points, range.start, base, stepped)))
        return true;
    for (const auto& p : points)
        if (p.beat > range.start && p.beat < range.end && ! sameValue (p.value, atStart))
            return true;
    return ! sameValue (valueArrivingAt (points, range.end, base, stepped), atStart);
}

} // namespace guitarrero
