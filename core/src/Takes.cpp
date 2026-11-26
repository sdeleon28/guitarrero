#include "guitarrero/Takes.h"

#include <algorithm>
#include <cmath>

#include "JsonUtil.h"

namespace guitarrero
{

using jsonutil::Json;

namespace
{
    constexpr double crossfadeSeconds = 0.005;
    constexpr std::int64_t frameSlack = 2;      // rounding between beats and frames
    constexpr double near = 1.0e-6;             // beats
}

// --- LoopRecording ---------------------------------------------------------------------

LoopRecording::LoopRecording (BeatRange loop, std::int64_t startFrame, std::int64_t numFrames, double sampleRate, int maxPasses)
    : range (loop), start (startFrame), frames (std::max<std::int64_t> (1, numFrames)),
      rate (sampleRate > 0.0 ? sampleRate : 48000.0), capacity (std::max (1, maxPasses)),
      audio ((size_t) (capacity * frames), 0.0f),
      first (std::make_unique<std::atomic<std::int64_t>[]> ((size_t) capacity)),
      last (std::make_unique<std::atomic<std::int64_t>[]> ((size_t) capacity))
{
    for (int i = 0; i < capacity; ++i)
    {
        peaks.push_back (std::make_shared<TakePeaks> (frames, rate));
        first[(size_t) i].store (-1, std::memory_order_relaxed);
        last[(size_t) i].store (-1, std::memory_order_relaxed);
    }
}

void LoopRecording::write (std::int64_t songFirstFrame, const float* samples, int numSamples, int lateBy) noexcept
{
    const std::int64_t r0 = songFirstFrame - start;     // where in the loop the first sample belongs
    const int pass = current.load (std::memory_order_relaxed);

    // The end of the previous pass, arriving after the playhead came round.
    if (pass > 0 && pass - 1 < capacity && lateBy > 0)
    {
        const std::int64_t from = std::max<std::int64_t> (0, -lateBy - r0);
        const std::int64_t to = std::min<std::int64_t> (numSamples, -r0);
        if (to > from)
        {
            const int previous = pass - 1;
            const std::int64_t at = r0 + from + frames;
            std::copy (samples + from, samples + to, audio.data() + (size_t) (previous * frames + at));
            peaks[(size_t) previous]->wrote (at, samples + from, (int) (to - from));
            last[(size_t) previous].store (std::max (last[(size_t) previous].load (std::memory_order_relaxed), r0 + to - 1 + frames),
                                           std::memory_order_relaxed);
        }
    }

    if (pass >= capacity)
        return;

    const std::int64_t from = std::max<std::int64_t> (0, -r0);
    const std::int64_t to = std::min<std::int64_t> (numSamples, frames - r0);
    if (to <= from)
        return;

    std::copy (samples + from, samples + to, audio.data() + (size_t) (pass * frames + r0 + from));
    peaks[(size_t) pass]->wrote (r0 + from, samples + from, (int) (to - from));
    if (first[(size_t) pass].load (std::memory_order_relaxed) < 0)
        first[(size_t) pass].store (r0 + from, std::memory_order_relaxed);
    last[(size_t) pass].store (r0 + to - 1, std::memory_order_relaxed);
}

void LoopRecording::jumped() noexcept
{
    const int pass = current.load (std::memory_order_relaxed);
    if (pass < capacity && first[(size_t) pass].load (std::memory_order_relaxed) >= 0)
        current.store (pass + 1, std::memory_order_relaxed);
}

std::shared_ptr<const TakePeaks> LoopRecording::peaksOf (int pass) const
{
    return pass >= 0 && pass < capacity ? peaks[(size_t) pass] : nullptr;
}

bool LoopRecording::isComplete (int pass) const noexcept
{
    if (pass < 0 || pass >= capacity)
        return false;
    const auto from = first[(size_t) pass].load (std::memory_order_relaxed);
    const auto to = last[(size_t) pass].load (std::memory_order_relaxed);
    return from >= 0 && from <= frameSlack && to >= frames - 1 - frameSlack;
}

std::vector<int> LoopRecording::completePasses() const
{
    std::vector<int> passes;
    for (int i = 0; i < capacity; ++i)
        if (isComplete (i))
            passes.push_back (i);
    return passes;
}

std::shared_ptr<AudioClip> LoopRecording::takeOf (int pass) const
{
    if (pass < 0 || pass >= capacity)
        return nullptr;
    auto clip = std::make_shared<AudioClip>();
    clip->channels = 1;
    clip->sampleRate = rate;
    const auto begin = audio.begin() + (std::ptrdiff_t) (pass * frames);
    clip->pcmFloat.assign (begin, begin + (std::ptrdiff_t) frames);
    return clip;
}

// --- TakeGroup ------------------------------------------------------------------------------

int TakeGroup::takeAt (double beat) const noexcept
{
    for (const auto& segment : comp)
        if (beat >= segment.start && beat < segment.end)
            return segment.take;
    return -1;
}

std::vector<int> TakeGroup::takesIn (BeatRange stretch) const
{
    std::vector<int> found;
    for (const auto& segment : comp)
        if (segment.end > stretch.start + near && segment.start < stretch.end - near
            && (found.empty() || found.back() != segment.take))
            found.push_back (segment.take);
    return found;
}

void TakeGroup::choose (BeatRange stretch, int take)
{
    stretch.start = std::max (stretch.start, range.start);
    stretch.end = std::min (stretch.end, range.end);
    if (stretch.end - stretch.start < near || take < 0 || take >= (int) takes.size())
        return;

    // What was there outside the stretch stays; the stretch is the chosen take's.
    std::vector<TakeSegment> next;
    for (const auto& segment : comp)
    {
        if (segment.start < stretch.start - near)
            next.push_back ({ segment.start, std::min (segment.end, stretch.start), segment.take });
        if (segment.end > stretch.end + near)
            next.push_back ({ std::max (segment.start, stretch.end), segment.end, segment.take });
    }
    next.push_back ({ stretch.start, stretch.end, take });
    std::sort (next.begin(), next.end(), [] (const auto& a, const auto& b) { return a.start < b.start; });

    // Neighbours playing the same take are one stretch.
    comp.clear();
    for (const auto& segment : next)
    {
        if (segment.end - segment.start < near)
            continue;
        if (! comp.empty() && comp.back().take == segment.take && std::fabs (comp.back().end - segment.start) < near)
            comp.back().end = segment.end;
        else
            comp.push_back (segment);
    }
}

// --- SongTakes -------------------------------------------------------------------------------

int SongTakes::groupAt (double beat) const noexcept
{
    for (int i = 0; i < (int) groups.size(); ++i)
        if (groups[(size_t) i].range.contains (beat))
            return i;
    return -1;
}

std::vector<int> SongTakes::groupsOverlapping (BeatRange stretch) const
{
    std::vector<int> found;
    for (int i = (int) groups.size() - 1; i >= 0; --i)
    {
        const auto& range = groups[(size_t) i].range;
        if (range.end > stretch.start + near && range.start < stretch.end - near)
            found.push_back (i);
    }
    return found;
}

int SongTakes::addTakes (BeatRange range, int count)
{
    int index = -1;
    for (int i = 0; i < (int) groups.size(); ++i)
        if (std::fabs (groups[(size_t) i].range.start - range.start) < near && std::fabs (groups[(size_t) i].range.end - range.end) < near)
            index = i;

    if (index < 0)
    {
        TakeGroup group;
        group.id = "loop-" + std::to_string (nextGroup++);
        group.range = range;
        groups.push_back (std::move (group));
        index = (int) groups.size() - 1;
    }

    auto& group = groups[(size_t) index];
    for (int i = 0; i < count; ++i)
        group.takes.push_back (group.id + "-" + std::to_string (group.takes.size() + 1) + ".flac");
    if (! group.takes.empty())
        group.comp = { { group.range.start, group.range.end, (int) group.takes.size() - 1 } };
    return index;
}

std::string toJson (const SongTakes& takes)
{
    Json doc = Json::object();
    doc["format"] = 1;
    doc["nextGroup"] = takes.nextGroup;
    Json groups = Json::array();
    for (const auto& group : takes.groups)
    {
        Json comp = Json::array();
        for (const auto& segment : group.comp)
            comp.push_back ({ segment.start, segment.end, segment.take });
        groups.push_back ({ { "id", group.id }, { "start", group.range.start }, { "end", group.range.end },
                            { "takes", group.takes }, { "comp", std::move (comp) } });
    }
    doc["groups"] = std::move (groups);
    return jsonutil::write (doc);
}

bool parseSongTakes (const std::string& text, SongTakes& takes)
{
    Json doc;
    if (! jsonutil::parseObject (text, doc, nullptr))
        return false;

    SongTakes parsed;
    parsed.nextGroup = std::max (1, (int) jsonutil::numberOr (doc, "nextGroup", 1.0));
    if (const auto groups = doc.find ("groups"); groups != doc.end() && groups->is_array())
    {
        for (const auto& item : *groups)
        {
            if (! item.is_object())
                continue;
            TakeGroup group;
            group.id = jsonutil::stringOr (item, "id");
            group.range = { jsonutil::numberOr (item, "start", 0.0), jsonutil::numberOr (item, "end", 0.0) };
            if (const auto files = item.find ("takes"); files != item.end() && files->is_array())
                for (const auto& file : *files)
                    if (file.is_string() && ! file.get<std::string>().empty())
                        group.takes.push_back (file.get<std::string>());
            if (group.id.empty() || group.range.isEmpty() || group.takes.empty())
                continue;

            // The comp is taken in as a series of choices, so whatever it says comes out whole and in order.
            group.comp = { { group.range.start, group.range.end, (int) group.takes.size() - 1 } };
            if (const auto comp = item.find ("comp"); comp != item.end() && comp->is_array())
                for (const auto& segment : *comp)
                    if (segment.is_array() && segment.size() == 3 && segment[0].is_number() && segment[1].is_number() && segment[2].is_number())
                        group.choose ({ segment[0].get<double>(), segment[1].get<double>() }, segment[2].get<int>());
            parsed.groups.push_back (std::move (group));
        }
    }

    takes = std::move (parsed);
    return true;
}

// --- Rendering -------------------------------------------------------------------------------

bool renderComp (AudioClip& reference, const TakeGroup& group,
                 const std::vector<std::shared_ptr<const AudioClip>>& takes, double framesPerBeat)
{
    if (reference.channels != 1 || ! reference.isFloat() || framesPerBeat <= 0.0 || group.comp.empty())
        return false;

    const auto frameOf = [framesPerBeat] (double beat) { return std::max<std::int64_t> (0, std::llround (beat * framesPerBeat)); };
    const std::int64_t startFrame = frameOf (group.range.start), endFrame = frameOf (group.range.end);
    if (endFrame <= startFrame)
        return false;
    if ((std::int64_t) reference.pcmFloat.size() < endFrame)
        reference.pcmFloat.resize ((size_t) endFrame, 0.0f);

    const auto usable = [&] (int take) -> const AudioClip*
    {
        if (take < 0 || take >= (int) takes.size() || takes[(size_t) take] == nullptr)
            return nullptr;
        const auto& clip = *takes[(size_t) take];
        const bool ok = clip.channels == 1 && clip.isFloat() && std::fabs (clip.sampleRate - reference.sampleRate) < 0.5;
        return ok ? &clip : nullptr;
    };
    const auto sampleOf = [startFrame] (const AudioClip& clip, std::int64_t frame)
    {
        const auto i = frame - startFrame;
        return i >= 0 && i < (std::int64_t) clip.pcmFloat.size() ? clip.pcmFloat[(size_t) i] : 0.0f;
    };

    float* const out = reference.pcmFloat.data();
    const auto fade = std::max<std::int64_t> (1, std::llround (crossfadeSeconds * reference.sampleRate));
    const auto edge = std::min (fade, (endFrame - startFrame) / 2);

    // What the song had just inside either end, to fade from.
    const std::vector<float> before (out + startFrame, out + startFrame + edge);
    const std::vector<float> after (out + endFrame - edge, out + endFrame);

    bool wroteAny = false;
    for (const auto& segment : group.comp)
    {
        const auto* clip = usable (segment.take);
        if (clip == nullptr)
            continue;
        const auto from = std::max (startFrame, frameOf (segment.start)), to = std::min (endFrame, frameOf (segment.end));
        for (auto f = from; f < to; ++f)
            out[f] = sampleOf (*clip, f);
        wroteAny = true;
    }
    if (! wroteAny)
        return false;

    // From one take to the next, across a few milliseconds centred on where they meet.
    for (size_t i = 1; i < group.comp.size(); ++i)
    {
        const auto* a = usable (group.comp[i - 1].take);
        const auto* b = usable (group.comp[i].take);
        if (a == nullptr || b == nullptr)
            continue;
        const auto meet = frameOf (group.comp[i].start);
        const auto from = std::max (startFrame, meet - fade / 2), to = std::min (endFrame, from + fade);
        for (auto f = from; f < to; ++f)
        {
            const float w = (float) ((double) (f - from) + 0.5) / (float) fade;
            out[f] = sampleOf (*a, f) + w * (sampleOf (*b, f) - sampleOf (*a, f));
        }
    }

    // In from the song at the start of the range, and back out to it at the end.
    if (usable (group.comp.front().take) != nullptr)
        for (std::int64_t i = 0; i < edge; ++i)
        {
            const float w = (float) (((double) i + 0.5) / (double) edge);
            out[startFrame + i] = before[(size_t) i] + w * (out[startFrame + i] - before[(size_t) i]);
        }
    if (usable (group.comp.back().take) != nullptr)
        for (std::int64_t i = 0; i < edge; ++i)
        {
            const float w = (float) (((double) (edge - i) - 0.5) / (double) edge);
            const auto f = endFrame - edge + i;
            out[f] = after[(size_t) i] + w * (out[f] - after[(size_t) i]);
        }
    return true;
}

bool copyTakeStretch (AudioClip& reference, BeatRange from, double to, double framesPerBeat)
{
    if (reference.channels != 1 || ! reference.isFloat() || framesPerBeat <= 0.0 || to < 0.0)
        return false;

    const auto frameOf = [framesPerBeat] (double beat) { return std::max<std::int64_t> (0, std::llround (beat * framesPerBeat)); };
    const std::int64_t sourceStart = frameOf (from.start), length = frameOf (from.end) - sourceStart;
    const std::int64_t start = frameOf (to), end = start + length;
    if (length <= 0)
        return false;

    // Taken out first, so a copy that overlaps its source reads it as it was.
    std::vector<float> source ((size_t) length, 0.0f);
    for (std::int64_t i = 0; i < length; ++i)
        if (sourceStart + i < (std::int64_t) reference.pcmFloat.size())
            source[(size_t) i] = reference.pcmFloat[(size_t) (sourceStart + i)];

    if ((std::int64_t) reference.pcmFloat.size() < end)
        reference.pcmFloat.resize ((size_t) end, 0.0f);
    float* const out = reference.pcmFloat.data();

    // What the song had just inside either end, to fade from and back to.
    const auto fade = std::max<std::int64_t> (1, std::llround (crossfadeSeconds * reference.sampleRate));
    const auto edge = std::min (fade, length / 2);
    const std::vector<float> before (out + start, out + start + edge);
    const std::vector<float> after (out + end - edge, out + end);

    std::copy (source.begin(), source.end(), out + start);
    for (std::int64_t i = 0; i < edge; ++i)
    {
        const float in = (float) (((double) i + 0.5) / (double) edge);
        out[start + i] = before[(size_t) i] + in * (out[start + i] - before[(size_t) i]);

        const float stay = (float) (((double) (edge - i) - 0.5) / (double) edge);
        const auto f = end - edge + i;
        out[f] = after[(size_t) i] + stay * (out[f] - after[(size_t) i]);
    }
    return true;
}

bool clearTakeStretch (AudioClip& reference, BeatRange stretch, double framesPerBeat)
{
    if (reference.channels != 1 || ! reference.isFloat() || framesPerBeat <= 0.0)
        return false;

    const auto size = (std::int64_t) reference.pcmFloat.size();
    const auto frameOf = [framesPerBeat] (double beat) { return std::max<std::int64_t> (0, std::llround (beat * framesPerBeat)); };
    const std::int64_t start = std::min (frameOf (stretch.start), size), end = std::min (frameOf (stretch.end), size);
    if (end <= start)
        return false;

    float* const out = reference.pcmFloat.data();
    const auto fade = std::max<std::int64_t> (1, std::llround (crossfadeSeconds * reference.sampleRate));
    const auto edge = std::min (fade, (end - start) / 2);
    std::fill (out + start + edge, out + end - edge, 0.0f);
    for (std::int64_t i = 0; i < edge; ++i)
    {
        out[start + i] *= (float) (((double) (edge - i) - 0.5) / (double) edge);
        out[end - edge + i] *= (float) (((double) i + 0.5) / (double) edge);
    }
    return true;
}

} // namespace guitarrero
