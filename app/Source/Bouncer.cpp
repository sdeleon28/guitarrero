#include "Bouncer.h"

#include <juce_audio_formats/juce_audio_formats.h>

namespace
{
    /// Writes a stereo bounce as a 24-bit WAV file, through a file beside it so a half written one is never left.
    bool writeWav (const juce::File& target, const guitarrero::Bounced& bounced)
    {
        target.getParentDirectory().createDirectory();
        const auto temp = target.getSiblingFile ("." + target.getFileName() + ".part");
        temp.deleteFile();
        {
            std::unique_ptr<juce::OutputStream> stream (temp.createOutputStream());
            if (stream == nullptr)
                return false;
            juce::WavAudioFormat wav;
            const auto options = juce::AudioFormatWriterOptions().withSampleRate (bounced.sampleRate).withNumChannels (2).withBitsPerSample (24);
            auto writer = wav.createWriterFor (stream, options);
            if (writer == nullptr)
                return false;
            const float* channels[] = { bounced.left.data(), bounced.right.data() };
            if (! writer->writeFromFloatArrays (channels, 2, (int) bounced.left.size()))
            {
                writer.reset();
                temp.deleteFile();
                return false;
            }
        }
        target.deleteFile();
        return temp.moveFileTo (target);
    }
}

Bouncer::~Bouncer()
{
    cancelled.store (true);
    thread.removeAllJobs (true, 20000);
    masterReference.clear();
}

bool Bouncer::start (Request request)
{
    if (running)
        return false;

    running = true;
    written = juce::File();
    error.clear();
    done.store (0.0f);
    cancelled.store (false);

    Library* lib = &library;
    const guitarrero::Resources* res = &resources;
    std::atomic<float>* progress = &done;
    std::atomic<bool>* stop = &cancelled;
    juce::WeakReference<Bouncer> weak (this);

    thread.addJob ([request = std::move (request), lib, res, progress, stop, weak]() mutable
    {
        auto& source = request.source;
        if (request.takeOnDisk)
            source.take = lib->loadTake (request.song.id);
        if (request.stemsOnDisk)
            source.stems = lib->loadStems (request.song);

        // The song's tones built afresh at the bounce's rate: the live session's chains are not to be run here.
        const double rate = source.take != nullptr ? source.take->sampleRate
                          : request.deviceRate > 0.0 ? request.deviceRate : 48000.0;
        const auto& tones = request.tones;
        source.song = guitarrero::prepareSong (request.song, request.data,
                                               [&tones] (const std::string& id) -> const guitarrero::Tone*
                                               {
                                                   const auto found = tones.find (id);
                                                   return found != tones.end() ? &found->second : nullptr;
                                               },
                                               guitarrero::freshChains (*res, rate));

        const auto bounced = guitarrero::bounceSong (source, rate, 8.0, [progress, stop] (float along)
        {
            progress->store (along);
            return ! stop->load();
        });

        juce::String why;
        if (bounced.cancelled)
            why = "Bounce stopped";
        else if (bounced.left.empty() || ! writeWav (request.target, bounced))
            why = "Could not write " + request.target.getFileName();

        const auto target = request.target;
        juce::MessageManager::callAsync ([weak, target, why]
        {
            if (auto* self = weak.get())
                self->finished (target, why);
        });
    });
    return true;
}

void Bouncer::finished (const juce::File& target, const juce::String& why)
{
    running = false;
    written = why.isEmpty() ? target : juce::File();
    error = why;
    if (onFinished)
        onFinished();
}
