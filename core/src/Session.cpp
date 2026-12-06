#include "guitarrero/Session.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace guitarrero
{

namespace
{
    constexpr int spanSize = maxProcessSize;   // automation is evaluated at least this often
    constexpr double punchFadeSeconds = 0.005; // how long a punch in or out crossfades into the take
    constexpr double monitorFadeSeconds = 0.004;
    constexpr double clickSeconds = 0.035;
    constexpr float clickPeak = 0.3f;
    constexpr double farAway = 1.0e12;         // beats: an end of the window that is not set

    /// Transparent below the knee, then eases into a hard ceiling just under full scale.
    inline float softLimit (float x) noexcept
    {
        constexpr float knee = 0.7f, range = 0.29f;
        const float a = std::fabs (x);
        if (a <= knee)
            return x;
        const float y = knee + range * std::tanh ((a - knee) / range);
        return x < 0.0f ? -y : y;
    }

}

int PreparedSong::openingSlot() const noexcept
{
    if (automation != nullptr && ! automation->switches.empty())
    {
        const int slot = slotAt (automation->switches, 0.0);
        if (slot == silentSlot)
            return ToneRack::noSlot;        // the song starts with the guitar silent
        if (chains[(size_t) slot] != nullptr)
            return slot;
    }
    for (int i = 0; i < ToneRack::numSlots; ++i)
        if (chains[(size_t) i] != nullptr)
            return i;
    return ToneRack::noSlot;
}

ChainSource freshChains (const Resources& resources, double sampleRate)
{
    return [&resources, sampleRate] (const Tone& tone, int) { return Chain::build (tone, resources, sampleRate); };
}

std::shared_ptr<const PreparedSong> prepareSong (const Song& song, const SongUserData& data,
                                                 const ToneLookup& findTone, const ChainSource& chainFor)
{
    auto prepared = std::make_shared<PreparedSong>();
    prepared->id = song.id;
    prepared->bpm = song.bpm;
    prepared->beatsPerBar = song.beatsPerBar();
    prepared->lengthBeats = song.lengthBeats;
    prepared->faders.fill (1.0f);

    std::array<const Tone*, (size_t) ToneRack::numSlots> tones {};
    for (int i = 0; i < ToneRack::numSlots && i < (int) data.slots.size(); ++i)
    {
        const auto& slot = data.slots[(size_t) i];
        const Tone* tone = slot.tone.empty() || ! findTone ? nullptr : findTone (slot.tone);
        if (tone == nullptr || ! chainFor)
            continue;
        prepared->chains[(size_t) i] = chainFor (*tone, i);
        prepared->faders[(size_t) i] = slot.fader;
        tones[(size_t) i] = tone;
    }

    auto automation = std::make_shared<CompiledAutomation>();
    automation->switches = data.switches;
    tidy (automation->switches);

    for (const auto& lane : data.lanes)
    {
        if (lane.points.empty() || lane.slot < 0 || lane.slot >= ToneRack::numSlots)
            continue;
        const auto& chain = prepared->chains[(size_t) lane.slot];
        if (chain == nullptr)
            continue;

        // A lane for a block the tone no longer has, or a control this version
        // does not know, stays in the song but is not played.
        CompiledAutomation::Lane compiled;
        if (! chain->resolve (lane.param, compiled.block, compiled.param))
            continue;

        compiled.slot = lane.slot;
        // A switch, or a control that is one of a few choices, steps from point to point.
        compiled.isSwitch = compiled.param == Chain::switchIndex
                         || chain->blockType (compiled.block).params[(size_t) compiled.param].steps > 0;
        compiled.base = tones[(size_t) lane.slot]->get (lane.param);
        compiled.points = lane.points;
        tidy (compiled.points);
        automation->lanes.push_back (std::move (compiled));
    }

    automation->volume = data.volume;
    tidy (automation->volume);

    prepared->automation = std::move (automation);
    return prepared;
}

void Session::prepare (double newSampleRate, int maxBlockSize)
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
    toneRack.prepare (sampleRate, maxBlockSize);
    playhead.prepare (sampleRate);
    backing.prepare (sampleRate);
    guitar.assign ((size_t) spanSize, 0.0f);
    automatedSlot = -2;
    wasPlaying = false;
    takeFadeIn = 0;
    monitorGain = 0.0f;
    clickLeft = 0;
    clickLength = std::max (1, (int) (clickSeconds * sampleRate));
    guitarGain = 0.0f;                                                      // the guitar fades in, if it is to be heard at all
    guitarGainStep = (float) (1.0 - std::exp (-1.0 / (0.004 * sampleRate)));
    masterSmooth.setTimeConstant (sampleRate, 0.02);
    masterSmooth.reset (masterTarget.load (std::memory_order_relaxed));
}

