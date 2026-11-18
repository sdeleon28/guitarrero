#include "TestFramework.h"
#include "TestHelpers.h"

#include <chrono>
#include <memory>

#include "guitarrero/StemPlayer.h"

using namespace guitarrero;
using namespace helpers;

namespace
{
    constexpr double sr = 48000.0;
    constexpr double pi = 3.14159265358979323846;

    /// A 16-bit clip whose sample at frame n is n, so the output tells which frame was read.
    std::shared_ptr<AudioClip> rampClip (int frames, double rate = sr, int channels = 1)
    {
        auto clip = std::make_shared<AudioClip>();
        clip->channels = channels;
        clip->sampleRate = rate;
        clip->pcm16.resize ((size_t) (frames * channels));
        for (int f = 0; f < frames; ++f)
            for (int c = 0; c < channels; ++c)
                clip->pcm16[(size_t) (f * channels + c)] = (std::int16_t) (c == 0 ? f : -f);
        return clip;
    }

    /// A 16-bit clip holding one constant value.
    std::shared_ptr<AudioClip> flatClip (int frames, float value, double rate = sr)
    {
        auto clip = std::make_shared<AudioClip>();
        clip->sampleRate = rate;
        clip->pcm16.assign ((size_t) frames, (std::int16_t) std::lround (value * 32768.0f));
        return clip;
    }

    std::shared_ptr<const StemSet> makeSet (std::vector<std::shared_ptr<const AudioClip>> clips, double offsetSeconds = 0.0)
    {
        auto set = std::make_shared<StemSet>();
        set->clips = std::move (clips);
        set->bpm = 120.0;
        set->audioOffsetSeconds = offsetSeconds;
        return set;
    }

    /// A playing span at 120 bpm / 48 kHz starting on a given output sample of the song.
    Transport::Span playing (std::int64_t startSample, int numSamples, bool discontinuity = false)
    {
        Transport::Span span;
        span.playing = true;
        span.numSamples = numSamples;
        span.beatsPerSample = 1.0 / 24000.0;
        span.startBeat = (double) startSample * span.beatsPerSample;
        span.discontinuity = discontinuity;
        return span;
    }

    Transport::Span stopped (int numSamples, bool discontinuity = false)
    {
        Transport::Span span;
        span.numSamples = numSamples;
        span.discontinuity = discontinuity;
        return span;
    }

    struct Stereo { std::vector<float> l, r; };

    Stereo render (StemPlayer& player, const Transport::Span& span)
    {
        Stereo out { std::vector<float> ((size_t) span.numSamples, 0.0f), std::vector<float> ((size_t) span.numSamples, 0.0f) };
        player.render (span, out.l.data(), out.r.data(), span.numSamples);
        return out;
    }

    /// Which clip frame a ramp clip's output sample came from.
    int frameOf (float sample) { return (int) std::lround (sample * 32768.0f); }
}

// --- mixClip ----------------------------------------------------------------------

TEST_CASE ("AudioClip: frames and length follow the channel count and rate")
{
    AudioClip clip;
    CHECK (clip.numFrames() == 0);
    CHECK (clip.isFloat());

    clip.channels = 2;
    clip.sampleRate = 44100.0;
    clip.pcm16.resize (88200);
    CHECK (! clip.isFloat());
    CHECK (clip.numFrames() == 44100);
    CHECK_NEAR (clip.lengthSeconds(), 1.0, 1e-9);
}

TEST_CASE ("AudioClip: a mono clip at the output rate is copied to both sides, scaled")
{
    const auto clip = rampClip (1000);
    std::vector<float> l (64, 0.0f), r (64, 0.0f);
    mixClip (*clip, 100.0, 1.0, 0.5f, 0.5f, 1.0f, 0.0f, l.data(), r.data(), 64);

    for (int i = 0; i < 64; ++i)
    {
        CHECK_NEAR (l[(size_t) i], 0.5 * (100 + i) / 32768.0, 1e-7);
        CHECK_NEAR (r[(size_t) i], l[(size_t) i], 1e-9);
    }
}

TEST_CASE ("AudioClip: a stereo clip keeps its sides apart")
{
    const auto clip = rampClip (1000, sr, 2);
    std::vector<float> l (16, 0.0f), r (16, 0.0f);
    mixClip (*clip, 10.0, 1.0, 1.0f, 1.0f, 1.0f, 0.0f, l.data(), r.data(), 16);
    CHECK (frameOf (l[5]) == 15);
    CHECK (frameOf (r[5]) == -15);
}

