#include <juce_gui_basics/juce_gui_basics.h>

#include "AudioHost.h"
#include "Controller.h"
#include "Library.h"
#include "MainComponent.h"
#include "SyncService.h"
#include "ui/PerformScreen.h"
#include "ui/ToneBuilder.h"

class GuitarreroApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    // A snapshot or a smoke test may run beside the app that is open.
    bool moreThanOneInstanceAllowed() override
    {
        const auto arguments = getCommandLineParameters();
        return arguments.contains ("--snapshot") || arguments.contains ("--smoke-test");
    }

    void initialise (const juce::String& commandLine) override
    {
        // Options are written "--name value".
        const auto arguments = juce::StringArray::fromTokens (commandLine, true);
        const auto has = [&arguments] (const char* name) { return arguments.contains (name); };
        const auto valueOf = [&arguments] (const char* name)
        {
            const int index = arguments.indexOf (name);
            return index >= 0 && index + 1 < arguments.size() ? arguments[index + 1].unquoted() : juce::String();
        };
        const bool snapshot = has ("--snapshot") && valueOf ("--snapshot").isNotEmpty();

        // Development aid: "--smoke-test" starts the real app with the real audio
        // device, silent and without touching saved settings or the network,
        // plays for a few seconds, reports how it went and quits.
        const bool smokeTest = has ("--smoke-test");

        juce::PropertiesFile::Options options;
        options.applicationName = "Guitarrero";
        options.filenameSuffix = ".settings";
        options.osxLibrarySubFolder = "Application Support";
        options.millisecondsBeforeSaving = 800;
        properties.setStorageParameters (options);

        juce::Desktop::getInstance().setScreenSaverEnabled (false);

        // "--library <folder>" uses another library than the usual one, for trying things out.
        const auto root = valueOf ("--library").isNotEmpty()
                              ? juce::File::getCurrentWorkingDirectory().getChildFile (valueOf ("--library"))
                              : Library::defaultRoot();

        // A snapshot must not disturb the saved settings.
        auto* settings = snapshot || smokeTest ? nullptr : properties.getUserSettings();

        host = std::make_unique<AudioHost>();
        library = std::make_unique<Library> (root);
        controller = std::make_unique<Controller> (*host, *library, settings);
        sync = std::make_unique<SyncService> (root, settings, [this]
        {
            if (controller != nullptr)
                controller->reloadLibrary();
        });

        // Development aid: "--snapshot <file.png> [--screen <name>] [--size <w>x<h>] [--range <from>-<to>] [--curves [<slot>:<key>]]"
        // "[--launch-flash <beat>]" renders one screen to an image and exits; the range is in beats, and
        // the launch flash is shown as it is at that beat of a song launched from beat 0 (its count-in is
        // the song's preamble, or two bars).
        if (snapshot)
        {
            const auto target = juce::File::getCurrentWorkingDirectory().getChildFile (valueOf ("--snapshot"));
            if (has ("--range"))
                controller->playhead().setRange ({ valueOf ("--range").upToFirstOccurrenceOf ("-", false, false).getDoubleValue(),
                                        valueOf ("--range").fromFirstOccurrenceOf ("-", false, false).getDoubleValue() });
            MainComponent component (*controller, *sync, {});
            if (has ("--size"))
            {
                const auto size = valueOf ("--size");
                component.setSize (size.upToFirstOccurrenceOf ("x", false, true).getIntValue(),
                                   size.fromFirstOccurrenceOf ("x", false, true).getIntValue());
            }
            component.showScreen (MainComponent::screenNamed (valueOf ("--screen")));

            // "--curves [<slot>:<key>]" shows the range's lanes on the play screen, with one in focus.
            if (has ("--curves"))
            {
                std::function<void (juce::Component&)> visit = [&] (juce::Component& parent)
                {
                    for (auto* child : parent.getChildren())
                    {
                        if (auto* play = dynamic_cast<PerformScreen*> (child))
                        {
                            const auto lane = valueOf ("--curves");
                            const Arranger::Lane focused { lane.upToFirstOccurrenceOf (":", false, false).getIntValue(),
                                                             lane.fromFirstOccurrenceOf (":", false, false).toStdString() };
                            play->drawLanes (lane.contains (":") ? &focused : nullptr);
                        }
                        visit (*child);
                    }
                };
                visit (component);
            }

            // "--block <id>" opens that block in whichever tone builder is showing.
            if (has ("--block"))
            {
                std::function<void (juce::Component&)> visit = [&] (juce::Component& parent)
                {
                    for (auto* child : parent.getChildren())
                    {
                        if (auto* builder = dynamic_cast<ToneBuilder*> (child); builder != nullptr && builder->isVisible() && parent.isVisible())
                            builder->select (valueOf ("--block").toStdString());
                        visit (*child);
                    }
                };
                visit (component);
            }

            if (has ("--launch-flash"))
                component.previewLaunchFlash (valueOf ("--launch-flash").getDoubleValue());

            const auto image = component.createComponentSnapshot (component.getLocalBounds(), true, 2.0f);
            target.deleteFile();
            if (auto stream = target.createOutputStream())
                juce::PNGImageFormat().writeImageToStream (image, *stream);
            quit();
            return;
        }

        // Edits are synced with the tone server without being asked, as long
        // as nothing is playing: a sync that brings changes in reloads tones.
        if (! smokeTest)
        {
            controller->onSaved = [this] { if (sync != nullptr) sync->syncSoon(); };
            sync->setAutoSync (true, [this]
            {
                return controller != nullptr && ! controller->playhead().isPlaying() && ! controller->playhead().isTakeRecording()
                       && controller->mode() != Controller::Mode::live;
            });
            // On stage nothing syncs at all, not even when asked: see SyncService::holdWhile.
            sync->holdWhile ([this] { return controller != nullptr && controller->mode() == Controller::Mode::live; });
        }

        // The window appears straight away; audio starts once microphone access is granted.
        window = std::make_unique<MainWindow> (*controller, *sync, juce::String());

        // Before anything else, the library catches up with the server, if there is one.
        if (! smokeTest)
            sync->catchUp();

        juce::RuntimePermissions::request (juce::RuntimePermissions::recordAudio, [this, smokeTest] (bool granted)
        {
            if (host == nullptr)
                return;

            if (smokeTest)
            {
                const auto error = granted ? host->start ({}) : juce::String ("no audio input permission");
                host->setMuted (true);
                host->session().stems().setLevel (0.0f);     // the kill switch leaves the backing playing: turn that down too
                controller->audioStarted();
                controller->playhead().padTapped (0.0);
                std::printf ("smoke test: audio %s\n", error.isEmpty() ? "started" : error.toRawUTF8());

                juce::Timer::callAfterDelay (4000, [this]
                {
                    const auto status = host->getStatus();
                    std::printf ("smoke test: %s, %.0f Hz, buffer %d, %d inputs, cpu %.0f%%, %d dropouts, song \"%s\" %s at beat %.1f\n",
                                 status.deviceName.toRawUTF8(), status.sampleRate, status.bufferSize, status.numInputs,
                                 status.cpu * 100.0, status.xruns, controller->song().title.c_str(),
                                 controller->playhead().isPlaying() ? "playing" : "stopped", controller->playhead().position());
                    std::fflush (stdout);
                    quit();
                });
                return;
            }

            const auto preferred = properties.getUserSettings()->getValue ("inputDevice");
            const auto error = granted ? host->start (preferred)
                                       : juce::String ("Audio input permission was denied. Enable it in Settings.");
            if (error.isEmpty())
                controller->audioStarted();

            window.reset();
            window = std::make_unique<MainWindow> (*controller, *sync, error);
        });
    }

    void shutdown() override
    {
        window.reset();
        sync.reset();
        controller.reset();
        library.reset();
        host.reset();
        properties.saveIfNeeded();
        properties.closeFiles();
    }

    // Edits not saved are asked about before they are lost.
    void systemRequestedQuit() override
    {
        if (controller == nullptr || ! controller->hasUnsavedChanges())
        {
            quit();
            return;
        }
        if (asking)
            return;
        asking = true;
        const auto options = juce::MessageBoxOptions()
                                 .withIconType (juce::MessageBoxIconType::NoIcon)
                                 .withTitle ("Save your edits before quitting?")
                                 .withMessage ("Edits that are not saved are lost.")
                                 .withButton ("Save", 1)
                                 .withButton ("Don't Save", 2)
                                 .withButton ("Cancel", 0);
        juce::AlertWindow::showAsync (options, [this] (int result)
        {
            asking = false;
            if (result == 0)
                return;
            if (result == 1 && controller != nullptr)
                controller->save();
            quit();
        });
    }

    void suspended() override { properties.saveIfNeeded(); }

    // Back at the front (iOS), the library catches up again: the other devices
    // may have changed things meanwhile.
    void resumed() override
    {
        if (sync != nullptr && ! getCommandLineParameters().contains ("--smoke-test"))
            sync->catchUp();
    }