void Session::loadSong (std::shared_ptr<const PreparedSong> song)
{
    if (song == nullptr)
        return;

    playhead.setSong (song->bpm, song->beatsPerBar, song->lengthBeats);
    backing.setStems (nullptr);
    setTakeRecording (false);
    setTake (nullptr);

    for (int i = 0; i < ToneRack::numSlots; ++i)
    {
        if (toneRack.chain (i) != song->chains[(size_t) i])
            toneRack.setChain (i, song->chains[(size_t) i]);
        toneRack.setFader (i, song->faders[(size_t) i]);
    }
    releaseAllControls();

    toneRack.selectSlot (song->openingSlot());
    sharedAutomation.set (song->automation);
    sharedSong.set (std::move (song));
}

void Session::replaceSong (std::shared_ptr<const PreparedSong> song)
{
    if (song == nullptr)
        return;

    // Laid out longer or shorter, the song plays on to its new end.
    playhead.setLength (song->lengthBeats);

    for (int i = 0; i < ToneRack::numSlots; ++i)
    {
        if (toneRack.chain (i) != song->chains[(size_t) i])
            toneRack.setChain (i, song->chains[(size_t) i]);
        toneRack.setFader (i, song->faders[(size_t) i]);
    }
    if (! toneRack.isSlotUsed (toneRack.liveSlot()))
    {
        // Playing along the song's switches, what they give where the song is, even a silent
        // stretch; otherwise the song's first tone.
        const auto& switches = song->automation != nullptr ? song->automation->switches : std::vector<ToneSwitch> {};
        if (playhead.isPlaying() && followSwitches.load (std::memory_order_relaxed) && ! switches.empty())
        {
            const int slot = slotAt (switches, playhead.position());
            toneRack.selectSlot (slot >= 0 && song->chains[(size_t) slot] != nullptr ? slot : ToneRack::noSlot);
        }
        else
        {
            toneRack.selectSlot (song->openingSlot());
        }
    }

    sharedAutomation.set (song->automation);
    sharedSong.set (std::move (song));
}

void Session::setTake (std::shared_ptr<AudioClip> take)
{
    // The peaks go first: for a block the audio thread may see the new peaks with the old
    // take, which only ever means a few samples drawn from the wrong one.
    sharedPeaks.set (take != nullptr ? TakePeaks::of (*take) : nullptr);
    sharedTake.set (std::move (take));
}

void Session::setTakeWindow (BeatRange window) noexcept
{
    windowStart.store (window.start, std::memory_order_relaxed);
    windowEnd.store (window.end, std::memory_order_relaxed);
}

void Session::clearTakeWindow() noexcept
{
    setTakeWindow ({ -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity() });
}

BeatRange Session::takeWindow() const noexcept
{
    return { windowStart.load (std::memory_order_relaxed), windowEnd.load (std::memory_order_relaxed) };
}

void Session::releaseAllControls()
{
    for (int i = 0; i < ToneRack::numSlots; ++i)
        if (const auto chain = toneRack.chain (i))
            chain->releaseAll();
}

void Session::process (const float* input, float* outLeft, float* outRight, int numSamples) noexcept
{
    playhead.beginBlock();
    const RtShared<const CompiledAutomation>::Use automation (sharedAutomation);
    const RtShared<AudioClip>::Use take (sharedTake);
    const RtShared<TakePeaks>::Use peaks (sharedPeaks);
    const RtShared<LoopRecording>::Use loop (sharedLoop);
    const Recording recording { take.get(), peaks.get(), loop.get() };

    for (int pos = 0; pos < numSamples;)
    {
        // End the span at the next tone switch so that it lands on the exact sample.
        double splitAt = std::numeric_limits<double>::quiet_NaN();
        if (automation && playhead.audioIsPlaying() && followSwitches.load (std::memory_order_relaxed))
        {
            const double next = nextSwitchAfter (automation->switches, playhead.audioPosition());
            if (next >= 0.0)
                splitAt = next;
        }

        const auto span = playhead.advance (std::min (spanSize, numSamples - pos), splitAt);
        if (span.numSamples <= 0)
            break;

        processSpan (span, automation.get(), recording, input + pos, outLeft + pos, outRight + pos);
        pos += span.numSamples;
    }

    const float master = masterTarget.load (std::memory_order_relaxed);
    float peak = 0.0f;
    for (int i = 0; i < numSamples; ++i)
    {
        const float gain = masterSmooth.process (master);
        outLeft[i] = softLimit (outLeft[i] * gain);
        outRight[i] = softLimit (outRight[i] * gain);
        peak = std::max (peak, std::max (std::fabs (outLeft[i]), std::fabs (outRight[i])));
    }
    if (peak > outputPeak.load (std::memory_order_relaxed))
        outputPeak.store (peak, std::memory_order_relaxed);
}

