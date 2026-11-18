// guitarrero-server: serves a Guitarrero library to the app on other devices.
//
// Run it on the machine where the library lives. The phone, a laptop and any
// other copy of the app then keep their libraries in step with this one, so a
// tone made anywhere turns up everywhere. See docs/library-format.md for what
// it speaks.
//
//     guitarrero-server [--library <folder>] [--port <number>] [--code <six digits>]

#include <atomic>
#include <csignal>
#include <cstdio>

#include <juce_data_structures/juce_data_structures.h>
#include <juce_events/juce_events.h>

#include "../app/Source/Library.h"
#include "../app/Source/SyncService.h"

namespace
{
    std::atomic<bool> shouldStop { false };

    void stopOnSignal (int)
    {
        shouldStop = true;
    }
}

int main (int argc, char** argv)
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const juce::StringArray arguments (argv + 1, argc - 1);

    const auto valueOf = [&arguments] (const char* name)
    {
        const int index = arguments.indexOf (name);
        return index >= 0 && index + 1 < arguments.size() ? arguments[index + 1].unquoted() : juce::String();
    };

    if (arguments.contains ("--help") || arguments.contains ("-h"))
    {
        std::printf ("guitarrero-server [--library <folder>] [--port <number>] [--code <six digits>]\n\n"
                     "Serves a Guitarrero library (default: %s) to the app on other devices.\n",
                     Library::defaultRoot().getFullPathName().toRawUTF8());
        return 0;
    }

    const auto root = valueOf ("--library").isNotEmpty()
                          ? juce::File::getCurrentWorkingDirectory().getChildFile (valueOf ("--library"))
                          : Library::defaultRoot();
    const int port = valueOf ("--port").isNotEmpty() ? valueOf ("--port").getIntValue() : SyncService::defaultPort;

    // Makes the folders a library needs if this is a new one.
    { const Library library (root); }

    // The pairing code is kept with the library, so it survives restarts.
    juce::PropertiesFile::Options options;
    options.millisecondsBeforeSaving = 0;
    juce::PropertiesFile settings (root.getChildFile (".guitarrero").getChildFile ("server.settings"), options);
    if (valueOf ("--code").length() == 6)
        settings.setValue ("pairingCode", valueOf ("--code"));
    settings.setValue ("hosting", false);       // started below, on the chosen port

    SyncService service (root, &settings, [] { std::printf ("library updated by a device\n"); std::fflush (stdout); });
    service.setHosting (true, port);
    settings.saveIfNeeded();

    if (! service.isHosting())
    {
        std::fprintf (stderr, "Could not listen on port %d. Is another guitarrero-server, or an old copy of the app, already running?\n", port);
        return 1;
    }

    std::printf ("Serving %s\n", root.getFullPathName().toRawUTF8());
    std::printf ("Pairing code: %s\n", service.pairingCode().toRawUTF8());
    for (const auto& address : service.addresses())
        std::printf ("Address:      %s%s\n", address.toRawUTF8(), port == SyncService::defaultPort ? "" : (":" + juce::String (port)).toRawUTF8());
    std::printf ("Enter an address and the code under Settings > Tone server in Guitarrero. Ctrl-C stops the server.\n");
    std::fflush (stdout);

    std::signal (SIGINT, stopOnSignal);
    std::signal (SIGTERM, stopOnSignal);
    // The listener runs on its own thread; this one only delivers its messages.
    while (! shouldStop)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (200);

    std::printf ("Stopped.\n");
    return 0;
}
