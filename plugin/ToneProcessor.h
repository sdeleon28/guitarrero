#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "../app/Source/Library.h"
#include "../app/Source/ui/ToneBuilder.h"
#include "guitarrero/RtShared.h"
#include "guitarrero/ToneRack.h"

/// Guitarrero's tone builder as a plugin: one tone, played through the same
/// chain of blocks as in the app, taken from and saved to the same library.
///
/// A project keeps its own copy of the tone it uses, so an old mix always
/// recalls exactly what it was mixed with. The plugin remembers which library
/// tone the copy came from and says when the two have drifted apart.
class ToneProcessor final : public juce::AudioProcessor, public ToneHost
{
public:
    static constexpr int numMacroKnobs = 16;

    /// libraryRoot is where the tone library lives; by default the same folder the app uses.
    explicit ToneProcessor (const juce::File& libraryRoot = Library::defaultRoot());
    ~ToneProcessor() override;

    // --- the tone and the library (message thread) ---------------------------

    enum class Link
    {
        none,           // never loaded from or saved to the library
        same,           // identical to the library's tone
        editedHere,     // changed in this project since it was loaded or saved
        newerInLibrary, // the library's tone has changed since (edited on another device, say)
        gone            // the library no longer has it
    };

    Link link();
    juce::String toneName() const { return juce::String::fromUTF8 (ownTone.name.c_str()); }
    const std::string& linkedTone() const noexcept { return linkedId; }

    Library& library() noexcept { return lib; }

    /// Reads the library again if another program changed it. Returns true when it did.
    bool refreshLibrary();

    /// Replaces this project's tone with a copy of a library tone.
    void loadFromLibrary (const std::string& toneId);

    /// Writes this project's tone over the library tone it came from.
    bool saveToLibrary();

    /// Adds this project's tone to the library under a new name.
    void saveAsNew (const juce::String& name);

    // --- ToneHost ---------------------------------------------------------------
    const guitarrero::Tone* tone() const override { return &ownTone; }
    float value (const std::string& key) const override;
    void setValue (const std::string& key, float value) override;
    void edit (const std::function<void (guitarrero::Tone&)>& change) override;
    std::shared_ptr<guitarrero::Chain> chain() const override { return playing; }
    bool supportsMod() const override { return true; }
    void setMod (const guitarrero::ModControl& mod) override { ownTone.mod = mod; }
    int numMacros() const override { return numMacroKnobs; }
    int macroFor (const std::string& key) const override;
    void assignMacro (const std::string& key, int macro) override;

    // --- AudioProcessor -----------------------------------------------------------
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Guitarrero Tone"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 8.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destination) override;
    void setStateInformation (const void* data, int size) override;

private:
    /// Which control each macro knob moves, looked up in the chain that is playing.
    struct MacroMap
    {
        std::shared_ptr<guitarrero::Chain> chain;
        std::array<int, (size_t) numMacroKnobs> block {}, param {};
        std::array<bool, (size_t) numMacroKnobs> assigned {};
    };

    void rebuild();
    void updateMacroMap();
    void takeValuesFromChain();
    std::string fingerprint();

    guitarrero::Resources resources;
    guitarrero::ToneRack rack;
    Library lib;

    guitarrero::Tone ownTone;
    std::string linkedId, linkedHash;
    std::shared_ptr<guitarrero::Chain> playing;
    double rate = 48000.0;

    std::array<juce::AudioParameterFloat*, (size_t) numMacroKnobs> macroKnobs {};
    std::array<std::string, (size_t) numMacroKnobs> macroKeys;
    guitarrero::RtShared<const MacroMap> macroMap;

    // Audio thread state
    std::array<float, (size_t) numMacroKnobs> lastMacro {};
    std::vector<float> mono, left, right;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ToneProcessor)
};