void Session::processSpan (const Transport::Span& span, const CompiledAutomation* automation, const Recording& into,
                           const float* input, float* outLeft, float* outRight) noexcept
{
    AudioClip* const take = into.take;
    TakePeaks* const peaks = into.peaks;
    const int n = span.numSamples;
    const bool starting = span.playing && (! wasPlaying || span.discontinuity);

    // --- automation ---------------------------------------------------------
    if (starting)
        automatedSlot = -2;

    if (span.playing && automation != nullptr)
    {
        // A song with no recorded switches leaves the tone to the player.
        if (! automation->switches.empty() && followSwitches.load (std::memory_order_relaxed))
        {
            const int slot = slotAt (automation->switches, span.startBeat);
            if (slot != automatedSlot)
            {
                toneRack.selectSlot (slot);
                automatedSlot = slot;
            }
        }

        for (const auto& lane : automation->lanes)
            toneRack.automate (lane.slot, lane.block, lane.param, valueAt (lane.points, span.startBeat, lane.base, lane.isSwitch));
    }

    // The volume pedal follows the song while it plays; stopped, it leaves the guitar at full.
    const float pedal = span.playing && automation != nullptr ? valueAt (automation->volume, span.startBeat, fullVolume, false) : fullVolume;
    toneRack.setVolume (volumeGain (pedal));

    // --- where the song is, in whole device samples ------------------------
    // Counted while playback is continuous so the take never skips or repeats a sample.
    if (span.playing)
    {
        const auto wanted = (std::int64_t) std::llround (span.startBeat / span.beatsPerSample);
        if (starting || std::llabs (wanted - takeCursor) > (std::int64_t) (0.002 * sampleRate))
        {
            takeCursor = wanted;
            takeFadeIn = (int) (0.004 * sampleRate);
            if (into.loop != nullptr)
                into.loop->jumped();        // round the loop, or anywhere else: the next pass begins
        }
    }

    // --- record the dry guitar ----------------------------------------------
    const bool recording = recordingTake.load (std::memory_order_relaxed);
    const double windowFrom = windowStart.load (std::memory_order_relaxed);
    const double windowTo = windowEnd.load (std::memory_order_relaxed);
    const bool takeUsable = take != nullptr && take->channels == 1 && take->isFloat()
                            && std::fabs (take->sampleRate - sampleRate) < 0.5;
    const int latency = recordLatency.load (std::memory_order_relaxed);
    if (span.playing && recording && into.loop != nullptr)
    {
        into.loop->write (takeCursor - latency, input, n, latency);
    }
    else if (span.playing && takeUsable && recording)
    {
        // The window in frames of the take; an end that is not set does not crossfade.
        const auto frames = (std::int64_t) take->pcmFloat.size();
        const bool startSet = windowFrom > -farAway, endSet = windowTo < farAway;
        const std::int64_t windowFirst = startSet ? std::llround (windowFrom / span.beatsPerSample) : 0;
        const std::int64_t windowLast = endSet ? std::llround (windowTo / span.beatsPerSample) : frames;

        const std::int64_t first = takeCursor - latency;
        const std::int64_t from = std::max<std::int64_t> (0, std::max (windowFirst, std::int64_t (0)) - first);
        const std::int64_t to = std::min<std::int64_t> (n, std::min (windowLast, frames) - first);
        if (to > from)
        {
            const double fade = std::max (1.0, punchFadeSeconds * sampleRate);
            float* const out = take->pcmFloat.data();
            for (std::int64_t i = from; i < to; ++i)
            {
                const std::int64_t frame = first + i;
                const double in = startSet ? (double) (frame - windowFirst + 1) / fade : 2.0;
                const double outOf = endSet ? (double) (windowLast - frame) / fade : 2.0;
                const float w = (float) std::min (1.0, std::min (in, outOf));
                out[frame] = w >= 1.0f ? input[i] : out[frame] + w * (input[i] - out[frame]);
            }
            if (peaks != nullptr && peaks->numFrames() == frames)
                peaks->wrote (first + from, out + first + from, (int) (to - from));
            takeWritten.store (true, std::memory_order_relaxed);
        }
    }

    // --- the guitar, live or from the take -----------------------------------
    if (guitarSource.load (std::memory_order_relaxed) == (int) GuitarSource::take)
    {
        std::fill (guitar.begin(), guitar.begin() + n, 0.0f);
        if (span.playing && take != nullptr)
        {
            const float fadeStep = 1.0f / (float) std::max (1, (int) (0.004 * sampleRate));
            const float envelopeStart = takeFadeIn > 0 ? 1.0f - (float) takeFadeIn * fadeStep : 1.0f;
            const double step = take->sampleRate / sampleRate;
            mixClip (*take, (double) takeCursor * step, step, 1.0f, 1.0f, envelopeStart, takeFadeIn > 0 ? fadeStep : 0.0f,
                     guitar.data(), nullptr, n);
        }

        // Recording, the player hears themselves inside the window, and while stopped.
        const float step = 1.0f / (float) std::max (1.0, monitorFadeSeconds * sampleRate);
        for (int i = 0; i < n; ++i)
        {
            const double at = span.startBeat + (double) i * span.beatsPerSample;
            const float wanted = recording && (! span.playing || (at >= windowFrom && at < windowTo)) ? 1.0f : 0.0f;
            monitorGain = wanted > monitorGain ? std::min (wanted, monitorGain + step) : std::max (wanted, monitorGain - step);
            if (monitorGain > 0.0f)
                guitar[(size_t) i] += monitorGain * (input[i] - guitar[(size_t) i]);
        }
    }
    else
    {
        std::copy (input, input + n, guitar.begin());
    }

    if (span.playing)
    {
        takeCursor += n;
        takeFadeIn = std::max (0, takeFadeIn - n);
    }

    // --- tones, then the backing on top --------------------------------------
    // Tempo-matched effects follow the song while it plays, and keep ticking
    // at its tempo while it is stopped so they can be tried out.
    if (span.playing)
    {
        toneRack.setBeat (span.startBeat, span.beatsPerSample);
        idleBeat = span.startBeat + n * span.beatsPerSample;
    }
    else
    {
        const double step = playhead.audioBeatsPerSample();
        toneRack.setBeat (idleBeat, step);
        idleBeat += n * step;
    }
    toneRack.process (guitar.data(), outLeft, outRight, n);

    // The kill switch closes on the tones alone, before the backing joins them.
    const float wanted = guitarMuted.load (std::memory_order_relaxed) ? 0.0f : 1.0f;
    if (guitarGain != wanted)
    {
        for (int i = 0; i < n; ++i)
        {
            guitarGain += guitarGainStep * (wanted - guitarGain);
            outLeft[i] *= guitarGain;
            outRight[i] *= guitarGain;
        }
        if (std::fabs (wanted - guitarGain) < 1.0e-4f)
            guitarGain = wanted;
    }
    else if (wanted == 0.0f)
    {
        std::fill (outLeft, outLeft + n, 0.0f);
        std::fill (outRight, outRight + n, 0.0f);
    }

    backing.render (span, outLeft, outRight, n);

    // --- the click: the count-in's on the beats before the song, the metronome's on every beat ---
    const bool countIn = countInClick.load (std::memory_order_relaxed);
    const float metronome = clickTarget.load (std::memory_order_relaxed);
    if (span.playing && (countIn || metronome > 0.0f || clickLeft > 0))
    {
        if (starting)
            nextClickBeat = std::ceil (span.startBeat - 1.0e-9);
        const double barBeats = std::max (1.0, playhead.audioBeatsPerBar());
        for (int i = 0; i < n; ++i)
        {
            const double at = span.startBeat + (double) i * span.beatsPerSample;
            if (at >= nextClickBeat - 1.0e-9)
            {
                const bool counting = countIn && nextClickBeat < -1.0e-9;
                const float gain = counting ? 1.0f : metronome;
                if (gain > 0.0f)
                {
                    // The first beat of each bar is higher, so the count can be followed by ear.
                    const double inBar = std::fmod (nextClickBeat, barBeats);
                    const bool downbeat = std::fabs (inBar) < 1.0e-6 || std::fabs (std::fabs (inBar) - barBeats) < 1.0e-6;
                    clickStep = 2.0 * 3.14159265358979323846 * (downbeat ? 1600.0 : 1000.0) / sampleRate;
                    clickPhase = 0.0;
                    clickLeft = clickLength;
                    clickGain = gain;
                }
                nextClickBeat += 1.0;
            }
            if (clickLeft > 0)
            {
                const float envelope = (float) clickLeft / (float) clickLength;
                const float s = clickGain * clickPeak * envelope * envelope * (float) std::sin (clickPhase);
                clickPhase += clickStep;
                --clickLeft;
                outLeft[i] += s;
                outRight[i] += s;
            }
        }
    }
    else
    {
        clickLeft = 0;
        nextClickBeat = std::ceil (span.startBeat - 1.0e-9);
    }

    wasPlaying = span.playing;
}

} // namespace guitarrero
