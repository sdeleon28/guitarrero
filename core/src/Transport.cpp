#include "guitarrero/Transport.h"

#include <algorithm>
#include <cmath>

namespace guitarrero
{

namespace
{
    constexpr double shortestLoopBeats = 0.01;
    const double none = std::numeric_limits<double>::quiet_NaN();
}

void Transport::prepare (double newSampleRate) noexcept
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
}

void Transport::setSong (double bpm, double beatsPerBar, double length) noexcept
{
    commands.push ({ Command::Type::setSong, bpm, beatsPerBar, length });
}

void Transport::setLength (double length) noexcept { commands.push ({ Command::Type::setLength, length }); }
void Transport::play (double fromBeat) noexcept     { commands.push ({ Command::Type::play, fromBeat }); }
void Transport::play() noexcept                     { commands.push ({ Command::Type::playHere }); }
void Transport::stop() noexcept                     { commands.push ({ Command::Type::stop }); }
void Transport::seek (double beat) noexcept         { commands.push ({ Command::Type::seek, beat }); }
void Transport::setLoop (BeatRange range) noexcept  { commands.push ({ Command::Type::setLoop, range.start, range.end }); }
void Transport::setLoopEnabled (bool on) noexcept   { commands.push ({ Command::Type::setLoopEnabled, on ? 1.0 : 0.0 }); }

double Transport::clampToSong (double beat) const noexcept
{
    return std::clamp (beat, 0.0, std::max (0.0, lengthBeats));
}

void Transport::jumpTo (double beat) noexcept
{
    pos = beat;
    pendingJump = true;
    seekWaiting = false;
}

void Transport::apply (const Command& command) noexcept
{
    switch (command.type)
    {
        case Command::Type::setSong:
            tempo = command.a > 0.0 ? command.a : defaultTempo;
            barBeats = command.b > 0.0 ? command.b : 4.0;
            lengthBeats = std::max (0.0, command.c);
            playing = false;
            loopEnabled = false;
            loopStart = loopEnd = 0.0;
            jumpTo (0.0);
            break;

        case Command::Type::setLength:
            lengthBeats = std::max (0.0, command.a);
            loopStart = clampToSong (loopStart);
            loopEnd = clampToSong (loopEnd);
            if (loopEnd - loopStart < shortestLoopBeats)
            {
                loopStart = loopEnd = 0.0;
                loopEnabled = false;
            }
            seekTarget = clampToSong (seekTarget);
            seekAt = std::min (seekAt, lengthBeats);
            if (! playing)
                pos = clampToSong (pos);
            // Playing past a new end, the song ends at once.
            break;

        case Command::Type::play:
            if (lengthBeats > 0.0)
            {
                jumpTo (std::min (command.a, lengthBeats));
                playing = true;
            }
            break;

        case Command::Type::playHere:
            if (lengthBeats > 0.0 && ! playing)
            {
                jumpTo (pos >= lengthBeats ? 0.0 : pos);
                playing = true;
            }
            break;

        case Command::Type::stop:
            playing = false;
            seekWaiting = false;
            break;

        case Command::Type::seek:
            if (! playing)
            {
                jumpTo (clampToSong (command.a));
            }
            else
            {
                seekTarget = clampToSong (command.a);
                if (! seekWaiting)
                {
                    // The next bar line strictly ahead of the playhead, or the end
                    // of the song when its last bar is cut short.
                    seekAt = std::min ((std::floor (pos / barBeats + 1.0e-9) + 1.0) * barBeats, lengthBeats);
                    seekWaiting = true;
                }
            }
            break;

        case Command::Type::setLoop:
            loopStart = clampToSong (std::min (command.a, command.b));
            loopEnd = clampToSong (std::max (command.a, command.b));
            if (loopEnd - loopStart < shortestLoopBeats)
            {
                loopStart = loopEnd = 0.0;
                loopEnabled = false;
            }
            break;

        case Command::Type::setLoopEnabled:
            loopEnabled = command.a > 0.5 && loopEnd - loopStart >= shortestLoopBeats;
            break;
    }
}

void Transport::publish() noexcept
{
    playingNow.store (playing, std::memory_order_relaxed);
    positionNow.store (pos, std::memory_order_relaxed);
    pendingNow.store (seekWaiting ? seekTarget : none, std::memory_order_relaxed);
    loopStartNow.store (loopStart, std::memory_order_relaxed);
    loopEndNow.store (loopEnd, std::memory_order_relaxed);
    loopEnabledNow.store (loopEnabled, std::memory_order_relaxed);
    finishedNow.store (finished, std::memory_order_relaxed);
    bpmNow.store (tempo, std::memory_order_relaxed);
}

void Transport::beginBlock() noexcept
{
    commands.drain ([this] (const Command& command) { apply (command); });
    publish();
}

Transport::Span Transport::advance (int maxSamples, double splitAtBeat) noexcept
{
    Span span;
    span.numSamples = std::max (0, maxSamples);

    if (! playing || span.numSamples == 0)
    {
        span.startBeat = pos;
        span.discontinuity = pendingJump;
        pendingJump = false;
        return span;
    }

    const double beatsPerSample = tempo / (60.0 * sampleRate);
    enum class Event { end, seek, loop, split };

    // An event that is already due happens before any audio is produced. This
    // settles within a few rounds; the cap only guards against bad timing data.
    for (int round = 0; round < 8; ++round)
    {
        Event event = Event::end;
        double eventBeat = lengthBeats;

        if (loopActive() && pos < loopEnd && loopEnd <= eventBeat)
        {
            event = Event::loop;
            eventBeat = loopEnd;
        }
        if (seekWaiting && seekAt <= eventBeat)
        {
            event = Event::seek;
            eventBeat = seekAt;
        }
        if (splitAtBeat > pos && splitAtBeat < eventBeat) // false for NaN
        {
            event = Event::split;
            eventBeat = splitAtBeat;
        }

        const double samplesAway = std::ceil ((eventBeat - pos) / beatsPerSample - 1.0e-6);

        if (samplesAway >= 1.0)
        {
            const bool reaches = samplesAway <= (double) span.numSamples;
            if (reaches)
                span.numSamples = (int) samplesAway;

            span.playing = true;
            span.startBeat = pos;
            span.beatsPerSample = beatsPerSample;
            span.discontinuity = pendingJump;
            pendingJump = false;
            pos += span.numSamples * beatsPerSample;

            if (! reaches)
            {
                publish();
                return span;
            }
        }

        // The event is due now: at the end of the span just produced, or at
        // once when the playhead was already on it.
        switch (event)
        {
            case Event::seek:
                jumpTo (seekTarget);
                break;
            case Event::loop:
                // A seek waiting for a bar line beyond the loop end would never
                // be reached, so it is taken here instead of going round again.
                jumpTo (seekWaiting ? seekTarget : loopStart);
                break;
            case Event::end:
                playing = false;
                ++finished;
                jumpTo (0.0);
                break;
            case Event::split:
                // Nothing changes in the transport; the span simply ends here.
                splitAtBeat = none;
                break;
        }

        if (span.playing || ! playing)
            break;
    }

    if (! span.playing)
    {
        // Either the song ended exactly on the previous block, or the timing
        // data is unusable. Report a stopped span either way.
        span.startBeat = pos;
        span.discontinuity = pendingJump;
        pendingJump = false;
        if (playing && lengthBeats <= 0.0)
            playing = false;
    }

    publish();
    return span;
}

} // namespace guitarrero