TEST_CASE ("AudioClip: float clips play at full depth")
{
    AudioClip clip;
    clip.pcmFloat = { 0.1f, -0.2f, 0.3f, 1.0e-6f };
    std::vector<float> l (4, 0.0f);
    mixClip (clip, 0.0, 1.0, 1.0f, 1.0f, 1.0f, 0.0f, l.data(), nullptr, 4);
    CHECK_NEAR (l[0], 0.1, 1e-7);
    CHECK_NEAR (l[1], -0.2, 1e-7);
    CHECK_NEAR (l[3], 1.0e-6, 1e-9);
}

TEST_CASE ("AudioClip: outside the clip there is silence")
{
    const auto clip = rampClip (100);
    std::vector<float> l (64, 0.0f), r (64, 0.0f);

    mixClip (*clip, -32.0, 1.0, 1.0f, 1.0f, 1.0f, 0.0f, l.data(), r.data(), 64);
    for (int i = 0; i < 32; ++i)
        CHECK (l[(size_t) i] == 0.0f);
    CHECK (frameOf (l[33]) == 1);

    std::fill (l.begin(), l.end(), 0.0f);
    mixClip (*clip, 90.0, 1.0, 1.0f, 1.0f, 1.0f, 0.0f, l.data(), r.data(), 64);
    CHECK (frameOf (l[9]) == 99);
    for (int i = 10; i < 64; ++i)
        CHECK (l[(size_t) i] == 0.0f);

    std::fill (l.begin(), l.end(), 0.0f);
    mixClip (*clip, 5000.0, 1.0, 1.0f, 1.0f, 1.0f, 0.0f, l.data(), r.data(), 64);
    mixClip (*clip, -5000.0, 1.0, 1.0f, 1.0f, 1.0f, 0.0f, l.data(), r.data(), 64);
    CHECK (peak (l) == 0.0f);
}

TEST_CASE ("AudioClip: mixing adds to what is already there")
{
    const auto clip = flatClip (100, 0.25f);
    std::vector<float> l (8, 0.5f);
    mixClip (*clip, 0.0, 1.0, 1.0f, 1.0f, 1.0f, 0.0f, l.data(), nullptr, 8);
    CHECK_NEAR (l[3], 0.75, 1e-4);
}

TEST_CASE ("AudioClip: the gain glides across the block and the envelope stays within 0..1")
{
    const auto clip = flatClip (1000, 0.5f);

    std::vector<float> l (100, 0.0f);
    mixClip (*clip, 0.0, 1.0, 0.0f, 1.0f, 1.0f, 0.0f, l.data(), nullptr, 100);
    CHECK_NEAR (l[0], 0.0, 1e-6);
    CHECK_NEAR (l[50], 0.25, 1e-4);
    CHECK_NEAR (l[99], 0.495, 1e-4);

    // An envelope rising from below zero and past one is clipped at both ends.
    std::fill (l.begin(), l.end(), 0.0f);
    mixClip (*clip, 0.0, 1.0, 1.0f, 1.0f, -0.2f, 0.02f, l.data(), nullptr, 100);
    CHECK_NEAR (l[0], 0.0, 1e-6);
    CHECK_NEAR (l[10], 0.0, 1e-6);
    CHECK_NEAR (l[35], 0.25, 1e-4);
    CHECK_NEAR (l[60], 0.5, 1e-4);
    CHECK_NEAR (l[99], 0.5, 1e-4);
}

TEST_CASE ("AudioClip: a clip at another rate is resampled accurately")
{
    // A 440 Hz sine recorded at 44.1 kHz, played into a 48 kHz output.
    AudioClip clip;
    clip.sampleRate = 44100.0;
    clip.pcmFloat.resize (44100);
    for (size_t i = 0; i < clip.pcmFloat.size(); ++i)
        clip.pcmFloat[i] = 0.5f * (float) std::sin (2.0 * pi * 440.0 * (double) i / 44100.0);

    std::vector<float> l (4800, 0.0f);
    const double step = 44100.0 / 48000.0;
    mixClip (clip, 1000.0, step, 1.0f, 1.0f, 1.0f, 0.0f, l.data(), nullptr, 4800);

    double worst = 0.0;
    for (int i = 0; i < 4800; ++i)
    {
        const double clipFrame = 1000.0 + step * i;
        const double ideal = 0.5 * std::sin (2.0 * pi * 440.0 * clipFrame / 44100.0);
        worst = std::max (worst, std::fabs (ideal - l[(size_t) i]));
    }
    CHECK (worst < 1.0e-4);
}

