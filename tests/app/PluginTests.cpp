// Tests of the plugin's processor, without a host or an interface.

#include "AppTestHelpers.h"

#include "../../plugin/ToneProcessor.h"

using namespace apptest;

// The interface is not part of these tests.
juce::AudioProcessorEditor* ToneProcessor::createEditor() { return nullptr; }

namespace
{
    /// Runs a sine through the processor and returns the level of its left output in dB.
    double levelDb (ToneProcessor& processor, float amplitude = 0.05f, int channels = 2)
    {
        juce::AudioBuffer<float> buffer (2, 512);
        juce::MidiBuffer midi;
        double sum = 0.0;
        int counted = 0;
        for (int block = 0; block < 60; ++block)
        {
            for (int channel = 0; channel < 2; ++channel)
                for (int i = 0; i < 512; ++i)
                    buffer.setSample (channel, i, channel < channels
                        ? amplitude * (float) std::sin (2.0 * 3.14159265358979323846 * 220.0 * (double) (block * 512 + i) / 48000.0) : 0.0f);
            processor.processBlock (buffer, midi);
            if (block >= 30)
                for (int i = 0; i < 512; ++i)
                {
                    sum += (double) buffer.getSample (0, i) * buffer.getSample (0, i);
                    ++counted;
                }
        }
        return 10.0 * std::log10 (sum / counted + 1.0e-24);
    }

    std::unique_ptr<ToneProcessor> makeProcessor (const juce::File& library)
    {
        auto processor = std::make_unique<ToneProcessor> (library);
        processor->setPlayConfigDetails (2, 2, 48000.0, 512);
        processor->prepareToPlay (48000.0, 512);
        return processor;
    }
}

TEST_CASE ("Plugin: a new instance plays a tone straight away")
{
    TempFolder library;
    auto processor = makeProcessor (library.folder);

    REQUIRE (processor->tone() != nullptr);
    CHECK (processor->tone()->firstOfType ("amp") != nullptr);
    CHECK (processor->toneName() == "Untitled");
    CHECK (processor->link() == ToneProcessor::Link::none);
    CHECK (processor->getParameters().size() == ToneProcessor::numMacroKnobs);
    CHECK (levelDb (*processor) > -50.0);

    // Silence in, silence out.
    CHECK (levelDb (*processor, 0.0f) < -100.0);
}

TEST_CASE ("Plugin: the tone can be edited and its chain rebuilt while it plays")
{
    TempFolder library;
    auto processor = makeProcessor (library.folder);
    const double before = levelDb (*processor);

    processor->setValue ("amp.master", 0.2f);
    CHECK_NEAR (processor->value ("amp.master"), 0.2, 1e-6);
    CHECK (levelDb (*processor) < before - 6.0);

    // Add a volume block at the end and turn it right down.
    processor->edit ([] (guitarrero::Tone& tone) { tone.chain.push_back (guitarrero::makeBlock (*guitarrero::findBlockType ("volume"), tone)); });
    CHECK (processor->tone()->findBlock ("volume") != nullptr);
    CHECK_NEAR (processor->value ("amp.master"), 0.2, 1e-6);         // settings survive the rebuild
    processor->setValue ("volume.level", 0.0f);
    levelDb (*processor);
    CHECK (levelDb (*processor) < -100.0);

    processor->setValue ("volume.on", 0.0f);
    levelDb (*processor);
    CHECK (levelDb (*processor) > -80.0);
}

