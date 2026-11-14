#include <juce_gui_basics/juce_gui_basics.h>

#include "AppState.h"
#include "AudioHost.h"
#include "MainComponent.h"

class DivagueApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override { return false; }

    void initialise (const juce::String& commandLine) override
    {
        juce::PropertiesFile::Options options;
        options.applicationName = "Divague";
        options.filenameSuffix = ".settings";
        options.osxLibrarySubFolder = "Application Support";
        options.millisecondsBeforeSaving = 800;
        properties.setStorageParameters (options);

        juce::Desktop::getInstance().setScreenSaverEnabled (false);

        host = std::make_unique<AudioHost>();
        state = std::make_unique<AppState> (host->engine(), properties.getUserSettings());

        // Development aid: "--snapshot <file.png>" renders the interface to an image and exits.
        if (commandLine.contains ("--snapshot"))
        {
            const auto target = juce::File::getCurrentWorkingDirectory().getChildFile (
                commandLine.fromFirstOccurrenceOf ("--snapshot", false, false).trim().unquoted());
            MainComponent component (*host, *state, {});
            const auto image = component.createComponentSnapshot (component.getLocalBounds(), true, 2.0f);
            target.deleteFile();
            if (auto stream = target.createOutputStream())
                juce::PNGImageFormat().writeImageToStream (image, *stream);
            quit();
            return;
        }

        // The window appears straight away; audio starts once microphone access is granted.
        window = std::make_unique<MainWindow> (*host, *state, juce::String());

        juce::RuntimePermissions::request (juce::RuntimePermissions::recordAudio, [this] (bool granted)
        {
            if (host == nullptr)
                return;

            auto error = granted ? host->start (state->inputDevice()) : juce::String ("Audio input permission was denied. Enable it in Settings.");
            if (error.isEmpty() && state->bufferSize() != host->getBufferSize())
                host->setBufferSize (state->bufferSize());

            window.reset();
            window = std::make_unique<MainWindow> (*host, *state, error);
        });
    }

    void shutdown() override
    {
        window.reset();
        state.reset();
        host.reset();
        properties.saveIfNeeded();
        properties.closeFiles();
    }

    void systemRequestedQuit() override { quit(); }

    void suspended() override { properties.saveIfNeeded(); }

private:
    class MainWindow final : public juce::DocumentWindow
    {
    public:
        MainWindow (AudioHost& host, AppState& state, const juce::String& error)
            : DocumentWindow ("Divague", palette::background, DocumentWindow::closeButton | DocumentWindow::minimiseButton)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new MainComponent (host, state, error), true);

           #if JUCE_IOS || JUCE_ANDROID
            setFullScreen (true);
           #else
            setResizable (true, false);
            setResizeLimits (720, 340, 1600, 900);
            centreWithSize (getWidth(), getHeight());
           #endif

            setVisible (true);
        }

        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    };

    juce::ApplicationProperties properties;
    std::unique_ptr<AudioHost> host;
    std::unique_ptr<AppState> state;
    std::unique_ptr<MainWindow> window;
};

START_JUCE_APPLICATION (DivagueApplication)