TEST_CASE ("AudioClip: an empty clip or an empty request does nothing")
{
    AudioClip empty;
    std::vector<float> l (8, 0.0f);
    mixClip (empty, 0.0, 1.0, 1.0f, 1.0f, 1.0f, 0.0f, l.data(), nullptr, 8);
    mixClip (*rampClip (10), 0.0, 1.0, 1.0f, 1.0f, 1.0f, 0.0f, l.data(), nullptr, 0);
    mixClip (*rampClip (10), 0.0, 1.0, 1.0f, 1.0f, 1.0f, 0.0f, nullptr, nullptr, 8);
    CHECK (peak (l) == 0.0f);
}

// --- StemPlayer -------------------------------------------------------------------

TEST_CASE ("StemPlayer: the playhead picks the frame, through tempo and offset")
{
    StemPlayer player;
    player.prepare (sr);
    player.setStems (makeSet ({ rampClip (30000) }, 0.1)); // beat 0 is 4800 frames into the audio

    // Start one beat in (24000 output samples at 120 bpm), and look past the fade-in.
    const auto out = render (player, playing (24000, 1024));
    CHECK (frameOf (out.l[600]) == 24000 + 4800 + 600);
    CHECK (frameOf (out.l[1023]) == 24000 + 4800 + 1023);
    CHECK (frameOf (out.r[1023]) == frameOf (out.l[1023]));
}

TEST_CASE ("StemPlayer: consecutive spans never skip or repeat a sample")
{
    StemPlayer player;
    player.prepare (sr);
    // An offset that puts every frame position right on a rounding boundary.
    player.setStems (makeSet ({ rampClip (32000) }, 0.5 / sr));

    std::int64_t position = 0;
    int expected = -1;
    for (int size : { 512, 1, 37, 256, 255, 1000, 3, 64, 2048, 129, 4096 })
    {
        const auto out = render (player, playing (position, size));
        for (int i = 0; i < size; ++i)
        {
            if (position + i < 400)
                continue; // still fading in
            const int frame = frameOf (out.l[(size_t) i]);
            if (expected >= 0)
                CHECK (frame == expected);
            expected = frame + 1;
        }
        position += size;
    }
    CHECK (expected > 8000);
}

TEST_CASE ("StemPlayer: stems at another sample rate stay in step")
{
    StemPlayer player;
    player.prepare (sr);
    player.setStems (makeSet ({ rampClip (30000, 24000.0) }));

    // One second into the song is frame 24000 of a 24 kHz clip.
    const auto out = render (player, playing (48000, 1024));
    CHECK_NEAR (out.l[1000] * 32768.0, 24000.0 + 500.0, 0.01);
    CHECK_NEAR (out.l[1001] * 32768.0, 24000.0 + 500.5, 0.01);
}

TEST_CASE ("StemPlayer: nothing plays while stopped")
{
    StemPlayer player;
    player.prepare (sr);
    player.setStems (makeSet ({ flatClip (48000, 0.5f) }));

    const auto out = render (player, stopped (512));
    CHECK (peak (out.l) == 0.0f);
}

TEST_CASE ("StemPlayer: playback fades in at the start")
{
    StemPlayer player;
    player.prepare (sr);
    player.setStems (makeSet ({ flatClip (48000, 0.5f) }));

    const auto out = render (player, playing (1000, 512));
    CHECK (out.l[0] < 0.01f);
    for (size_t i = 1; i < out.l.size(); ++i)
        CHECK (out.l[i] >= out.l[i - 1] - 1.0e-6f);
    CHECK_NEAR (out.l[511], 0.5, 1e-3);
}

