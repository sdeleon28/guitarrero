#include "AppState.h"

using namespace divague;

AppState::AppState (AmpEngine& e, juce::PropertiesFile* s) : engine (e), storage (s)
{
    for (int m = 0; m < numModes; ++m)
        modes[(size_t) m] = defaultSettings ((Mode) m);
    shared = modes[0].values;
    load();
    push();
}

juce::String AppState::key (Mode mode, const juce::String& name)
{
    return "mode" + juce::String ((int) mode) + "." + name;
}

void AppState::load()
{
    if (storage == nullptr)
        return;

    currentMode = (Mode) juce::jlimit (0, numModes - 1, storage->getIntValue ("mode", 0));
    input = juce::jlimit (0, 7, storage->getIntValue ("inputChannel", 0));
    buffer = storage->getIntValue ("bufferSize", 64);
    device = storage->getValue ("inputDevice");

    for (int i = 0; i < numParams; ++i)
    {
        const auto p = (Param) i;
        if (isPerModeParam (p))
        {
            for (int m = 0; m < numModes; ++m)
            {
                auto& v = modes[(size_t) m].values[(size_t) i];
                v = juce::jlimit (0.0f, 1.0f, (float) storage->getDoubleValue (key ((Mode) m, paramId (p)), v));
            }
        }
        else
        {
            shared[(size_t) i] = juce::jlimit (0.0f, 1.0f, (float) storage->getDoubleValue (paramId (p), shared[(size_t) i]));
        }
    }

    for (int m = 0; m < numModes; ++m)
    {
        auto& s = modes[(size_t) m];
        s.voicing = juce::jlimit (0, voicingsPerMode - 1, storage->getIntValue (key ((Mode) m, "voicing"), s.voicing));
        s.cab = juce::jlimit (0, 3, storage->getIntValue (key ((Mode) m, "cab"), s.cab));
    }
}

void AppState::push()
{
    for (int i = 0; i < numParams; ++i)
        if (! isPerModeParam ((Param) i))
            engine.setParam ((Param) i, shared[(size_t) i]);
    applySettings (engine, currentMode, current());
}

void AppState::setMode (Mode newMode)
{
    currentMode = newMode;
    if (storage != nullptr)
        storage->setValue ("mode", (int) newMode);
    push();
}

float AppState::get (Param p) const noexcept
{
    return isPerModeParam (p) ? current().values[(size_t) p] : shared[(size_t) p];
}

float AppState::defaultFor (Param p) const noexcept
{
    return defaultSettings (currentMode).values[(size_t) p];
}

void AppState::set (Param p, float value)
{
    if (isPerModeParam (p))
    {
        current().values[(size_t) p] = value;
        if (storage != nullptr)
            storage->setValue (key (currentMode, paramId (p)), (double) value);
    }
    else
    {
        shared[(size_t) p] = value;
        if (storage != nullptr)
            storage->setValue (paramId (p), (double) value);
    }
    engine.setParam (p, value);
}

void AppState::setVoicing (int index)
{
    current().voicing = juce::jlimit (0, voicingsPerMode - 1, index);
    if (storage != nullptr)
        storage->setValue (key (currentMode, "voicing"), current().voicing);
    engine.setModel (modelIndexFor (currentMode, current().voicing));
}

void AppState::setCab (int index)
{
    current().cab = index;
    if (storage != nullptr)
        storage->setValue (key (currentMode, "cab"), index);
    engine.setCab (index);
}

void AppState::setInputChannel (int index)
{
    input = index;
    if (storage != nullptr)
        storage->setValue ("inputChannel", index);
}

void AppState::setInputDevice (const juce::String& id)
{
    device = id;
    if (storage != nullptr)
        storage->setValue ("inputDevice", id);
}

void AppState::setBufferSize (int samples)
{
    buffer = samples;
    if (storage != nullptr)
        storage->setValue ("bufferSize", samples);
}

void AppState::resetCurrentMode()
{
    current() = defaultSettings (currentMode);
    if (storage != nullptr)
    {
        for (int i = 0; i < numParams; ++i)
            if (isPerModeParam ((Param) i))
                storage->setValue (key (currentMode, paramId ((Param) i)), (double) current().values[(size_t) i]);
        storage->setValue (key (currentMode, "voicing"), current().voicing);
        storage->setValue (key (currentMode, "cab"), current().cab);
    }
    push();
}
