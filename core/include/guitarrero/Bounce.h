#pragma once

#include <functional>
#include <memory>
#include <vector>

#include "Session.h"

namespace guitarrero
{

/// What a bounce plays: a song, its reference take through its tones, and the
/// backing under them when there is any.
struct BounceSource
{
    /// With chains of its own, built at the bounce's sample rate: they are run here,
    /// so they must not be the ones the live session is playing.
    std::shared_ptr<const PreparedSong> song;
    std::shared_ptr<AudioClip> take;            // the dry guitar; null for none
    std::shared_ptr<const StemSet> stems;       // null to leave the backing out
    std::vector<float> stemGains;               // per stem, 0 for one muted; missing ones play at unity
    float guitarLevel = 1.0f, backingLevel = 1.0f;
};

/// A bounced song, stereo.
struct Bounced
{
    double sampleRate = 48000.0;
    std::vector<float> left, right;
    bool cancelled = false;
};

/// Plays a song from its start to its end offline, as Playback does: the take
/// through the song's tones, following its switches, automation and guitar
/// volume, over the backing. After the end the tones ring out, for up to
/// tailSeconds, and the silence after them is left out. progress hears how
/// far along it is (0..1) and stops the bounce by returning false.
Bounced bounceSong (const BounceSource& source, double sampleRate, double tailSeconds = 8.0,
                    const std::function<bool (float)>& progress = {});

} // namespace guitarrero