TEST_CASE ("Plugin: a macro knob moves the control it is assigned to")
{
    TempFolder library;
    auto processor = makeProcessor (library.folder);
    auto& knobs = processor->getParameters();

    CHECK (processor->macroFor ("amp.gain") == -1);
    processor->setValue ("amp.gain", 0.3f);
    processor->assignMacro ("amp.gain", 4);
    CHECK (processor->macroFor ("amp.gain") == 4);
    CHECK_NEAR (knobs[4]->getValue(), 0.3, 1e-6);                    // the knob starts where the control is

    // The host automates the knob.
    knobs[4]->setValue (0.9f);
    levelDb (*processor);
    CHECK_NEAR (processor->value ("amp.gain"), 0.9, 1e-6);

    // Moving the control in the plugin moves the knob for the host to see.
    processor->setValue ("amp.gain", 0.1f);
    CHECK_NEAR (knobs[4]->getValue(), 0.1, 1e-6);

    // A control answers to one knob at a time, and can be freed.
    processor->assignMacro ("amp.gain", 7);
    CHECK (processor->macroFor ("amp.gain") == 7);
    knobs[4]->setValue (0.77f);
    levelDb (*processor);
    CHECK_NEAR (processor->value ("amp.gain"), 0.1, 1e-6);
    processor->assignMacro ("amp.gain", -1);
    CHECK (processor->macroFor ("amp.gain") == -1);

    // A knob with nothing assigned, or assigned to a block that has been removed, does no harm.
    processor->assignMacro ("gate.threshold", 0);
    processor->edit ([] (guitarrero::Tone& tone) { tone.chain.erase (tone.chain.begin()); });
    knobs[0]->setValue (0.6f);
    knobs[15]->setValue (0.2f);
    CHECK (levelDb (*processor) > -80.0);
}

TEST_CASE ("Plugin: a project recalls its tone exactly, macro assignments and all")
{
    TempFolder library;
    juce::MemoryBlock saved;
    {
        auto processor = makeProcessor (library.folder);
        processor->edit ([] (guitarrero::Tone& tone)
        {
            tone.name = "Solo";
            tone.findBlock ("amp")->choice = "boogie-mark";
            tone.chain.push_back (guitarrero::makeBlock (*guitarrero::findBlockType ("delay"), tone));
        });
        processor->setValue ("delay.mix", 0.6f);
        processor->assignMacro ("delay.mix", 2);
        processor->getParameters()[2]->setValue (0.45f);        // the host moved it after the last edit
        levelDb (*processor);
        processor->getStateInformation (saved);
    }

    auto reopened = makeProcessor (library.folder);
    reopened->setStateInformation (saved.getData(), (int) saved.getSize());
    CHECK (reopened->toneName() == "Solo");
    CHECK (reopened->tone()->findBlock ("amp")->choice == "boogie-mark");
    REQUIRE (reopened->tone()->findBlock ("delay") != nullptr);
    CHECK_NEAR (reopened->value ("delay.mix"), 0.45, 1e-6);
    CHECK (reopened->macroFor ("delay.mix") == 2);
    CHECK (levelDb (*reopened) > -60.0);

    // Garbage from some other plugin leaves the tone alone.
    const char junk[] = "not ours";
    reopened->setStateInformation (junk, (int) sizeof (junk));
    CHECK (reopened->toneName() == "Solo");
}

