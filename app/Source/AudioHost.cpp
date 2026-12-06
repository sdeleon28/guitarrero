#include "AudioHost.h"

#include <juce_events/juce_events.h>

#include "GuitarreroAssets.h"

#if JUCE_IOS
 #include "AudioRouting.h"
#endif

namespace
{
    constexpr int scratchSize = 8192;
    constexpr int maxInputChannels = 8;
}

AudioHost::AudioHost()
{
    scratchLeft.assign ((size_t) scratchSize, 0.0f);
    scratchRight.assign ((size_t) scratchSize, 0.0f);
    silence.assign ((size_t) scratchSize, 0.0f);
    setMuted (true);        // the app always starts with the guitar silent
}

AudioHost::~AudioHost()
{
    stopTimer();
    deviceManager.removeMidiInputDeviceCallback ({}, this);
    deviceManager.removeAudioCallback (this);
    deviceManager.closeAudioDevice();
}

juce::String AudioHost::loadAssets()
{
    if (assetsLoaded)
        return {};

    for (const auto& amp : guitarrero::ampCatalogue())
    {
        int size = 0;
        const char* data = Assets::getNamedResource ((juce::String (amp.asset) + "_nam").toRawUTF8(), size);
        if (data == nullptr)
            return "The " + juce::String (amp.name) + " capture is missing from the app";
        bundled.addCapture (amp.id, std::string (data, (size_t) size));
    }

    for (const auto& cab : guitarrero::cabCatalogue())
    {
        int size = 0;
        const char* data = Assets::getNamedResource ((juce::String (cab.asset) + "_f32").toRawUTF8(), size);
        if (data == nullptr)
            return "The " + juce::String (cab.name) + " cabinet is missing from the app";
        std::vector<float> ir ((size_t) size / sizeof (float));
        std::memcpy (ir.data(), data, ir.size() * sizeof (float));
        bundled.addCabinet (cab.id, std::move (ir), 48000.0);
    }

    assetsLoaded = true;
    return {};
}

juce::String AudioHost::prepareOffline (double sampleRate, int blockSize)
{
    if (auto error = loadAssets(); error.isNotEmpty())
        return error;
    audioSession.prepare (sampleRate, blockSize);
    latencyMeter.prepare (sampleRate);
    pitchTuner.prepare (sampleRate);
    return {};
}

juce::String AudioHost::start (const juce::String& preferredInput)
{
    if (auto error = loadAssets(); error.isNotEmpty())
        return error;

    juce::AudioDeviceManager::AudioDeviceSetup setup;
    setup.sampleRate = 48000.0;
    setup.bufferSize = preferredBufferSize;

    deviceManager.removeAudioCallback (this);
   #if JUCE_IOS
    routing::keepBluetoothInFullQuality();
   #endif
    const auto error = deviceManager.initialise (maxInputChannels, 2, nullptr, true, {}, &setup);
    if (error.isNotEmpty())
        return error;

    preferredInputId = preferredInput;
    followRoute();
    pickInput();
    setMuted (true);

    deviceManager.addAudioCallback (this);

    // Listen to every MIDI input, including ones plugged in later.
    deviceManager.removeMidiInputDeviceCallback ({}, this);
    deviceManager.addMidiInputDeviceCallback ({}, this);
    openMidiInputs();
    startTimer (2000);
    return {};
}

void AudioHost::openMidiInputs()
{
    for (const auto& device : juce::MidiInput::getAvailableDevices())
        if (! deviceManager.isMidiInputDeviceEnabled (device.identifier))
            deviceManager.setMidiInputDeviceEnabled (device.identifier, true);
}

void AudioHost::timerCallback()
{
    openMidiInputs();
    followRoute();
}

void AudioHost::followRoute()
{
   #if JUCE_IOS
    auto* device = deviceManager.getCurrentAudioDevice();
    if (device == nullptr)
        return;

    const bool wanted = routing::recordsGuitar (routing::outputIsWireless(), routing::interfaceConnected());
    if (wanted == (device->getActiveInputChannels().countNumberOfSetBits() > 0))
        return;

    // With no input JUCE opens the session to play only, which iOS plays in full quality.
    auto setup = deviceManager.getAudioDeviceSetup();
    setup.inputChannels.clear();
    setup.useDefaultInputChannels = wanted;
    deviceManager.setAudioDeviceSetup (setup, true);
    if (wanted)
        pickInput();
   #endif
}

