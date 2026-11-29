#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include "../../app/Source/Arranger.h"
#include "../../app/Source/AudioHost.h"
#include "../../app/Source/Controller.h"
#include "../../app/Source/Library.h"
#include "../../app/Source/Mixer.h"
#include "../../app/Source/Playhead.h"
#include "../../app/Source/SongDocument.h"
#include "../../app/Source/SongStore.h"
#include "../../app/Source/Tones.h"
#include "../../app/Source/SyncService.h"
#include "../TestFramework.h"

namespace apptest
{

/// A folder that removes itself.
struct TempFolder
{
    TempFolder() : folder (juce::File::getSpecialLocation (juce::File::tempDirectory)
                               .getChildFile ("guitarrero-test-" + juce::Uuid().toString()))
    {
        folder.createDirectory();
    }

    ~TempFolder() { folder.deleteRecursively(); }

    juce::File folder;
};

/// Lets queued messages, timers and background results be delivered.
inline void pump (int milliseconds)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil (milliseconds);
}

/// Pumps until a condition holds or a timeout passes. Returns whether it held.
template <typename Condition>
bool pumpUntil (Condition&& condition, int timeoutMs = 5000)
{
    const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
    while (! condition())
    {
        if (juce::Time::getMillisecondCounter() > deadline)
            return false;
        pump (10);
    }
    return true;
}

/// Writes a short sine wave as a 16-bit WAV file.
inline void writeWav (const juce::File& file, double seconds, double sampleRate = 22050.0, float level = 0.25f)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
    juce::WavAudioFormat wav;
    const auto options = juce::AudioFormatWriterOptions().withSampleRate (sampleRate).withNumChannels (1).withBitsPerSample (16);
    auto writer = wav.createWriterFor (stream, options);

    std::vector<float> samples ((size_t) (seconds * sampleRate));
    for (size_t i = 0; i < samples.size(); ++i)
        samples[i] = level * (float) std::sin (2.0 * 3.14159265358979323846 * 220.0 * (double) i / sampleRate);
    const float* channel = samples.data();
    writer->writeFromFloatArrays (&channel, 1, (int) samples.size());
}

/// Adds a song with two sections and, optionally, two short stems to a library folder.
inline void addSong (const juce::File& root, const std::string& id, const std::string& title, double lengthBeats = 32.0, bool withStems = true)
{
    guitarrero::Song song;
    song.id = id;
    song.title = title;
    song.bpm = 120.0;
    song.lengthBeats = lengthBeats;
    song.sections = { { "Verse", 0.0, 0x5761c6 }, { "Chorus", lengthBeats / 2.0, 0xe8a016 } };
    if (withStems)
        song.stems = { { "Drums", "drums", "drums.wav" }, { "Bass", "bass", "bass.wav", 0x2f6fe6 } };

    const auto folder = root.getChildFile ("songs").getChildFile (juce::String (id));
    folder.createDirectory();
    folder.getChildFile ("song.json").replaceWithText (juce::String (guitarrero::toJson (song)));
    for (const auto& stem : song.stems)
        writeWav (folder.getChildFile (juce::String (stem.file)), 2.0);
}

/// Runs the audio engine by hand, as the device callback would, while keeping
/// the message loop turning so the controller's timer runs.
inline void runAudio (AudioHost& host, double seconds, float inputLevel = 0.0f)
{
    constexpr int block = 512;
    std::vector<float> in ((size_t) block), left ((size_t) block), right ((size_t) block);
    for (size_t i = 0; i < in.size(); ++i)
        in[i] = inputLevel * (float) std::sin (2.0 * 3.14159265358979323846 * 220.0 * (double) i / 48000.0);

    const int blocks = (int) (seconds * 48000.0 / block);
    for (int i = 0; i < blocks; ++i)
    {
        host.session().process (in.data(), left.data(), right.data(), block);
        if (i % 4 == 0)
            pump (2);
    }
    pump (40);
}

/// An audio host, a library in a temporary folder and a controller on top, with no audio device.
struct Rig
{
    explicit Rig (int numSongs = 3)
    {
        for (int i = 0; i < numSongs; ++i)
            addSong (temp.folder, "song-" + std::to_string (i + 1), "Song " + std::to_string (i + 1));
        start();
    }

    void start()
    {
        host = std::make_unique<AudioHost>();
        const auto error = host->prepareOffline (48000.0, 512);
        if (error.isNotEmpty())
            throw std::runtime_error (error.toStdString());
        library = std::make_unique<Library> (temp.folder);
        controller = std::make_unique<Controller> (*host, *library, nullptr);
    }

    /// Saves and closes everything down, as quitting the app and choosing Save would.
    void stop()
    {
        if (controller != nullptr)
            controller->save();
        controller.reset();
        library.reset();
        host.reset();
    }

    TempFolder temp;
    std::unique_ptr<AudioHost> host;
    std::unique_ptr<Library> library;
    std::unique_ptr<Controller> controller;
};

} // namespace apptest
