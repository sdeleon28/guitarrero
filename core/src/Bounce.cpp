#include "guitarrero/Bounce.h"

#include <algorithm>
#include <cmath>

namespace guitarrero
{

namespace
{
    constexpr int blockSize = 512;
    constexpr double prerollSeconds = 0.5;     // the tones settle and the kill switch opens before the song starts
    constexpr float silence = 1.0e-4f;         // -80 dB: where the tail is taken to have died away
    constexpr double endFadeSeconds = 0.01;
}

Bounced bounceSong (const BounceSource& source, double sampleRate, double tailSeconds, const std::function<bool (float)>& progress)
{
    Bounced out;
    out.sampleRate = sampleRate;
    if (source.song == nullptr || sampleRate <= 0.0 || source.song->bpm <= 0.0)
        return out;

    // The song runs on past its end for the tail, its tones held as they are at the end.
    const double beatsPerSecond = source.song->bpm / 60.0;
    tailSeconds = std::max (0.0, tailSeconds);
    auto song = std::make_shared<PreparedSong> (*source.song);
    song->lengthBeats += tailSeconds * beatsPerSecond;

    const auto songSamples = (std::int64_t) std::llround (source.song->lengthBeats / beatsPerSecond * sampleRate);
    const auto totalSamples = songSamples + (std::int64_t) std::llround (tailSeconds * sampleRate);

    // The levels go in before preparing, which starts every fader where it is instead of gliding there.
    auto session = std::make_unique<Session>();
    session->rack().setLevel (source.guitarLevel);
    session->stems().setLevel (source.backingLevel);
    for (int i = 0; i < StemPlayer::maxStems; ++i)
        session->stems().setStemGain (i, i < (int) source.stemGains.size() ? source.stemGains[(size_t) i] : 1.0f);
    session->prepare (sampleRate, blockSize);
    session->loadSong (song);
    session->setGuitarSource (Session::GuitarSource::take);
    session->setTake (source.take);
    session->stems().setStems (source.stems);

    std::vector<float> input ((size_t) blockSize, 0.0f), scratchLeft ((size_t) blockSize), scratchRight ((size_t) blockSize);
    for (std::int64_t done = 0, preroll = (std::int64_t) (prerollSeconds * sampleRate); done < preroll; done += blockSize)
        session->process (input.data(), scratchLeft.data(), scratchRight.data(), blockSize);

    out.left.assign ((size_t) totalSamples, 0.0f);
    out.right.assign ((size_t) totalSamples, 0.0f);
    session->transport().play (0.0);

    int reported = -1;
    for (std::int64_t pos = 0; pos < totalSamples; pos += blockSize)
    {
        const int n = (int) std::min<std::int64_t> (blockSize, totalSamples - pos);
        session->process (input.data(), out.left.data() + pos, out.right.data() + pos, n);

        const int percent = (int) (100 * (pos + n) / std::max<std::int64_t> (1, totalSamples));
        if (progress != nullptr && percent != reported)
        {
            reported = percent;
            if (! progress ((float) percent / 100.0f))
            {
                out.cancelled = true;
                out.left.clear();
                out.right.clear();
                return out;
            }
        }
    }

    // What is left of the tail once it has died away is silence, and goes.
    auto end = songSamples;
    for (auto i = totalSamples; i-- > songSamples;)
        if (std::fabs (out.left[(size_t) i]) > silence || std::fabs (out.right[(size_t) i]) > silence)
        {
            end = i + 1;
            break;
        }
    out.left.resize ((size_t) end);
    out.right.resize ((size_t) end);

    // A tail cut off while still ringing ends without a click.
    const auto fade = std::min<std::int64_t> (end - songSamples, (std::int64_t) (endFadeSeconds * sampleRate));
    for (std::int64_t i = 0; i < fade; ++i)
    {
        const float gain = (float) i / (float) fade;
        out.left[(size_t) (end - 1 - i)] *= gain;
        out.right[(size_t) (end - 1 - i)] *= gain;
    }
    return out;
}

} // namespace guitarrero
