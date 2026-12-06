#include "Mixer.h"

Mixer::Mixer (Library& libraryToUse, juce::PropertiesFile* settingsFile, guitarrero::Session& sessionToUse, SongDocument& document)
    : lib (libraryToUse), props (settingsFile), session (sessionToUse), doc (document)
{
    if (props != nullptr)
        masterLevel = juce::jlimit (0.0f, 4.0f, (float) props->getDoubleValue ("masterLevel", 1.0));
    session.setMasterLevel (masterLevel);
}

// --- the song's channels -------------------------------------------------------------------

float Mixer::slotFader (int slot) const
{
    const auto& slots = doc.data().slots;
    return slot >= 0 && slot < (int) slots.size() ? slots[(size_t) slot].fader : 1.0f;
}

void Mixer::setSlotFader (int slot, float gain)
{
    if (slot < 0 || slot >= (int) doc.data().slots.size())
        return;
    doc.tweak ("fader " + std::to_string (slot), [slot, gain] (guitarrero::SongUserData& data) { data.slots[(size_t) slot].fader = gain; });
    session.rack().setFader (slot, gain);
}

guitarrero::StemMix Mixer::stemMix (int stemIndex) const
{
    const auto& stems = doc.song().stems;
    if (stemIndex < 0 || stemIndex >= (int) stems.size())
        return {};
    return doc.data().stemMix (stems[(size_t) stemIndex].file);
}

void Mixer::setStemMix (int stemIndex, guitarrero::StemMix mix)
{
    if (stemIndex < 0 || stemIndex >= (int) doc.song().stems.size())
        return;
    const auto& file = doc.song().stems[(size_t) stemIndex].file;
    doc.tweak ("stem " + std::to_string (stemIndex), [&file, mix] (guitarrero::SongUserData& data) { data.stems[file] = mix; });
    session.stems().setStemGain (stemIndex, mix.mute ? 0.0f : mix.gain);
}

void Mixer::setClickMix (guitarrero::StemMix mix)
{
    mix.gain = juce::jlimit (0.0f, 4.0f, mix.gain);
    doc.tweak ("click", [mix] (guitarrero::SongUserData& data) { data.click = mix; });
    applyBackingLevel();
}

std::uint32_t Mixer::stemColour (int stemIndex) const
{
    const auto& stems = doc.song().stems;
    if (stemIndex < 0 || stemIndex >= (int) stems.size())
        return guitarrero::noColour;
    const auto chosen = stemMix (stemIndex).colour;
    return chosen != guitarrero::noColour ? chosen : stems[(size_t) stemIndex].colour;
}

void Mixer::applyStemMix()
{
    applyBackingLevel();
    for (int i = 0; i < (int) doc.song().stems.size(); ++i)
    {
        const auto mix = stemMix (i);
        session.stems().setStemGain (i, mix.mute ? 0.0f : mix.gain);
    }
}

// --- the groups ------------------------------------------------------------------------------

void Mixer::setGuitarFader (float gain)
{
    guitarLevel = juce::jlimit (0.0f, 4.0f, gain);
    session.rack().setLevel (guitarLevel);
    levelsDirty = true;
}

void Mixer::setBackingFader (float gain)
{
    backingLevel = juce::jlimit (0.0f, 4.0f, gain);
    applyBackingLevel();
    levelsDirty = true;
}

void Mixer::setBackingHeard (bool heard)
{
    backingHeard = heard;
    applyBackingLevel();
}

void Mixer::applyBackingLevel()
{
    const float level = backingHeard ? backingLevel : 0.0f;
    session.stems().setLevel (level);
    const auto click = doc.data().click;
    session.setClickLevel (click.mute ? 0.0f : click.gain * level);
}

// --- the master ------------------------------------------------------------------------------

void Mixer::setMasterFader (float gain)
{
    masterLevel = juce::jlimit (0.0f, 4.0f, gain);
    session.setMasterLevel (masterLevel);
    if (props != nullptr)
        props->setValue ("masterLevel", masterLevel);
}

void Mixer::loadLevels (const std::string& setlistId)
{
    if (const auto* setlist = lib.findSetlist (setlistId))
    {
        guitarLevel = setlist->guitarLevel;
        backingLevel = setlist->backingLevel;
    }
    else if (props != nullptr)
    {
        guitarLevel = juce::jlimit (0.0f, 4.0f, (float) props->getDoubleValue ("guitarLevel", 1.0));
        backingLevel = juce::jlimit (0.0f, 4.0f, (float) props->getDoubleValue ("backingLevel", 1.0));
    }
    levelsDirty = false;
    session.rack().setLevel (guitarLevel);
    applyBackingLevel();
}

bool Mixer::saveLevels (const std::string& setlistId)
{
    if (! levelsDirty)
        return false;
    levelsDirty = false;

    if (const auto* setlist = lib.findSetlist (setlistId))
    {
        auto changed = *setlist;
        changed.guitarLevel = guitarLevel;
        changed.backingLevel = backingLevel;
        lib.saveSetlist (changed);
        return true;
    }
    if (props != nullptr)
    {
        props->setValue ("guitarLevel", guitarLevel);
        props->setValue ("backingLevel", backingLevel);
    }
    return false;
}
