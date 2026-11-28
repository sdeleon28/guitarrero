#pragma once

#include <juce_events/juce_events.h>

#include <atomic>
#include <functional>
#include <map>

#include "guitarrero/Bounce.h"

#include "Library.h"

/// Renders a song offline into a WAV file, one bounce at a time, on a thread of its own.
///
/// Used from the message thread; it says when a bounce ends through onFinished, on the
/// message thread too.
class Bouncer final
{
public:
    /// What a bounce plays, copied as it starts so the song can change meanwhile.
    struct Request
    {
        guitarrero::BounceSource source;    // what is in memory, newer than what is on disk; song is filled in here
        bool takeOnDisk = false;            // the take, or the stems, still to be read: on the bounce's thread
        bool stemsOnDisk = false;
        guitarrero::Song song;
        guitarrero::SongUserData data;
        std::map<std::string, guitarrero::Tone> tones;     // the song's tones as they are now
        double deviceRate = 0.0;            // the rate to bounce at when there is no take to follow
        juce::File target;
    };

    Bouncer (Library& libraryToUse, const guitarrero::Resources& resourcesToUse) noexcept
        : library (libraryToUse), resources (resourcesToUse) {}

    /// Stops a bounce still running and waits for it.
    ~Bouncer();

    /// Starts a bounce. Returns false, and starts nothing, while another runs.
    bool start (Request request);

    bool isRunning() const noexcept { return running; }
    void cancel() noexcept { cancelled.store (true); }

    /// How far along the bounce is, 0..1.
    float progress() const noexcept { return done.load(); }

    /// The file the last bounce wrote, or, when it wrote none, why: empty with neither.
    const juce::File& lastFile() const noexcept { return written; }
    const juce::String& lastError() const noexcept { return error; }

    std::function<void()> onFinished;

private:
    void finished (const juce::File& target, const juce::String& why);

    Library& library;
    const guitarrero::Resources& resources;

    bool running = false;
    juce::File written;
    juce::String error;
    std::atomic<float> done { 0.0f };
    std::atomic<bool> cancelled { false };

    // Last, so it is the first to go.
    juce::ThreadPool thread { 1 };

    JUCE_DECLARE_WEAK_REFERENCEABLE (Bouncer)
};