TEST_CASE ("StemPlayer: stopping fades out instead of cutting")
{
    StemPlayer player;
    player.prepare (sr);
    player.setStems (makeSet ({ flatClip (48000, 0.5f) }));
    render (player, playing (0, 1024));

    const auto out = render (player, stopped (1024));
    CHECK_NEAR (out.l[0], 0.5, 0.01);
    float biggestStep = 0.0f;
    for (size_t i = 1; i < out.l.size(); ++i)
        biggestStep = std::max (biggestStep, std::fabs (out.l[i] - out.l[i - 1]));
    CHECK (biggestStep < 0.01f);
    CHECK (out.l[1023] == 0.0f);
    CHECK (peak (render (player, stopped (256)).l) == 0.0f);
}

TEST_CASE ("StemPlayer: a jump crossfades, keeping steady audio steady")
{
    StemPlayer player;
    player.prepare (sr);
    player.setStems (makeSet ({ flatClip (480000, 0.5f) }));
    render (player, playing (0, 1024));

    // Jump eight seconds ahead: the old position fades out as the new one fades in.
    const auto out = render (player, playing (384000, 1024, true));
    for (float s : out.l)
        CHECK_NEAR (s, 0.5, 0.01);
}

TEST_CASE ("StemPlayer: after a jump the new position is what plays")
{
    StemPlayer player;
    player.prepare (sr);
    player.setStems (makeSet ({ rampClip (32000) }));
    render (player, playing (0, 1024));

    const auto out = render (player, playing (20000, 1024, true));
    CHECK (frameOf (out.l[1000]) == 21000);
}

TEST_CASE ("StemPlayer: a tail shorter than its fade carries over to the next block")
{
    StemPlayer player;
    player.prepare (sr);
    player.setStems (makeSet ({ flatClip (48000, 0.5f) }));
    render (player, playing (0, 1024));

    // Stop, in tiny blocks: the fade must continue across them, not restart or vanish.
    std::vector<float> all;
    for (int i = 0; i < 20; ++i)
    {
        const auto out = render (player, stopped (16));
        all.insert (all.end(), out.l.begin(), out.l.end());
    }
    CHECK_NEAR (all[0], 0.5, 0.01);
    for (size_t i = 1; i < all.size(); ++i)
        CHECK (all[i] <= all[i - 1] + 1.0e-6f);
    CHECK (all.back() == 0.0f);
    CHECK (all[96] > 0.1f);
}

TEST_CASE ("StemPlayer: each stem has its own gain, and zero mutes it")
{
    StemPlayer player;
    player.setStemGain (0, 0.5f);
    player.setStemGain (1, 0.0f);
    player.prepare (sr);
    player.setStems (makeSet ({ flatClip (48000, 0.4f), flatClip (48000, 0.3f), flatClip (48000, 0.1f) }));

    CHECK_NEAR (player.stemGain (0), 0.5, 1e-6);
    CHECK_NEAR (player.stemGain (1), 0.0, 1e-6);
    CHECK_NEAR (player.stemGain (2), 1.0, 1e-6);
    CHECK (player.stemGain (99) == 0.0f);

    const auto out = render (player, playing (0, 1024));
    CHECK_NEAR (out.l[1000], 0.4 * 0.5 + 0.1, 1e-3);
}

TEST_CASE ("StemPlayer: a gain change glides to its target")
{
    StemPlayer player;
    player.prepare (sr);
    player.setStems (makeSet ({ flatClip (480000, 0.5f) }));
    render (player, playing (0, 1024));

    player.setStemGain (0, 0.0f);
    std::int64_t position = 1024;
    float last = 0.5f, biggestStep = 0.0f;
    for (int block = 0; block < 60; ++block)
    {
        const auto out = render (player, playing (position, 128));
        for (float s : out.l)
        {
            biggestStep = std::max (biggestStep, std::fabs (s - last));
            last = s;
        }
        position += 128;
    }
    CHECK (biggestStep < 0.005f);
    CHECK (last == 0.0f);
}

TEST_CASE ("StemPlayer: the backing level silences everything for live guitar mode")
{
    StemPlayer player;
    player.prepare (sr);
    player.setStems (makeSet ({ flatClip (480000, 0.5f) }));
    render (player, playing (0, 1024));
    CHECK_NEAR (player.getLevel(), 1.0, 1e-6);

    player.setLevel (0.0f);
    std::int64_t position = 1024;
    for (int block = 0; block < 60; ++block, position += 128)
        render (player, playing (position, 128));
    CHECK (peak (render (player, playing (position, 128)).l) == 0.0f);

    player.setLevel (1.0f);
    for (int block = 0; block < 60; ++block, position += 128)
        render (player, playing (position, 128));
    CHECK_NEAR (render (player, playing (position, 128)).l[100], 0.5, 1e-3);
}