TEST_CASE ("Plugin: tones go to and come from the library, and the project keeps its own copy")
{
    TempFolder folder;
    {
        Library seed (folder.folder);
        seed.scan();
        seed.createTone ("Rehearsal lead", "boogie-mark");
    }

    auto processor = makeProcessor (folder.folder);
    REQUIRE (processor->library().findTone ("rehearsal-lead") != nullptr);

    processor->loadFromLibrary ("rehearsal-lead");
    CHECK (processor->toneName() == "Rehearsal lead");
    CHECK (processor->linkedTone() == "rehearsal-lead");
    CHECK (processor->link() == ToneProcessor::Link::same);

    // Edited in the project: the library is untouched until saved.
    processor->setValue ("amp.gain", 0.95f);
    CHECK (processor->link() == ToneProcessor::Link::editedHere);
    CHECK (processor->library().findTone ("rehearsal-lead")->get ("amp.gain") != 0.95f);
    CHECK (processor->saveToLibrary());
    CHECK (processor->link() == ToneProcessor::Link::same);
    {
        Library check (folder.folder);
        check.scan();
        CHECK_NEAR (check.findTone ("rehearsal-lead")->get ("amp.gain"), 0.95, 1e-6);
    }

    // Edited elsewhere (the phone, through the tone server): the project keeps its copy and says so.
    juce::Thread::sleep (1100);
    {
        Library phone (folder.folder);
        phone.scan();
        auto tone = *phone.findTone ("rehearsal-lead");
        tone.set ("amp.gain", 0.4f);
        phone.saveTone (tone);
    }
    CHECK (processor->refreshLibrary());
    CHECK (! processor->refreshLibrary());
    CHECK (processor->link() == ToneProcessor::Link::newerInLibrary);
    CHECK_NEAR (processor->value ("amp.gain"), 0.95, 1e-6);

    // Updating takes the library's version.
    processor->loadFromLibrary (processor->linkedTone());
    CHECK_NEAR (processor->value ("amp.gain"), 0.4, 1e-6);
    CHECK (processor->link() == ToneProcessor::Link::same);

    // A tone file from before chains existed loads as "the same", not as edited.
    folder.folder.getChildFile ("tones/old-crunch.json").replaceWithText (
        R"({ "format": 1, "id": "old-crunch", "name": "Old crunch", "amp": "modern-raw", "params": { "gain": 0.4 } })");
    processor->refreshLibrary();
    processor->loadFromLibrary ("old-crunch");
    CHECK (processor->link() == ToneProcessor::Link::same);
    levelDb (*processor);
    CHECK (processor->link() == ToneProcessor::Link::same);
    processor->setValue ("amp.gain", 0.5f);
    CHECK (processor->link() == ToneProcessor::Link::editedHere);
    processor->setValue ("amp.gain", 0.4f);
    CHECK (processor->link() == ToneProcessor::Link::same);      // put back: nothing to save
    processor->loadFromLibrary ("rehearsal-lead");

    // A tone made in the project becomes available everywhere once saved as new.
    processor->edit ([] (guitarrero::Tone& tone) { tone.chain.push_back (guitarrero::makeBlock (*guitarrero::findBlockType ("reverb"), tone)); });
    processor->saveAsNew ("Studio Lead");
    CHECK (processor->linkedTone() == "studio-lead");
    CHECK (processor->link() == ToneProcessor::Link::same);
    {
        Library check (folder.folder);
        check.scan();
        REQUIRE (check.findTone ("studio-lead") != nullptr);
        CHECK (check.findTone ("studio-lead")->findBlock ("reverb") != nullptr);
        CHECK (check.findTone ("rehearsal-lead")->findBlock ("reverb") == nullptr);
    }

    // The library tone is deleted elsewhere: the project still has its sound.
    folder.folder.getChildFile ("tones/studio-lead.json").deleteFile();
    processor->refreshLibrary();
    CHECK (processor->link() == ToneProcessor::Link::gone);
    CHECK (levelDb (*processor) > -60.0);
}

TEST_CASE ("Plugin: works with a mono input, a mono output and other sample rates")
{
    TempFolder library;
    auto processor = makeProcessor (library.folder);

    // One live input channel carries the guitar at half the level of two.
    const double stereo = levelDb (*processor, 0.01f, 2);
    CHECK (levelDb (*processor, 0.01f, 1) < stereo);
    CHECK (levelDb (*processor, 0.01f, 1) > -80.0);

    juce::AudioProcessor::BusesLayout mono;
    mono.inputBuses.add (juce::AudioChannelSet::mono());
    mono.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (processor->isBusesLayoutSupported (mono));
    mono.outputBuses.clear();
    mono.outputBuses.add (juce::AudioChannelSet::create5point1());
    CHECK (! processor->isBusesLayoutSupported (mono));

    processor->prepareToPlay (96000.0, 64);
    CHECK_NEAR (processor->value ("amp.gain"), processor->tone()->get ("amp.gain"), 1e-6);
    CHECK (levelDb (*processor) > -60.0);
}