void AudioHost::pickInput()
{
   #if JUCE_IOS
    // Prefer the input chosen last time; failing that, any external interface over the phone's mic.
    const auto inputs = routing::availableInputs();
    const routing::Input* target = nullptr;

    for (const auto& in : inputs)
        if (preferredInputId.isNotEmpty() && preferredInputId == juce::String (in.id))
            target = &in;

    if (target == nullptr)
        for (const auto& in : inputs)
            if (in.external && target == nullptr)
                target = &in;

    if (target != nullptr && ! target->selected)
        routing::selectInput (target->id);
   #else
    if (preferredInputId.isNotEmpty() && preferredInputId != deviceManager.getAudioDeviceSetup().inputDeviceName)
        selectInputDevice (preferredInputId);
   #endif
}

juce::StringArray AudioHost::getMidiInputNames() const
{
    juce::StringArray names;
    for (const auto& device : juce::MidiInput::getAvailableDevices())
        if (deviceManager.isMidiInputDeviceEnabled (device.identifier))
            names.add (device.name);
    return names;
}

void AudioHost::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& message)
{
    receiveMidi (message);
}

void AudioHost::receiveMidi (const juce::MidiMessage& message)
{
    // Velocity 0 is a note-off; note-offs and program changes launch nothing.
    if (message.isNoteOn() && onLaunchNote)
        onLaunchNote (message.getChannel(), message.getNoteNumber());
    else if (message.isController() && onController)
        onController (message.getChannel(), message.getControllerNumber(), message.getControllerValue());
}

double AudioHost::getSampleRate() const
{
    if (auto* device = deviceManager.getCurrentAudioDevice())
        return device->getCurrentSampleRate();
    return 48000.0;
}

void AudioHost::setBufferSize (int samples)
{
    auto setup = deviceManager.getAudioDeviceSetup();
    setup.bufferSize = samples;
    deviceManager.setAudioDeviceSetup (setup, true);
}

int AudioHost::getBufferSize() const
{
    if (auto* device = deviceManager.getCurrentAudioDevice())
        return device->getCurrentBufferSizeSamples();
    return 0;
}

std::vector<AudioHost::InputDevice> AudioHost::getInputDevices() const
{
    std::vector<InputDevice> result;

   #if JUCE_IOS
    for (const auto& in : routing::availableInputs())
        result.push_back ({ juce::String (in.id), juce::String (in.name), in.channels, in.selected });
   #else
    if (auto* type = deviceManager.getCurrentDeviceTypeObject())
    {
        const auto current = deviceManager.getAudioDeviceSetup().inputDeviceName;
        for (const auto& name : type->getDeviceNames (true))
            result.push_back ({ name, name, 0, name == current });
    }
   #endif

    return result;
}

juce::String AudioHost::selectInputDevice (const juce::String& id)
{
    setMuted (true);     // a different input may be a microphone: stay silent until the player says so
    preferredInputId = id;

   #if JUCE_IOS
    // The route change makes JUCE restart the device with the new port's channels and sample rate.
    return juce::String (routing::selectInput (id.toStdString()));
   #else
    auto setup = deviceManager.getAudioDeviceSetup();
    setup.inputDeviceName = id;
    setup.useDefaultInputChannels = true;
    return deviceManager.setAudioDeviceSetup (setup, true);
   #endif
}

juce::String AudioHost::getInputDeviceName() const
{
    for (const auto& d : getInputDevices())
        if (d.selected)
            return d.name;
    return "No input";
}

bool AudioHost::isUsingBuiltInMic() const
{
   #if JUCE_IOS
    for (const auto& in : routing::availableInputs())
        if (in.selected)
            return in.builtIn;
   #endif

    if (auto* device = deviceManager.getCurrentAudioDevice())
    {
        const auto names = device->getInputChannelNames().joinIntoString (" ") + " " + device->getName();
        return names.containsIgnoreCase ("microphone") || names.containsIgnoreCase ("built-in")
               || names.containsIgnoreCase ("MacBook");
    }
    return false;
}

