#pragma once

#include <juce_data_structures/juce_data_structures.h>
#include <juce_events/juce_events.h>

#include "guitarrero/MidiRemote.h"

#include "AudioHost.h"

/// How the rig is set up, kept in the settings file: the audio interface and its inputs,
/// what the band's rig and the pedal send over MIDI, and the tuner's reference. None of
/// it belongs to a song or a setlist.
///
/// Used from the message thread. It sends a change message whenever a setting changes.
class RigSettings final : public juce::ChangeBroadcaster
{
public:
    /// Reads the saved settings and applies what can be applied before the device runs.
    RigSettings (AudioHost& audioHost, guitarrero::MidiRemote& midiRemote, juce::PropertiesFile* settingsFile);

    /// Applies the saved device settings once the audio device is running.
    void applyToDevice();

    AudioHost& audio() noexcept { return host; }
    juce::PropertiesFile* file() noexcept { return props; }

    // --- the audio interface ------------------------------------------------------------
    float inputTrim() const noexcept { return trim; }
    void setInputTrim (float value);

    /// The input the guitar is on. Choosing another mutes the guitar until the player unmutes.
    void setGuitarChannel (int index);

    /// The input the band's click comes in on, to time launching notes against; -1 for none.
    void setClickChannel (int index);
    void setBufferSize (int samples);

    /// Whether the output is the whole mix summed on the left only, rather than stereo.
    bool monoOutput() const noexcept { return host.isMonoOutput(); }
    void setMonoOutput (bool mono);
    void setInputDevice (const juce::String& id);

    // --- MIDI ----------------------------------------------------------------------------
    std::uint32_t launchChannels() const noexcept { return remote.channels(); }
    void setLaunchChannels (std::uint32_t mask);

    /// How long after the launching note the band's first beat falls, in milliseconds.
    double launchDelayMs() const noexcept { return remote.launchDelayMs(); }
    void setLaunchDelayMs (double ms);

    int expressionController() const noexcept { return remote.expressionController(); }
    void setExpressionController (int controllerNumber);

    /// A note's number with its name as Reaper shows it, middle C being C4: "9 (A-1)".
    static juce::String noteName (int note);

    /// What came in last, for the settings screen.
    juce::String lastLaunchReceived() const;
    juce::String lastControllerReceived() const;

    // --- the tuner -------------------------------------------------------------------------
    double tunerReference() const;

    /// Moves the pitch of A the tuner tunes to, within 415 to 466 Hz.
    void setTunerReference (double hz);

private:
    AudioHost& host;
    guitarrero::MidiRemote& remote;
    juce::PropertiesFile* props;
    float trim = 0.5f;
};