TEST_CASE ("StemPlayer: missing stems and no stems at all are handled")
{
    StemPlayer player;
    player.prepare (sr);

    // No stems set.
    CHECK (peak (render (player, playing (0, 256)).l) == 0.0f);
    CHECK (player.stems() == nullptr);

    // A stem that failed to load sits between two that did.
    player.setStems (makeSet ({ flatClip (48000, 0.2f), nullptr, flatClip (48000, 0.1f) }));
    CHECK_NEAR (render (player, playing (0, 1024)).l[1000], 0.3, 1e-3);
    CHECK (player.stems() != nullptr);

    // Taking the stems away mid-song silences the backing.
    player.setStems (nullptr);
    CHECK (peak (render (player, playing (1024, 256)).l) == 0.0f);
}

TEST_CASE ("StemPlayer: more stems than it can hold are ignored rather than overrun")
{
    StemPlayer player;
    player.prepare (sr);
    std::vector<std::shared_ptr<const AudioClip>> clips;
    for (int i = 0; i < StemPlayer::maxStems + 5; ++i)
        clips.push_back (flatClip (4800, 0.01f));
    player.setStems (makeSet (std::move (clips)));

    const auto out = render (player, playing (0, 1024));
    CHECK_NEAR (out.l[1000], 0.01 * StemPlayer::maxStems, 1e-3);
    player.setStemGain (StemPlayer::maxStems + 2, 0.5f);
    player.setStemGain (-1, 0.5f);
}

TEST_CASE ("StemPlayer: playing before the audio starts or past its end is silent")
{
    StemPlayer player;
    player.prepare (sr);
    player.setStems (makeSet ({ flatClip (4800, 0.5f) }));

    // The count-in before beat 0.
    Transport::Span countIn = playing (0, 1024);
    countIn.startBeat = -1.0;
    CHECK (peak (render (player, countIn).l) == 0.0f);

    // Well past the end of a short clip.
    CHECK (peak (render (player, playing (96000, 1024, true)).l) == 0.0f);
}

// --- RtShared ---------------------------------------------------------------------

#include <atomic>
#include <thread>

TEST_CASE ("RtShared: the audio side sees the object, or nothing, never a released one")
{
    struct Probe
    {
        explicit Probe (std::atomic<int>& counter) : alive (counter) { ++alive; }
        ~Probe() { marker = 0; --alive; }
        std::atomic<int>& alive;
        int marker = 12345;
    };

    std::atomic<int> alive { 0 };
    RtShared<Probe> shared;

    {
        const RtShared<Probe>::Use use (shared);
        CHECK (! use);
        CHECK (use.get() == nullptr);
    }

    shared.set (std::make_shared<Probe> (alive));
    CHECK (alive == 1);
    CHECK (shared.get() != nullptr);

    std::atomic<bool> done { false };
    std::atomic<long> seen { 0 }, wrong { 0 };
    std::thread audio ([&]
    {
        while (! done)
        {
            const RtShared<Probe>::Use use (shared);
            if (use)
            {
                ++seen;
                if (use->marker != 12345 || (*use).marker != 12345)
                    ++wrong;
            }
        }
    });

    for (int i = 0; i < 20000; ++i)
        shared.set (std::make_shared<Probe> (alive));
    done = true;
    audio.join();

    CHECK (wrong == 0);
    CHECK (seen > 0);
    CHECK (alive == 1);      // every replaced object was released

    shared.set (nullptr);
    CHECK (alive == 0);
}

TEST_CASE ("RtShared: while the audio side holds the object a swap waits for it")
{
    RtShared<int> shared;
    shared.set (std::make_shared<int> (1));

    std::atomic<bool> swapped { false };
    std::thread control;
    {
        const RtShared<int>::Use use (shared);
        REQUIRE (use);
        control = std::thread ([&] { shared.set (std::make_shared<int> (2)); swapped = true; });
        std::this_thread::sleep_for (std::chrono::milliseconds (30));
        CHECK (! swapped);
        CHECK (*use == 1);
    }
    control.join();
    CHECK (swapped);
    CHECK (*shared.get() == 2);
}