AudioHost::Status AudioHost::getStatus() const
{
    Status s;
    if (auto* device = deviceManager.getCurrentAudioDevice())
    {
        s.running = device->isPlaying();
       #if JUCE_IOS
        s.deviceName = juce::String (routing::describeRoute());
       #else
        s.deviceName = device->getName();
       #endif
        s.sampleRate = device->getCurrentSampleRate();
        s.bufferSize = device->getCurrentBufferSizeSamples();
        s.numInputs = activeInputs.load();
        if (s.sampleRate > 0.0)
            s.latencyMs = 1000.0 * (device->getInputLatencyInSamples() + device->getOutputLatencyInSamples()) / s.sampleRate;
        s.cpu = deviceManager.getCpuUsage();
        s.xruns = juce::jmax (0, device->getXRunCount());
    }
    return s;
}

juce::String AudioHost::currentRoute (juce::AudioIODevice* device) const
{
   #if JUCE_IOS
    juce::ignoreUnused (device);
    return juce::String (routing::describeRoute());
   #else
    if (device == nullptr)
        return {};
    return device->getName() + " | " + device->getInputChannelNames().joinIntoString (", ")
           + " > " + device->getOutputChannelNames().joinIntoString (", ");
   #endif
}

void AudioHost::routeIs (const juce::String& route)
{
    if (route.isEmpty())
        return;

    const juce::ScopedLock sl (routeLock);
    if (route != lastRoute)
    {
        // Whatever the audio goes through now, it is not what the player unmuted.
        lastRoute = route;
        setMuted (true);
    }
}

void AudioHost::audioDeviceError (const juce::String&)
{
    // iOS says so the moment the route changes, before the device restarts on the new one:
    // an unplugged interface must not get to play the phone's microphone through its speaker.
   #if JUCE_IOS
    routeIs (currentRoute (nullptr));
   #endif
}

void AudioHost::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    routeIs (currentRoute (device));
    audioSession.prepare (device->getCurrentSampleRate(), device->getCurrentBufferSizeSamples());
    latencyMeter.prepare (device->getCurrentSampleRate());
    pitchTuner.prepare (device->getCurrentSampleRate());

    // What is played in time with the backing reaches the app this much late.
    audioSession.setRecordLatencySamples (device->getInputLatencyInSamples() + device->getOutputLatencyInSamples());
}

void AudioHost::writeOutputs (const float* left, const float* right, float* const* outputs, int numOutputs,
                              int pos, int n, bool mono)
{
    // One output cannot carry two sides, so it carries both summed, as mono does on the first.
    if ((mono || numOutputs == 1) && numOutputs > 0)
    {
        for (int ch = 0; ch < numOutputs; ++ch)
            if (outputs[ch] != nullptr && ch > 0)
                std::memset (outputs[ch] + pos, 0, (size_t) n * sizeof (float));

        if (outputs[0] != nullptr)
            for (int i = 0; i < n; ++i)
                outputs[0][pos + i] = 0.5f * (left[i] + right[i]);
        return;
    }

    for (int ch = 0; ch < numOutputs; ++ch)
    {
        if (outputs[ch] == nullptr)
            continue;
        if (ch < 2)
            std::memcpy (outputs[ch] + pos, ch == 0 ? left : right, (size_t) n * sizeof (float));
        else
            std::memset (outputs[ch] + pos, 0, (size_t) n * sizeof (float));
    }
}

void AudioHost::audioDeviceIOCallbackWithContext (const float* const* inputChannelData, int numInputChannels,
                                                  float* const* outputChannelData, int numOutputChannels,
                                                  int numSamples, const juce::AudioIODeviceCallbackContext&)
{
    juce::ScopedNoDenormals noDenormals;
    activeInputs.store (numInputChannels, std::memory_order_relaxed);

    const int channel = juce::jlimit (0, juce::jmax (0, numInputChannels - 1), inputChannel.load (std::memory_order_relaxed));
    const int click = clickChannel.load (std::memory_order_relaxed);

    if (click >= 0 && click < numInputChannels && inputChannelData[click] != nullptr)
        latencyMeter.process (inputChannelData[click], numSamples);

    for (int pos = 0; pos < numSamples; pos += scratchSize)
    {
        const int n = juce::jmin (scratchSize, numSamples - pos);
        const float* in = (numInputChannels > 0 && inputChannelData[channel] != nullptr) ? inputChannelData[channel] + pos
                                                                                        : silence.data();
        pitchTuner.push (in, n);
        audioSession.process (in, scratchLeft.data(), scratchRight.data(), n);

        writeOutputs (scratchLeft.data(), scratchRight.data(), outputChannelData, numOutputChannels, pos, n,
                      monoOutput.load (std::memory_order_relaxed));
    }
}