private:
    class MainWindow final : public juce::DocumentWindow
    {
    public:
        MainWindow (Controller& controllerToUse, SyncService& sync, const juce::String& error)
            : DocumentWindow ("Guitarrero", theme::background, DocumentWindow::allButtons), controller (controllerToUse)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new MainComponent (controllerToUse, sync, error), true);

           #if JUCE_IOS || JUCE_ANDROID
            setFullScreen (true);
           #else
            // Resizable up to any screen, so the green button and Ctrl-Cmd-F take it full screen.
            setResizable (true, false);
            setResizeLimits (760, 380, 16000, 16000);
            centreWithSize (getWidth(), getHeight());
           #endif

            setVisible (true);
        }

        // Keys nothing on screen took, such as a text field typing a space, end up here.
        bool keyPressed (const juce::KeyPress& key) override
        {
            // The space bar plays and stops, from any screen, as in a DAW.
            if (key == juce::KeyPress (juce::KeyPress::spaceKey))
            {
                controller.playhead().togglePlay();
                return true;
            }
            using Mods = juce::ModifierKeys;
            const auto pressed = [&key] (int code, int mods) { return key == juce::KeyPress (code, mods, 0); };

            if (pressed ('s', Mods::commandModifier))
            {
                controller.save();
                return true;
            }
            if (pressed ('u', 0) || pressed ('z', Mods::commandModifier))
            {
                controller.undo();
                return true;
            }
            if (pressed ('r', Mods::ctrlModifier) || pressed ('z', Mods::commandModifier | Mods::shiftModifier))
            {
                controller.redo();
                return true;
            }
           #if JUCE_MAC
            if (pressed ('f', Mods::commandModifier | Mods::ctrlModifier)
                || pressed (juce::KeyPress::returnKey, Mods::altModifier))
            {
                if (auto* peer = getPeer())
                    peer->setFullScreen (! peer->isFullScreen());
                return true;
            }
           #endif
            if (auto* content = getContentComponent(); content != nullptr && content->keyPressed (key))
                return true;
            return DocumentWindow::keyPressed (key);
        }

        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }

    private:
        Controller& controller;
    };

    juce::ApplicationProperties properties;
    bool asking = false;
    std::unique_ptr<AudioHost> host;
    std::unique_ptr<Library> library;
    std::unique_ptr<Controller> controller;
    std::unique_ptr<SyncService> sync;
    std::unique_ptr<MainWindow> window;
};

START_JUCE_APPLICATION (GuitarreroApplication)
