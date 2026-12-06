#include "RigSettings.h"

RigSettings::RigSettings (AudioHost& audioHost, guitarrero::MidiRemote& midiRemote, juce::PropertiesFile* settingsFile)
    : host (audioHost), remote (midiRemote), props (settingsFile)
{
    if (props != nullptr)
    {
        trim = (float) props->getDoubleValue ("inputTrim", 0.5);
        // A key of its own: the channels chosen for program changes do not carry over to notes.
        remote.setChannels ((std::uint32_t) props->getIntValue ("launchChannels", (int) guitarrero::MidiRemote::defaultChannels));
        remote.setLaunchDelayMs (props->getDoubleValue ("launchDelayMs", 0.0));
        remote.setExpressionController (props->getIntValue ("expressionController", 11));
        host.setMonoOutput (props->getBoolValue ("monoOutput", false));
        host.tuner().setReference (props->getDoubleValue ("tunerReference", 440.0));
    }
    host.session().rack().setInputTrim (trim);
}

void RigSettings::applyToDevice()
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
}

// --- the audio interface ------------------------------------------------------------

void RigSettings::setInputTrim (float value)
{
    trim = juce::jlimit (0.0f, 1.0f, value);
    host.session().rack().setInputTrim (trim);
    if (props != nullptr)
        props->setValue ("inputTrim", trim);
}

void RigSettings::setGuitarChannel (int index)
{
    // Whatever is on the newly chosen input is unknown: stay silent until the player unmutes.
    if (juce::jmax (0, index) != host.getInputChannel())
        host.setMuted (true);
    host.setInputChannel (juce::jmax (0, index));
    if (props != nullptr)
        props->setValue ("guitarChannel", juce::jmax (0, index));
    sendChangeMessage();
}

void RigSettings::setClickChannel (int index)
{
    host.setClickChannel (index);
    if (props != nullptr)
        props->setValue ("clickChannel", index);
    sendChangeMessage();
}

void RigSettings::setBufferSize (int samples)
{
    host.setBufferSize (samples);
    if (props != nullptr)
        props->setValue ("bufferSize", samples);
    sendChangeMessage();
}

void RigSettings::setMonoOutput (bool mono)
{
    host.setMonoOutput (mono);
    if (props != nullptr)
        props->setValue ("monoOutput", mono);
    sendChangeMessage();
}

void RigSettings::setInputDevice (const juce::String& id)
{
    host.selectInputDevice (id);
    if (props != nullptr)
        props->setValue ("inputDevice", id);
    sendChangeMessage();
}

// --- MIDI ----------------------------------------------------------------------------

void RigSettings::setLaunchChannels (std::uint32_t mask)
{
    remote.setChannels (mask);
    if (props != nullptr)
        props->setValue ("launchChannels", (int) remote.channels());
    sendChangeMessage();
}

void RigSettings::setLaunchDelayMs (double ms)
{
    remote.setLaunchDelayMs (ms);
    if (props != nullptr)
        props->setValue ("launchDelayMs", remote.launchDelayMs());
    sendChangeMessage();
}

void RigSettings::setExpressionController (int controllerNumber)
{
    remote.setExpressionController (controllerNumber);
    if (props != nullptr)
        props->setValue ("expressionController", remote.expressionController());
    sendChangeMessage();
}

juce::String RigSettings::noteName (int note)
{
    return juce::String (note) + " (" + juce::MidiMessage::getMidiNoteName (note, true, true, 4) + ")";
}

juce::String RigSettings::lastLaunchReceived() const
{
    const int note = remote.lastNote();
    if (note < 0)
        return "none yet";
    return "note " + noteName (note) + " on channel " + juce::String (remote.lastChannel());
}

juce::String RigSettings::lastControllerReceived() const
{
    const int controller = remote.lastController();
    return controller < 0 ? juce::String ("none yet")
                          : "controller " + juce::String (controller) + " at " + juce::String (remote.lastControllerValue());
}

// --- the tuner -------------------------------------------------------------------------

double RigSettings::tunerReference() const
{
    return host.tuner().getReference();
}

void RigSettings::setTunerReference (double hz)
{
    const double reference = juce::jlimit (415.0, 466.0, hz);
    host.tuner().setReference (reference);
    if (props != nullptr)
        props->setValue ("tunerReference", reference);
    sendChangeMessage();
}
