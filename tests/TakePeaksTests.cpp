#include "TestFramework.h"

#include <vector>

#include "guitarrero/TakePeaks.h"

using namespace guitarrero;

namespace
{
    constexpr int per = TakePeaks::framesPerPeak;
}

TEST_CASE ("TakePeaks: a clip's loudest samples are found, wherever they fall")
{
    AudioClip clip;
    clip.pcmFloat.assign ((size_t) (10 * per + 7), 0.01f);
    clip.pcmFloat[(size_t) (3 * per + 5)] = -0.8f;     // negative counts as loud
    clip.pcmFloat.back() = 0.4f;                        // in the last, short run

    const auto peaks = TakePeaks::of (clip);
    CHECK (peaks->numFrames() == 10 * per + 7);
    CHECK_NEAR (peaks->peakBetween (0, 3 * per), 0.01, 1e-6);
    CHECK_NEAR (peaks->peakBetween (3 * per, 4 * per), 0.8, 1e-6);
    CHECK_NEAR (peaks->peakBetween (0, 10 * per + 7), 0.8, 1e-6);
    CHECK_NEAR (peaks->peakBetween (10 * per, 10 * per + 7), 0.4, 1e-6);

    // Outside the take there is nothing; a stretch narrower than a run still reads its run.
    CHECK (peaks->peakBetween (-500, 0) == 0.0f);
    CHECK (peaks->peakBetween (20 * per, 30 * per) == 0.0f);
    CHECK_NEAR (peaks->peakBetween (3 * per + 100, 3 * per + 100), 0.8, 1e-6);

    // A clip that is not a mono float take has no waveform.
    AudioClip stereo;
    stereo.channels = 2;
    stereo.pcmFloat.assign (1000, 0.5f);
    CHECK (TakePeaks::of (stereo)->numFrames() == 0);
}

TEST_CASE ("TakePeaks: recording over a take shows the new playing, and the version moves on")
{
    TakePeaks peaks (8 * per);
    std::vector<float> loud ((size_t) (8 * per), 0.9f), quiet ((size_t) (8 * per), 0.1f);
    const auto before = peaks.version();
    peaks.wrote (0, loud.data(), 8 * per);
    CHECK (peaks.version() != before);
    CHECK_NEAR (peaks.peakBetween (0, 8 * per), 0.9, 1e-6);

    // Written over from the start of a run, the run is the new playing, even when the writing
    // stops partway (as it does at the end of every audio block); a run entered partway keeps the
    // louder of what it had and what came.
    peaks.wrote (2 * per + 10, quiet.data(), 3 * per);
    CHECK_NEAR (peaks.peakBetween (2 * per, 3 * per), 0.9, 1e-6);
    CHECK_NEAR (peaks.peakBetween (3 * per, 6 * per), 0.1, 1e-6);
    CHECK_NEAR (peaks.peakBetween (6 * per, 7 * per), 0.9, 1e-6);

    // Runs that start before the take or go past its end are cut to it.
    peaks.wrote (-per, quiet.data(), 2 * per);
    CHECK_NEAR (peaks.peakBetween (0, per), 0.1, 1e-6);
    peaks.wrote (7 * per, quiet.data(), 4 * per);
    CHECK_NEAR (peaks.peakBetween (7 * per, 8 * per), 0.1, 1e-6);
}
