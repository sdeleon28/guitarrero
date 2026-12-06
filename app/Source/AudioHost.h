#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

#include "guitarrero/ProgramChange.h"
#include "guitarrero/Session.h"
#include "guitarrero/Tuner.h"

/// Owns the audio and MIDI devices and runs the session on them.
class AudioHost final : private juce::AudioIODeviceCallback,
                        private juce::MidiInputCallback,
                        private juce::Timer
{
public:
    AudioHost();
    ~AudioHost() override;

    /// Loads the bundled captures and cabinets, then opens the audio device.
    /// Returns an empty string on success, otherwise a message for the user.
    /// preferredInput is the id of the input device chosen last time, or empty to pick automatically.
    juce::String start (const juce::String& preferredInput = {});

    /// Loads the bundled captures and cabinets and prepares the session without
    /// opening any device, for tests and for rendering the interface. The
    /// caller then runs session().process() itself.
    juce::String prepareOffline (double sampleRate, int blockSize);

    struct InputDevice
    {
        juce::String id, name;
        int channels = 0;
        bool selected = false;
    };

    /// The audio inputs the system offers right now (iOS: hardware ports, desktop: input devices).
    std::vector<InputDevice> getInputDevices() const;

    /// Switches to the given input. Returns an empty string on success.
    juce::String selectInputDevice (const juce::String& id);

    /// Name of the input currently in use.
    juce::String getInputDeviceName() const;

    guitarrero::Session& session() noexcept { return audioSession; }

    /// The bundled amp captures and cabinets, which chains are built from.
    const guitarrero::Resources& resources() const noexcept { return bundled; }

    /// Whether the captures and cabinets are in resources() yet: they load when audio starts.
    bool hasAssets() const noexcept { return assetsLoaded; }
    guitarrero::ClickLatencyMeter& clickMeter() noexcept { return latencyMeter; }
    guitarrero::Tuner& tuner() noexcept { return pitchTuner; }

    /// The interface input the guitar is plugged into (0 is the first). One
    /// input feeds every tone.
    void setInputChannel (int index) noexcept { inputChannel.store (index); }
    int getInputChannel() const noexcept { return inputChannel.load(); }

    /// The interface input carrying the band's click, used only to measure how
    /// the note launching a song lines up with the click. -1 when not in use.
    void setClickChannel (int index) noexcept { clickChannel.store (index); }
    int getClickChannel() const noexcept { return clickChannel.load(); }

    /// Called on the MIDI thread for every note-on (velocity above 0), with the
    /// channel (1..16) and the note number (0..127) as sent.
    std::function<void (int channel, int note)> onLaunchNote;

    /// Called on the MIDI thread for every controller message, with the channel
    /// (1..16), the controller number and its value (0..127).
    std::function<void (int channel, int controller, int value)> onController;

    /// Hands an incoming MIDI message to onLaunchNote or onController; the rest is dropped.
    /// Called on the MIDI thread.
    void receiveMidi (const juce::MidiMessage& message);

    /// Names of the MIDI inputs the app is listening to.
    juce::StringArray getMidiInputNames() const;

    double getSampleRate() const;

    /// The kill switch: silences the guitar through its tones, and nothing
    /// else. The backing cannot feed back, so it plays whether muted or not.
    /// The app always starts muted, and mutes itself again whenever the input
    /// changes, because whatever is plugged into the chosen input might be a
    /// live microphone in front of the speakers. Only the player unmutes.
    void setMuted (bool shouldMute) noexcept { audioSession.setGuitarMuted (shouldMute); }
    bool isMuted() const noexcept { return audioSession.isGuitarMuted(); }

    /// Tells the host what the audio is going through now: the devices and ports
    /// in use, by name. When that is not what it was, as when the interface is
    /// unplugged and the system falls back on a microphone and the speakers,
    /// the host mutes. Called by the host itself whenever the device restarts
    /// or reports trouble.
    void routeIs (const juce::String& route);

    void setBufferSize (int samples);
    int getBufferSize() const;

    /// Mono puts the whole mix, left and right summed, on the first output and leaves the
    /// second silent, for a PA or monitor fed from one side that would otherwise lose
    /// half of it. Stereo sends left and right to the first two outputs.
    void setMonoOutput (bool mono) noexcept { monoOutput.store (mono); }
    bool isMonoOutput() const noexcept { return monoOutput.load(); }

    /// Writes n samples of the stereo mix to the device's outputs, from offset pos.
    static void writeOutputs (const float* left, const float* right, float* const* outputs, int numOutputs,
                              int pos, int n, bool mono);

    /// True when the input is the built-in microphone, where monitoring through speakers would feed back.
    bool isUsingBuiltInMic() const;

    struct Status
    {
        juce::String deviceName;
        double sampleRate = 0.0;
        int bufferSize = 0, numInputs = 0;
        double latencyMs = 0.0, cpu = 0.0;
        int xruns = 0;
        bool running = false;
    };

    Status getStatus() const;

    static constexpr int preferredBufferSize = 64;

private:
    void audioDeviceIOCallbackWithContext (const float* const* inputChannelData, int numInputChannels,
                                           float* const* outputChannelData, int numOutputChannels,
                                           int numSamples, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override {}
    void audioDeviceError (const juce::String& message) override;
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
    void timerCallback() override;

    juce::String loadAssets();
    void openMidiInputs();

    /// Opens the input, or closes it, as routing::recordsGuitar says for where the audio goes now.
    void followRoute();

    /// Records from the input chosen last time, failing that from an interface.
    void pickInput();
    juce::String currentRoute (juce::AudioIODevice*) const;

    guitarrero::Resources bundled;
    guitarrero::Session audioSession;
    guitarrero::ClickLatencyMeter latencyMeter;
    guitarrero::Tuner pitchTuner;
    juce::AudioDeviceManager deviceManager;
    std::atomic<int> inputChannel { 0 }, clickChannel { -1 };
    std::atomic<int> activeInputs { 0 };
    std::atomic<bool> monoOutput { false };
    std::vector<float> scratchLeft, scratchRight, silence;
    juce::CriticalSection routeLock;
    juce::String lastRoute, preferredInputId;
    bool assetsLoaded = false;
};
