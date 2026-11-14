#include "AudioHost.h"

#include <juce_events/juce_events.h>

#include "DivagueAssets.h"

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
}

AudioHost::~AudioHost()
{
    deviceManager.removeAudioCallback (this);
    deviceManager.closeAudioDevice();
}

juce::String AudioHost::loadAssets()
{
    if (assetsLoaded)
        return {};

    // Order must match divague::modelIndexFor: two voicings for each of modern, mesa, clean.
    struct Blob { const char* data; int size; const char* name; };
    const Blob models[] = {
        { Assets::modern_a_nam, Assets::modern_a_namSize, "modern A" },
        { Assets::modern_b_nam, Assets::modern_b_namSize, "modern B" },
        { Assets::mesa_a_nam,   Assets::mesa_a_namSize,   "mesa A" },
        { Assets::mesa_b_nam,   Assets::mesa_b_namSize,   "mesa B" },
        { Assets::clean_a_nam,  Assets::clean_a_namSize,  "clean A" },
        { Assets::clean_b_nam,  Assets::clean_b_namSize,  "clean B" },
    };

    for (const auto& m : models)
    {
        std::string error;
        if (ampEngine.addModel (m.data, (size_t) m.size, &error) < 0)
            return "Could not load the " + juce::String (m.name) + " capture: " + juce::String (error);
    }

    const Blob cabs[] = {
        { Assets::mesa_os_57_m160_f32, Assets::mesa_os_57_m160_f32Size, "" },
        { Assets::ml_best_f32,         Assets::ml_best_f32Size,         "" },
        { Assets::bogren_gates_f32,    Assets::bogren_gates_f32Size,    "" },
        { Assets::bogren_clean_f32,    Assets::bogren_clean_f32Size,    "" },
    };

    for (const auto& c : cabs)
    {
        std::vector<float> ir ((size_t) c.size / sizeof (float));
        std::memcpy (ir.data(), c.data, ir.size() * sizeof (float));
        ampEngine.addCab (ir.data(), (int) ir.size(), 48000.0);
    }

    assetsLoaded = true;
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
    const auto error = deviceManager.initialise (maxInputChannels, 2, nullptr, true, {}, &setup);
    if (error.isNotEmpty())
        return error;

    bool builtIn = isUsingBuiltInMic();

   #if JUCE_IOS
    // Prefer the input chosen last time; failing that, any external interface over the phone's mic.
    const auto inputs = routing::availableInputs();
    const routing::Input* target = nullptr;

    for (const auto& in : inputs)
        if (preferredInput.isNotEmpty() && preferredInput == juce::String (in.id))
            target = &in;

    if (target == nullptr)
        for (const auto& in : inputs)
            if (in.external && target == nullptr)
                target = &in;

    if (target != nullptr)
    {
        if (! target->selected)
            routing::selectInput (target->id);
        builtIn = target->builtIn;
    }
   #else
    if (preferredInput.isNotEmpty() && preferredInput != deviceManager.getAudioDeviceSetup().inputDeviceName)
        selectInputDevice (preferredInput);
   #endif

    if (builtIn)
        muted.store (true);

    deviceManager.addAudioCallback (this);
    return {};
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

void AudioHost::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    ampEngine.prepare (device->getCurrentSampleRate(), device->getCurrentBufferSizeSamples());
    muteGain = 0.0f;
}

void AudioHost::audioDeviceIOCallbackWithContext (const float* const* inputChannelData, int numInputChannels,
                                                  float* const* outputChannelData, int numOutputChannels,
                                                  int numSamples, const juce::AudioIODeviceCallbackContext&)
{
    juce::ScopedNoDenormals noDenormals;
    activeInputs.store (numInputChannels, std::memory_order_relaxed);

    const int channel = juce::jlimit (0, juce::jmax (0, numInputChannels - 1), inputChannel.load (std::memory_order_relaxed));
    const float targetGain = muted.load (std::memory_order_relaxed) ? 0.0f : 1.0f;

    for (int pos = 0; pos < numSamples; pos += scratchSize)
    {
        const int n = juce::jmin (scratchSize, numSamples - pos);
        const float* in = (numInputChannels > 0 && inputChannelData[channel] != nullptr) ? inputChannelData[channel] + pos
                                                                                        : silence.data();
        ampEngine.process (in, scratchLeft.data(), scratchRight.data(), n);

        for (int i = 0; i < n; ++i)
        {
            muteGain += 0.002f * (targetGain - muteGain);
            scratchLeft[(size_t) i] *= muteGain;
            scratchRight[(size_t) i] *= muteGain;
        }

        if (numOutputChannels == 1 && outputChannelData[0] != nullptr)
        {
            for (int i = 0; i < n; ++i)
                outputChannelData[0][pos + i] = 0.5f * (scratchLeft[(size_t) i] + scratchRight[(size_t) i]);
        }
        else
        {
            for (int ch = 0; ch < numOutputChannels; ++ch)
            {
                if (outputChannelData[ch] == nullptr)
                    continue;
                if (ch < 2)
                    std::memcpy (outputChannelData[ch] + pos, ch == 0 ? scratchLeft.data() : scratchRight.data(),
                                 (size_t) n * sizeof (float));
                else
                    std::memset (outputChannelData[ch] + pos, 0, (size_t) n * sizeof (float));
            }
        }
    }
}
