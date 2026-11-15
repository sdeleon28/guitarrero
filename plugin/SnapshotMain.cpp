// Renders the plugin's window to a PNG without a host, as a development aid:
//
//     divague_plugin_snapshot <file.png> [--library <folder>] [--tone <id>] [--block <id>]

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
    if (valueOf ("--block").isNotEmpty())
        for (auto* child : editor->getChildren())
            if (auto* builder = dynamic_cast<ToneBuilder*> (child))
                builder->select (valueOf ("--block").toStdString());

    const auto target = juce::File::getCurrentWorkingDirectory().getChildFile (arguments[0]);
    const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
    target.deleteFile();
    if (auto stream = target.createOutputStream())
        juce::PNGImageFormat().writeImageToStream (image, *stream);
    return 0;
}
