#include "Playhead.h"

Playhead::Playhead (AudioHost& audioHost, SongDocument& document, juce::ChangeBroadcaster& screensToTell)
    : host (audioHost), doc (document), screens (screensToTell), takes (audioHost.session(), document.edits())
{
}

// --- the transport ---------------------------------------------------------------------------

bool Playhead::isPlaying() const noexcept     { return host.session().transport().isPlaying(); }
double Playhead::position() const noexcept    { return host.session().transport().position(); }

void Playhead::togglePlay()
{
    if (isPlaying())
        stop();
    else if (! doc.hasSong())
        return;
    else if (takes.isArmed())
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

void Playhead::play (double fromBeat)
{
    if (! doc.hasSong())
        return;
    if (takes.isArmed())
        startTakeFrom (fromBeat);
    else
        host.session().transport().play (fromBeat);
}

void Playhead::startTakeFrom (double beat)
{
    host.session().transport().play (takes.startFrom (beat, doc.song(), currentRange));
}

void Playhead::stop()
{
    host.session().transport().stop();
}

void Playhead::padTapped (double beat)
{
    if (! doc.hasSong())
        return;
    if (! isPlaying())
    {
        play (beat);
        return;
    }

    // Recording the song from a point on, jumping back records from there too.
    takes.jumpedBackTo (beat);
    host.session().transport().seek (beat);
}

// --- the range and the loop --------------------------------------------------------------------

void Playhead::setRange (guitarrero::BeatRange range)
{
    if (! doc.hasSong() || range.isEmpty())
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
    changed();
}

void Playhead::setLoopEnabled (bool enabled)
{
    if (loopOn == (enabled && hasRange()))
        return;
    loopOn = enabled && hasRange();
    host.session().transport().setLoopEnabled (loopOn);
    rearmTake();
    changed();
}

bool Playhead::stepRange (int direction)
{
    if (! hasRange() || direction == 0)
        return false;
    const auto& song = doc.song();
    const double bar = song.beatsPerBar();
    const double length = std::max (bar, std::round ((currentRange.end - currentRange.start) / bar) * bar);
    const double start = std::round (currentRange.start / bar) * bar + (direction > 0 ? length : -length);
    if (start < -1.0e-9 || start >= song.lengthBeats - 1.0e-9)
        return false;
    setRange ({ std::max (0.0, start), std::min (song.lengthBeats, start + length) });
    return true;
}

// --- recording the reference take ----------------------------------------------------------------

void Playhead::setTakeRecording (bool shouldRecord)
{
    if (shouldRecord == takes.isArmed())
        return;

    if (! shouldRecord)
    {
        finishTake();
        changed();
        return;
    }

    if (! doc.hasSong() || ! recordingAllowed)
        return;
    takes.arm (doc.song(), host.getSampleRate(), currentRange, loopOn, position());
    changed();
}

void Playhead::allowRecording (bool allowed)
{
    if (! allowed)
        setTakeRecording (false);
    recordingAllowed = allowed;
}

void Playhead::rearmTake()
{
    // The range or the loop changed under an armed recording. While playing, what was
    // recorded is kept and recording stops; stopped, it is armed again for the new set-up.
    if (! takes.isArmed())
        return;
    const bool playing = isPlaying();
    setTakeRecording (false);
    if (! playing)
        setTakeRecording (true);
}

void Playhead::finishTake()
{
    takes.finish();
}

// --- the song --------------------------------------------------------------------------------------

void Playhead::songLoaded() noexcept
{
    currentRange = {};
    loopOn = false;
}

void Playhead::songLaidOut()
{
    const double length = doc.song().lengthBeats;
    if (! hasRange() || currentRange.end <= length)
        return;

    currentRange.end = length;
    if (currentRange.isEmpty())
    {
        currentRange = {};
        loopOn = false;
    }
    auto& transport = host.session().transport();
    transport.setLoop (currentRange);
    transport.setLoopEnabled (loopOn);
}

void Playhead::tick()
{
    const bool playing = isPlaying();
    if (playing)
        takes.reached (position());

    // A take is finished and kept when the song stops.
    if (takes.isArmed() && wasPlaying && ! playing)
    {
        finishTake();
        changed();
    }

    if (playing != wasPlaying)
    {
        wasPlaying = playing;
        changed();
    }
}
