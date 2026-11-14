#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

#include "divague/AmpEngine.h"

/// Owns the audio device and runs the amp engine on it.
class AudioHost final : private juce::AudioIODeviceCallback
{
public:
    AudioHost();
    ~AudioHost() override;

    /// Loads the bundled captures and cabinets, then opens the audio device.
    /// Returns an empty string on success, otherwise a message for the user.
    /// preferredInput is the id of the input device chosen last time, or empty to pick automatically.
    juce::String start (const juce::String& preferredInput = {});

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

    divague::AmpEngine& engine() noexcept { return ampEngine; }

    void setInputChannel (int index) noexcept { inputChannel.store (index); }
    int getInputChannel() const noexcept { return inputChannel.load(); }

    void setMuted (bool shouldMute) noexcept { muted.store (shouldMute); }
    bool isMuted() const noexcept { return muted.load(); }

    void setBufferSize (int samples);
    int getBufferSize() const;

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

    juce::String loadAssets();

    divague::AmpEngine ampEngine;
    juce::AudioDeviceManager deviceManager;
    std::atomic<int> inputChannel { 0 };
    std::atomic<bool> muted { false };
    std::atomic<int> activeInputs { 0 };
    std::vector<float> scratchLeft, scratchRight, silence;
    float muteGain = 0.0f;
    bool assetsLoaded = false;
};
