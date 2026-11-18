#include "ToneProcessor.h"

#include "GuitarreroAssets.h"

ToneProcessor::ToneProcessor (const juce::File& libraryRoot)
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      lib (libraryRoot)
{
    // The same captures and cabinets as the app, bundled into the plugin.
    for (const auto& amp : guitarrero::ampCatalogue())
    {
        int size = 0;
        if (const char* data = Assets::getNamedResource ((juce::String (amp.asset) + "_nam").toRawUTF8(), size))
            resources.addCapture (amp.id, std::string (data, (size_t) size));
    }
    for (const auto& cab : guitarrero::cabCatalogue())
    {
        int size = 0;
        if (const char* data = Assets::getNamedResource ((juce::String (cab.asset) + "_f32").toRawUTF8(), size))
        {
            std::vector<float> ir ((size_t) size / sizeof (float));
            std::memcpy (ir.data(), data, ir.size() * sizeof (float));
            resources.addCabinet (cab.id, std::move (ir), 48000.0);
        }
    }

    // Sixteen knobs the host can automate; which control each one moves is up to the player.
    for (int i = 0; i < numMacroKnobs; ++i)
    {
        auto knob = std::make_unique<juce::AudioParameterFloat> (juce::ParameterID ("macro" + juce::String (i + 1), 1),
                                                                 "Macro " + juce::String (i + 1), 0.0f, 1.0f, 0.5f);
        macroKnobs[(size_t) i] = knob.get();
        addParameter (knob.release());
    }
    lastMacro.fill (-1.0f);

    lib.scan();
    ownTone = guitarrero::defaultTone ("modern-raw");
    ownTone.id = "untitled";        // a tone needs an id to be written down; the library gives it a real one
    ownTone.name = "Untitled";
    rebuild();
}

ToneProcessor::~ToneProcessor() = default;

// --- the tone -----------------------------------------------------------------------

void ToneProcessor::rebuild()
{
    playing = guitarrero::Chain::build (ownTone, resources, rate, playing);
    rack.setChain (0, playing);
    rack.selectSlot (0);
    updateMacroMap();
}

void ToneProcessor::updateMacroMap()
{
    auto map = std::make_shared<MacroMap>();
    map->chain = playing;
    for (int i = 0; i < numMacroKnobs; ++i)
        map->assigned[(size_t) i] = playing != nullptr && ! macroKeys[(size_t) i].empty()
                                    && playing->resolve (macroKeys[(size_t) i], map->block[(size_t) i], map->param[(size_t) i]);
    macroMap.set (std::move (map));
}

void ToneProcessor::takeValuesFromChain()
{
    // The host may have moved controls through the macro knobs since the tone was last written down.
    if (playing == nullptr)
        return;
    for (auto& block : ownTone.chain)
    {
        const auto* type = guitarrero::findBlockType (block.type);
        if (type == nullptr || playing->findBlock (block.id) < 0)
            continue;
        block.on = playing->get (guitarrero::makeKey (block.id, "on"), block.on ? 1.0f : 0.0f) > 0.5f;
        for (const auto& spec : type->params)
            block.params[spec.id] = playing->get (guitarrero::makeKey (block.id, spec.id), spec.defaultValue);
    }
}

float ToneProcessor::value (const std::string& key) const
{
    return playing != nullptr ? playing->get (key, ownTone.get (key)) : ownTone.get (key);
}

void ToneProcessor::setValue (const std::string& key, float newValue)
{
    ownTone.set (key, newValue);
    if (playing != nullptr)
        playing->set (key, newValue);

    // A control tied to a macro knob moves the knob with it, so the host sees the same thing.
    if (const int macro = macroFor (key); macro >= 0)
        macroKnobs[(size_t) macro]->setValueNotifyingHost (newValue);
}

void ToneProcessor::edit (const std::function<void (guitarrero::Tone&)>& change)
{
    takeValuesFromChain();
    change (ownTone);
    rebuild();
    updateHostDisplay();
}

