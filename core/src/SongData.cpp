#include "guitarrero/SongData.h"

#include <algorithm>
#include <cmath>

#include "JsonUtil.h"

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

    d.extra = jsonutil::unknownKeys (doc, { "format", "programChange", "slots", "guitars", "backing", "switches", "automation", "volume", "stems" });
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

    for (const auto& p : existing)
        if (p.beat > end)
            out.push_back (p);

    tidy (out);
    return out;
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

void AutomationRecorder::start (double beat, int liveSlot)
{
    recording = true;
    startBeat = lastBeat = std::max (0.0, beat);
    slotAtStart = liveSlot;
    performedSwitches.clear();
    touched.clear();
}

bool AutomationRecorder::tick (double beat, bool playing) noexcept
{
    if (! recording)
        return false;

    // Stopped, gone backwards, or leapt further than playback could have got
    // between two ticks: the continuous stretch is over.
    constexpr double furthestStep = 2.0;
    const double here = std::max (0.0, beat);
    if (! playing || here < lastBeat - 1.0e-6 || here > lastBeat + furthestStep)
        return false;

    lastBeat = here;
    return true;
}

void AutomationRecorder::switchedTo (int slot, double beat)
{
    if (! recording || slot < 0 || slot >= maxSongSlots)
        return;
    performedSwitches.push_back ({ std::max (startBeat, quantizeBeat (beat, grid)), slot });
}

void AutomationRecorder::paramMoved (int slot, const std::string& key, float value, double beat)
{
    if (! recording || slot < 0 || slot >= maxSongSlots || key.find ('.') == std::string::npos)
        return;

    const double here = std::max (startBeat, beat);
    Touched* entry = nullptr;
    for (auto& t : touched)
        if (t.slot == slot && t.key == key)
            entry = &t;

    if (entry == nullptr)
    {
        touched.push_back ({ slot, key, here, {} });
        entry = &touched.back();
    }

    // Moves closer together than this are one move; keep the latest value.
    constexpr double closest = 1.0 / 32.0;
    value = std::clamp (value, 0.0f, 1.0f);
    if (! entry->points.empty() && here - entry->points.back().beat < closest)
        entry->points.back().value = value;
    else
        entry->points.push_back ({ here, value });
}

bool AutomationRecorder::isTouched (int slot, const std::string& key) const noexcept
{
    for (const auto& t : touched)
        if (t.slot == slot && t.key == key)
            return true;
    return false;
}

void AutomationRecorder::cancel() noexcept
{
    recording = false;
    performedSwitches.clear();
    touched.clear();
}

bool AutomationRecorder::finish (SongUserData& data, const std::function<float (int, const std::string&)>& baseValue)
{
    if (! recording)
        return false;
    recording = false;

    bool changed = false;
    const BeatRange range { startBeat, lastBeat };

    if (! range.isEmpty() || ! performedSwitches.empty())
    {
        auto switches = commitSwitchPass (data.switches, range, slotAtStart, performedSwitches);
        const auto same = [] (const ToneSwitch& a, const ToneSwitch& b) { return a.beat == b.beat && a.slot == b.slot; };
        if (! std::equal (switches.begin(), switches.end(), data.switches.begin(), data.switches.end(), same))
        {
            data.switches = std::move (switches);
            changed = true;
        }
    }

    for (const auto& t : touched)
    {
        AutomationLane* lane = data.findLane (t.slot, t.key);
        if (lane == nullptr)
        {
            data.lanes.push_back ({ t.slot, t.key, {} });
            lane = &data.lanes.back();
        }
        const float base = baseValue ? baseValue (t.slot, t.key) : 0.5f;
        lane->points = commitLanePass (lane->points, { t.firstBeat, lastBeat }, t.points, base, isSwitchKey (t.key));
        changed = true;
    }

    performedSwitches.clear();
    touched.clear();
    return changed;
}

} // namespace guitarrero
