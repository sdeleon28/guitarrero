// Renders the plugin's window to a PNG without a host, as a development aid:
//
//     guitarrero_plugin_snapshot <file.png> [--library <folder>] [--tone <id>] [--block <id>] [--size <w>x<h>] [--play <seconds>]
//
// With --play, plucked notes are played through the plugin for that long before the
// picture is taken, with its window on screen, so that the live displays have something to show.

#include "ToneEditor.h"

int main (int argc, char** argv)
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const juce::StringArray arguments (argv + 1, argc - 1);
    const auto valueOf = [&arguments] (const char* name)
    {
        const int index = arguments.indexOf (name);
        return index >= 0 && index + 1 < arguments.size() ? arguments[index + 1].unquoted() : juce::String();
    };
    if (arguments.isEmpty())
        return 1;

    const auto library = valueOf ("--library").isNotEmpty()
                             ? juce::File::getCurrentWorkingDirectory().getChildFile (valueOf ("--library"))
                             : Library::defaultRoot();
    ToneProcessor processor (library);
    processor.setPlayConfigDetails (2, 2, 48000.0, 512);
    processor.prepareToPlay (48000.0, 512);
    if (valueOf ("--tone").isNotEmpty())
        processor.loadFromLibrary (valueOf ("--tone").toStdString());

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    if (const auto size = valueOf ("--size"); size.isNotEmpty())
        editor->setSize (size.upToFirstOccurrenceOf ("x", false, true).getIntValue(), size.fromFirstOccurrenceOf ("x", false, true).getIntValue());
    if (valueOf ("--block").isNotEmpty())
        for (auto* child : editor->getChildren())
            if (auto* builder = dynamic_cast<ToneBuilder*> (child))
                builder->select (valueOf ("--block").toStdString());

    if (const double seconds = valueOf ("--play").getDoubleValue(); seconds > 0.0)
    {
        editor->setVisible (true);
        editor->addToDesktop (0);

        // A note every half second, dying away, at about the pace it would really be played.
        juce::AudioBuffer<float> buffer (2, 512);
        juce::MidiBuffer midi;
        const int total = (int) (seconds * 48000.0);
        for (int pos = 0, block = 0; pos < total; pos += 512, ++block)
        {
            for (int i = 0; i < 512; ++i)
            {
                const double sinceNote = std::fmod ((double) (pos + i) / 48000.0, 0.5);
                const double phase = 2.0 * juce::MathConstants<double>::pi * 196.0 * sinceNote;
                const auto sample = (float) (0.25 * std::exp (-sinceNote * 7.0) * (std::sin (phase) + 0.5 * std::sin (2.0 * phase) + 0.3 * std::sin (3.0 * phase)));
                buffer.setSample (0, i, sample);
                buffer.setSample (1, i, sample);
            }
            processor.processBlock (buffer, midi);
            if (block % 3 == 2)
                juce::MessageManager::getInstance()->runDispatchLoopUntil (32);
        }
    }

    const auto target = juce::File::getCurrentWorkingDirectory().getChildFile (arguments[0]);
    const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
    target.deleteFile();
    if (auto stream = target.createOutputStream())
        juce::PNGImageFormat().writeImageToStream (image, *stream);
    return 0;
}