int ToneProcessor::macroFor (const std::string& key) const
{
    for (int i = 0; i < numMacroKnobs; ++i)
        if (macroKeys[(size_t) i] == key)
            return i;
    return -1;
}

void ToneProcessor::assignMacro (const std::string& key, int macro)
{
    // A control answers to one knob, and a knob moves one control.
    for (auto& assigned : macroKeys)
        if (assigned == key)
            assigned.clear();

    if (macro >= 0 && macro < numMacroKnobs)
    {
        macroKeys[(size_t) macro] = key;
        macroKnobs[(size_t) macro]->setValueNotifyingHost (value (key));
    }
    updateMacroMap();
    updateHostDisplay();
}

// --- the library ----------------------------------------------------------------------

namespace
{
    /// A hash of what a tone sounds like, the same however it happens to be
    /// written down: a control left out of a file counts as its default.
    std::string soundOf (guitarrero::Tone tone)
    {
        for (auto& block : tone.chain)
            if (const auto* type = guitarrero::findBlockType (block.type))
                for (const auto& spec : type->params)
                    block.params.emplace (spec.id, spec.defaultValue);
        tone.extra.clear();
        return guitarrero::hashOf (guitarrero::toJson (tone));
    }
}

std::string ToneProcessor::fingerprint()
{
    takeValuesFromChain();
    return soundOf (ownTone);
}

ToneProcessor::Link ToneProcessor::link()
{
    if (linkedId.empty())
        return Link::none;
    const auto* inLibrary = lib.findTone (linkedId);
    if (inLibrary == nullptr)
        return Link::gone;
    if (soundOf (*inLibrary) != linkedHash)
        return Link::newerInLibrary;
    return fingerprint() != linkedHash ? Link::editedHere : Link::same;
}

bool ToneProcessor::refreshLibrary()
{
    if (! lib.changedOutside())
        return false;
    lib.scan();
    return true;
}

void ToneProcessor::loadFromLibrary (const std::string& toneId)
{
    const auto* inLibrary = lib.findTone (toneId);
    if (inLibrary == nullptr)
        return;
    ownTone = *inLibrary;
    linkedId = toneId;
    linkedHash = soundOf (ownTone);
    macroKeys.fill ({});     // the knobs belonged to the previous tone's controls
    playing.reset();
    rebuild();
    updateHostDisplay();
}

bool ToneProcessor::saveToLibrary()
{
    if (linkedId.empty())
        return false;
    takeValuesFromChain();
    ownTone.id = linkedId;
    if (! lib.saveTone (ownTone))
        return false;
    linkedHash = soundOf (ownTone);
    return true;
}

void ToneProcessor::saveAsNew (const juce::String& name)
{
    takeValuesFromChain();
    std::vector<std::string> taken;
    for (const auto& existing : lib.tones())
        taken.push_back (existing.id);

    ownTone.name = name.toStdString();
    ownTone.id = guitarrero::uniqueSlug (ownTone.name, taken);
    if (lib.saveTone (ownTone))
    {
        linkedId = ownTone.id;
        linkedHash = soundOf (ownTone);
    }
}

// --- audio -------------------------------------------------------------------------------

bool ToneProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    return (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo())
           && (out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono());
}

void ToneProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    for (auto* buffer : { &mono, &left, &right })
        buffer->assign ((size_t) juce::jmax (samplesPerBlock, 16), 0.0f);

    if (std::abs (sampleRate - rate) > 0.5 || playing == nullptr)
    {
        // Chains are built for a sample rate.
        takeValuesFromChain();
        rate = sampleRate;
        playing.reset();
        rebuild();
    }
    rack.prepare (sampleRate, samplesPerBlock);
    lastMacro.fill (-1.0f);
}

void ToneProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();
    const int inputs = getTotalNumInputChannels(), outputs = getTotalNumOutputChannels();

    // Macro knobs the host moved since the last block.
    {
        const guitarrero::RtShared<const MacroMap>::Use map (macroMap);
        for (int i = 0; i < numMacroKnobs; ++i)
        {
            const float now = macroKnobs[(size_t) i]->get();
            if (now == lastMacro[(size_t) i])
                continue;
            lastMacro[(size_t) i] = now;
            if (map && map->assigned[(size_t) i])
                map->chain->setParam (map->block[(size_t) i], map->param[(size_t) i], now);
        }
    }

    // Tempo-matched blocks follow the host's timeline while it plays, tick on at its
    // tempo while it is stopped, and at the default tempo under a host that gives none.
    {
        double step = guitarrero::defaultTempo / (60.0 * getSampleRate());
        bool placed = false;
        if (auto* playHead = getPlayHead())
            if (const auto position = playHead->getPosition())
            {
                if (const auto bpm = position->getBpm(); bpm.hasValue() && *bpm > 0.0)
                    step = *bpm / (60.0 * getSampleRate());
                if (const auto beats = position->getPpqPosition(); beats.hasValue() && position->getIsPlaying())
                {
                    rack.setBeat (*beats, step);
                    placed = true;
                }
            }
        if (! placed)
            rack.setTempo (step);
    }

    for (int pos = 0; pos < numSamples;)
    {
        const int n = juce::jmin (numSamples - pos, (int) mono.size());

        // A guitar is one signal: two input channels are heard together.
        for (int i = 0; i < n; ++i)
        {
            float sum = 0.0f;
            for (int channel = 0; channel < inputs; ++channel)
                sum += buffer.getReadPointer (channel)[pos + i];
            mono[(size_t) i] = inputs > 0 ? sum / (float) inputs : 0.0f;
        }

        rack.process (mono.data(), left.data(), right.data(), n);

        if (outputs >= 2)
        {
            std::copy (left.begin(), left.begin() + n, buffer.getWritePointer (0) + pos);
            std::copy (right.begin(), right.begin() + n, buffer.getWritePointer (1) + pos);
        }
        else if (outputs == 1)
        {
            auto* out = buffer.getWritePointer (0) + pos;
            for (int i = 0; i < n; ++i)
                out[i] = 0.5f * (left[(size_t) i] + right[(size_t) i]);
        }
        pos += n;
    }

    for (int channel = 2; channel < outputs; ++channel)
        buffer.clear (channel, 0, numSamples);
}

// --- state --------------------------------------------------------------------------------

void ToneProcessor::getStateInformation (juce::MemoryBlock& destination)
{
    takeValuesFromChain();

    auto state = std::make_unique<juce::DynamicObject>();
    if (ownTone.id.empty())
        ownTone.id = "untitled";
    state->setProperty ("tone", juce::String::fromUTF8 (guitarrero::toJson (ownTone).c_str()));
    state->setProperty ("linkedId", juce::String (linkedId));
    state->setProperty ("linkedHash", juce::String (linkedHash));
    juce::Array<juce::var> keys;
    for (const auto& key : macroKeys)
        keys.add (juce::String (key));
    state->setProperty ("macros", keys);

    const auto text = juce::JSON::toString (juce::var (state.release()), true);
    destination.replaceAll (text.toRawUTF8(), text.getNumBytesAsUTF8());
}

void ToneProcessor::setStateInformation (const void* data, int size)
{
    const auto state = juce::JSON::parse (juce::String::fromUTF8 (static_cast<const char*> (data), size));
    guitarrero::Tone restored;
    if (! state.isObject() || ! guitarrero::parseTone (state["tone"].toString().toStdString(), restored))
        return;     // not ours, or damaged: keep what we have

    ownTone = std::move (restored);
    linkedId = state["linkedId"].toString().toStdString();
    linkedHash = state["linkedHash"].toString().toStdString();
    macroKeys.fill ({});
    if (const auto* keys = state["macros"].getArray())
        for (int i = 0; i < juce::jmin (numMacroKnobs, keys->size()); ++i)
            macroKeys[(size_t) i] = (*keys)[i].toString().toStdString();

    playing.reset();
    rebuild();
}

#if JucePlugin_Build_VST3 || JucePlugin_Build_AU || JucePlugin_Build_Standalone
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ToneProcessor();
}
#endif
