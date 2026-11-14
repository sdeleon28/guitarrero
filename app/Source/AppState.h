#pragma once

#include <juce_data_structures/juce_data_structures.h>

#include "divague/Presets.h"

/// Everything the user can change, kept in sync with the engine and saved between launches.
/// Amp controls are remembered separately for each mode; input and effects are shared.
class AppState
{
public:
    AppState (divague::AmpEngine& engine, juce::PropertiesFile* storage);

    divague::Mode mode() const noexcept { return currentMode; }
    void setMode (divague::Mode newMode);

    float get (divague::Param p) const noexcept;
    void set (divague::Param p, float value);
    float defaultFor (divague::Param p) const noexcept;

    int voicing() const noexcept { return current().voicing; }
    void setVoicing (int index);

    int cab() const noexcept { return current().cab; }
    void setCab (int index);

    int inputChannel() const noexcept { return input; }
    void setInputChannel (int index);

    juce::String inputDevice() const { return device; }
    void setInputDevice (const juce::String& id);

    int bufferSize() const noexcept { return buffer; }
    void setBufferSize (int samples);

    /// Restores the current mode's amp controls to their factory values.
    void resetCurrentMode();

private:
    divague::ModeSettings& current() noexcept { return modes[(size_t) currentMode]; }
    const divague::ModeSettings& current() const noexcept { return modes[(size_t) currentMode]; }
    static juce::String key (divague::Mode mode, const juce::String& name);
    void load();
    void push();

    divague::AmpEngine& engine;
    juce::PropertiesFile* storage;
    divague::Mode currentMode = divague::Mode::modern;
    std::array<divague::ModeSettings, (size_t) divague::numModes> modes;
    std::array<float, (size_t) divague::numParams> shared {};
    int input = 0, buffer = 64;
    juce::String device;
};
