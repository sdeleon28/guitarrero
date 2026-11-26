#include "TestFramework.h"
#include "TestHelpers.h"

#include <map>
#include <memory>

#include "guitarrero/Bounce.h"

using namespace guitarrero;
using namespace helpers;

namespace
{
    constexpr double sr = 48000.0;
    constexpr int beat = 24000;   // samples per beat at 120 bpm

    /// "clean" is a clean amp with its delay off; "echo" the same with the delay on.
    const std::map<std::string, Tone>& library()
    {
        static const std::map<std::string, Tone> tones = []
        {
            std::map<std::string, Tone> t;
            Tone clean = defaultTone ("clean-glass");
            clean.set ("gate.on", 0.0f);
            clean.chain.push_back (makeBlock (*findBlockType ("delay"), clean));
            clean.set ("delay.on", 0.0f);
            t["clean"] = clean;

            Tone echo = clean;
            echo.set ("delay.on", 1.0f);
            echo.set ("delay.feedback", 0.5f);
            t["echo"] = echo;
            return t;
        }();
        return tones;
    }

    const Tone* findTone (const std::string& id)
    {
        const auto it = library().find (id);
        return it != library().end() ? &it->second : nullptr;
    }

    /// Eight beats at 120 bpm: four seconds.
    std::shared_ptr<const PreparedSong> songWith (const char* toneId, SongUserData data = {})
    {
        Song song;
        song.id = "bounce";
        song.title = "Bounce";
        song.bpm = 120.0;
        song.lengthBeats = 8.0;
        song.sections.push_back ({ "All", 0.0, 0x808080 });
        data.slots.push_back ({ toneId, 1.0f });
        return prepareSong (song, data, findTone, freshChains (resources(), sr));
    }

    /// The guitar plays a note on beat 0 and on beat 4, and nothing else.
    std::shared_ptr<AudioClip> twoNotes()
    {
        auto take = std::make_shared<AudioClip>();
        take->sampleRate = sr;
        take->pcmFloat.assign ((size_t) (8 * beat), 0.0f);
        const auto note = pluck (110.0, sr, beat / 2, 0.3f);
        std::copy (note.begin(), note.end(), take->pcmFloat.begin());
        std::copy (note.begin(), note.end(), take->pcmFloat.begin() + 4 * beat);
        return take;
    }

    /// A stem that holds one level throughout.
    std::shared_ptr<const StemSet> flatBacking (float value)
    {
        auto clip = std::make_shared<AudioClip>();
        clip->sampleRate = sr;
        clip->pcm16.assign ((size_t) (8 * beat), (std::int16_t) std::lround (value * 32768.0f));
        auto set = std::make_shared<StemSet>();
        set->clips = { clip };
        set->bpm = 120.0;
        return set;
    }

    double db (double linear) { return 20.0 * std::log10 (linear + 1.0e-12); }
}

TEST_CASE ("Bounce: the full mix has the take through its tone over the backing, the guitar alone has no backing")
{
    BounceSource full;
    full.song = songWith ("clean");
    full.take = twoNotes();
    full.stems = flatBacking (0.2f);
    const auto mix = bounceSong (full, sr);

    BounceSource alone = full;
    alone.song = songWith ("clean");
    alone.stems = nullptr;
    const auto guitar = bounceSong (alone, sr);

    // Each note is heard; between them the backing alone is.
    REQUIRE ((int) mix.left.size() >= 8 * beat);
    REQUIRE ((int) guitar.left.size() >= 8 * beat);
    CHECK (db (rms (guitar.left.data() + 2400, beat / 4)) > -40.0);
    CHECK (db (rms (guitar.left.data() + 4 * beat + 2400, beat / 4)) > -40.0);
    CHECK (db (peak (guitar.left.data() + 2 * beat, beat)) < -60.0);
    CHECK_NEAR (mix.left[(size_t) (2 * beat + 100)], 0.2, 0.002);
    CHECK_NEAR (mix.right[(size_t) (3 * beat)], 0.2, 0.002);
    CHECK (allFinite (mix.left));
    CHECK (allFinite (guitar.right));
}

TEST_CASE ("Bounce: the backing is mixed as its faders have it")
{
    BounceSource source;
    source.song = songWith ("clean");
    source.stems = flatBacking (0.2f);
    source.backingLevel = 0.5f;
    CHECK_NEAR (bounceSong (source, sr).left[(size_t) (2 * beat)], 0.1, 0.002);

    source.song = songWith ("clean");
    source.stemGains = { 0.0f };
    CHECK (db (peak (bounceSong (source, sr).left)) < -80.0);
}

TEST_CASE ("Bounce: the tones ring out past the end of the song, and the silence after them is left out")
{
    // A dry tone has nothing to ring: the bounce is as long as the song.
    BounceSource dry;
    dry.song = songWith ("clean");
    dry.take = twoNotes();
    CHECK ((int) bounceSong (dry, sr).left.size() == 8 * beat);

    // A last note right at the end, through a delay, carries on after it.
    BounceSource wet;
    wet.song = songWith ("echo");
    wet.take = twoNotes();
    const auto note = pluck (110.0, sr, beat / 2, 0.3f);
    std::copy (note.begin(), note.end(), wet.take->pcmFloat.end() - beat / 2);
    const auto bounced = bounceSong (wet, sr, 8.0);
    CHECK ((int) bounced.left.size() > 8 * beat + beat / 2);
    CHECK ((int) bounced.left.size() < 8 * beat + (int) (8.0 * sr));
    CHECK (db (rms (bounced.left.data() + 8 * beat, beat / 4)) > -60.0);
}

TEST_CASE ("Bounce: the guitar's volume is followed across the song")
{
    // Full on the first note, faded out before the second.
    SongUserData data;
    data.volume = { { 0.0, fullVolume }, { 3.0, fullVolume }, { 3.5, 0.0f } };
    BounceSource source;
    source.song = songWith ("clean", data);
    source.take = twoNotes();
    const auto bounced = bounceSong (source, sr);
    CHECK (db (rms (bounced.left.data() + 2400, beat / 4)) > -40.0);
    CHECK (db (peak (bounced.left.data() + 4 * beat + 2400, beat / 4)) < -60.0);
}

TEST_CASE ("Bounce: it can be stopped part way")
{
    BounceSource source;
    source.song = songWith ("clean");
    source.take = twoNotes();
    float reached = 0.0f;
    const auto bounced = bounceSong (source, sr, 8.0, [&reached] (float done) { reached = done; return done < 0.5f; });
    CHECK (bounced.cancelled);
    CHECK (bounced.left.empty());
    CHECK (reached >= 0.5f);
    CHECK (reached < 0.6f);
}
