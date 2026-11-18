#include "TestFramework.h"

#include <cmath>
#include <vector>

#include "guitarrero/ProgramChange.h"

using namespace guitarrero;

namespace
{
    constexpr double sr = 48000.0;

    void addClick (std::vector<float>& out, double atSample, float level = 0.5f)
    {
        const int start = (int) std::lround (atSample);
        for (int i = std::max (0, start); i < start + 48 && i < (int) out.size(); ++i)
            out[(size_t) i] += (i - start) % 2 == 0 ? level : -level;
    }

    /// Silence with a click every beat, the first one at a given sample.
    std::vector<float> clicks (double seconds, double firstSample, double bpm, int howMany = 1000, float level = 0.5f)
    {
        std::vector<float> out ((size_t) (seconds * sr), 0.0f);
        const double beat = 60.0 * sr / bpm;
        for (int k = 0; k < howMany && firstSample + k * beat < (double) out.size(); ++k)
            addClick (out, firstSample + k * beat, level);
        return out;
    }

    void feed (ClickLatencyMeter& meter, const std::vector<float>& input, int blockSize = 128)
    {
        for (int pos = 0; pos < (int) input.size(); pos += blockSize)
            meter.process (input.data() + pos, std::min (blockSize, (int) input.size() - pos));
    }

    void feedSilence (ClickLatencyMeter& meter, double seconds)
    {
        feed (meter, std::vector<float> ((size_t) (seconds * sr), 0.0f));
    }

    /// Feeds a signal with the program change arriving at a given sample of it. The
    /// meter times a program change from the block after it, so the blocks are cut there.
    void feedWithProgramChangeAt (ClickLatencyMeter& meter, const std::vector<float>& input, int armSample, int blockSize = 128)
    {
        feed (meter, std::vector<float> (input.begin(), input.begin() + armSample), blockSize);
        meter.arm();
        feed (meter, std::vector<float> (input.begin() + armSample, input.end()), blockSize);
    }

    int samples (double ms) { return (int) std::lround (ms * sr / 1000.0); }
}

TEST_CASE ("ProgramChange: without programs of their own, songs answer to their position")
{
    const std::vector<int> setlist = { 0, 0, 0, 0 };
    CHECK (songForProgram (setlist, 1) == 0);
    CHECK (songForProgram (setlist, 2) == 1);
    CHECK (songForProgram (setlist, 4) == 3);
    CHECK (songForProgram (setlist, 5) == -1);
}

TEST_CASE ("ProgramChange: program 0 and out of range programs launch nothing")
{
    const std::vector<int> setlist = { 0, 0 };
    CHECK (songForProgram (setlist, 0) == -1);
    CHECK (songForProgram (setlist, -3) == -1);
    CHECK (songForProgram (setlist, 128) == -1);
    CHECK (songForProgram ({}, 1) == -1);
}

TEST_CASE ("ProgramChange: a song's own program wins over position")
{
    // Song 0 answers to 10, song 1 to its position (2), song 2 to 1, song 3 to its position (4).
    const std::vector<int> setlist = { 10, 0, 1, 0 };
    CHECK (songForProgram (setlist, 10) == 0);
    CHECK (songForProgram (setlist, 2) == 1);
    CHECK (songForProgram (setlist, 1) == 2);     // song 2 claimed program 1, though song 0 sits in position 1
    CHECK (songForProgram (setlist, 4) == 3);
    CHECK (songForProgram (setlist, 3) == -1);    // position 3 has its own program, so it does not answer to 3
}

TEST_CASE ("ProgramChange: when two songs share a program the earlier one is launched")
{
    CHECK (songForProgram ({ 0, 7, 7 }, 7) == 1);
}

TEST_CASE ("ProgramChange: the channel filter accepts everything when empty")
{
    for (int channel = 1; channel <= 16; ++channel)
        CHECK (listensToChannel (0, channel));
    CHECK (! listensToChannel (0, 0));
    CHECK (! listensToChannel (0, 17));

    const std::uint32_t channels3and16 = (1u << 2) | (1u << 15);
    CHECK (listensToChannel (channels3and16, 3));
    CHECK (listensToChannel (channels3and16, 16));
    CHECK (! listensToChannel (channels3and16, 1));
    CHECK (! listensToChannel (channels3and16, 4));

    // Bits beyond the sixteen channels mean nothing.
    CHECK (listensToChannel (1u << 20, 5));
}

TEST_CASE ("ClickLatency: a program change sent with the first click is found late by its latency")
{
    ClickLatencyMeter meter;
    meter.prepare (sr);
    CHECK (meter.measurementCount() == 0);
    CHECK (! meter.last().valid);
    CHECK (! meter.isWaiting());

    // The click starts one second in, at 158 bpm; the program change sent with it takes 163 ms to arrive.
    // By then the first click has gone by, and the next one is a beat less 163 ms away.
    const int firstClick = 48000;
    feedWithProgramChangeAt (meter, clicks (8.0, firstClick, 158.0), firstClick + samples (163.0));

    CHECK (! meter.isWaiting());
    CHECK (meter.measurementCount() == 1);
    const auto m = meter.last();
    CHECK (m.valid);
    CHECK_NEAR (m.lateMs, 163.0, 0.1);
    CHECK_NEAR (m.bpm, 158.0, 0.05);
    CHECK (m.clicks >= ClickLatencyMeter::clicksWanted);
}

TEST_CASE ("ClickLatency: a count-in that leaves beats out reads the same as a plain click")
{
    // Two bars of count-in at 140 bpm, the first counting only 1 and 3, then the song's click: 1, 3, 1, 2, 3, 4, 1, 2...
    const double beat = 60.0 * sr / 140.0;
    const auto countIn = [beat] (int howMany)
    {
        std::vector<float> out ((size_t) (10.0 * sr), 0.0f);
        const int beats[] = { 0, 2, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
        for (int i = 0; i < howMany; ++i)
            addClick (out, 48000.0 + beats[i] * beat);
        return out;
    };

    // Sent with the first click of the count-in.
    ClickLatencyMeter atCountIn;
    atCountIn.prepare (sr);
    feedWithProgramChangeAt (atCountIn, countIn (14), 48000 + samples (163.0));
    CHECK (atCountIn.last().valid);
    CHECK_NEAR (atCountIn.last().lateMs, 163.0, 0.1);
    CHECK_NEAR (atCountIn.last().bpm, 140.0, 0.05);

    // Sent with the first beat of the song, after the count-in.
    ClickLatencyMeter atSong;
    atSong.prepare (sr);
    feedWithProgramChangeAt (atSong, countIn (14), 48000 + (int) std::lround (8.0 * beat) + samples (163.0));
    CHECK_NEAR (atSong.last().lateMs, 163.0, 0.1);
    CHECK_NEAR (atSong.last().bpm, 140.0, 0.05);

    // Sent on the silent second beat of the count-in: the grid still has a line there.
    ClickLatencyMeter onSilentBeat;
    onSilentBeat.prepare (sr);
    feedWithProgramChangeAt (onSilentBeat, countIn (14), 48000 + (int) std::lround (beat) + samples (163.0));
    CHECK_NEAR (onSilentBeat.last().lateMs, 163.0, 0.1);

    // The click stops after 1, 3, 1, 2, 3: whichever grid those are put on, the answer is the same.
    ClickLatencyMeter cutShort;
    cutShort.prepare (sr);
    feedWithProgramChangeAt (cutShort, countIn (5), 48000 + samples (163.0));
    CHECK (cutShort.last().valid);
    CHECK_NEAR (cutShort.last().lateMs, 163.0, 0.1);
}

TEST_CASE ("ClickLatency: the answer is the smallest shift, whole beats do not count")
{
    // At 120 bpm a beat is 500 ms. A program change 163 ms after any click reads 163 ms late.
    for (int beatsAfter : { 0, 1, 3 })
    {
        ClickLatencyMeter meter;
        meter.prepare (sr);
        feedWithProgramChangeAt (meter, clicks (10.0, 48000, 120.0), 48000 + beatsAfter * 24000 + samples (163.0));
        CHECK_NEAR (meter.last().lateMs, 163.0, 0.1);
    }

    // One that comes well before the click starts is timed against the grid carried back to it.
    ClickLatencyMeter before;
    before.prepare (sr);
    feedWithProgramChangeAt (before, clicks (10.0, 144000, 120.0), 144000 - samples (2400.0));
    CHECK (before.last().valid);
    CHECK_NEAR (before.last().lateMs, 100.0, 0.1);
}

TEST_CASE ("ClickLatency: a program change that comes in just before a click is a little early")
{
    for (double earlyMs : { 3.0, 40.0, 120.0 })
    {
        ClickLatencyMeter meter;
        meter.prepare (sr);
        const int arm = 24000;
        feedWithProgramChangeAt (meter, clicks (10.0, arm + samples (earlyMs), 120.0), arm);

        const auto m = meter.last();
        CHECK (m.valid);
        CHECK_NEAR (m.lateMs, -earlyMs, 0.1);
        CHECK_NEAR (m.bpm, 120.0, 0.05);
    }

    // The same with the click already running.
    ClickLatencyMeter running;
    running.prepare (sr);
    feedWithProgramChangeAt (running, clicks (10.0, 1000.0, 120.0), 1000 + 6 * 24000 - samples (10.0));
    CHECK_NEAR (running.last().lateMs, -10.0, 0.1);
}

TEST_CASE ("ClickLatency: a program change that lands on a click is neither late nor early")
{
    ClickLatencyMeter meter;
    meter.prepare (sr);
    feedWithProgramChangeAt (meter, clicks (6.0, 48000, 140.0), 48000);
    CHECK (meter.last().valid);
    CHECK_NEAR (meter.last().lateMs, 0.0, 0.1);
}

TEST_CASE ("ClickLatency: up to three quarters of a beat is late, the last quarter is early")
{
    // At 200 bpm a beat is 300 ms.
    ClickLatencyMeter late;
    late.prepare (sr);
    feedWithProgramChangeAt (late, clicks (6.0, 48000, 200.0), 48000 + samples (200.0));
    CHECK_NEAR (late.last().lateMs, 200.0, 0.1);

    ClickLatencyMeter early;
    early.prepare (sr);
    feedWithProgramChangeAt (early, clicks (6.0, 48000, 200.0), 48000 + samples (250.0));
    CHECK_NEAR (early.last().lateMs, -50.0, 0.1);
}

TEST_CASE ("ClickLatency: clicks that wander are averaged out by the grid")
{
    ClickLatencyMeter meter;
    meter.prepare (sr);

    // Every click up to 2 ms off the beat, the first one 2 ms late. Timed against that
    // click alone the answer would be 2 ms out; against the grid it is well within 1 ms.
    const double beat = 60.0 * sr / 150.0;
    const double offMs[] = { 2.0, -1.5, 0.5, -2.0, 1.0, -0.5, 1.5, -1.0, 0.0, 0.5, -0.5, 0.0 };
    std::vector<float> input ((size_t) (8.0 * sr), 0.0f);
    for (int k = 0; k < 12; ++k)
        addClick (input, 48000.0 + k * beat + offMs[k] * sr / 1000.0);

    feedWithProgramChangeAt (meter, input, 48000 + samples (163.0));
    CHECK_NEAR (meter.last().lateMs, 163.0, 1.0);
    CHECK_NEAR (meter.last().bpm, 150.0, 0.5);
}

TEST_CASE ("ClickLatency: a click that was not heard does not upset the grid")
{
    ClickLatencyMeter meter;
    meter.prepare (sr);

    const double beat = 60.0 * sr / 120.0;
    std::vector<float> input ((size_t) (8.0 * sr), 0.0f);
    for (int k = 0; k < 12; ++k)
        if (k != 3)
            addClick (input, 48000.0 + k * beat);

    feedWithProgramChangeAt (meter, input, 48000 + samples (163.0));
    CHECK_NEAR (meter.last().lateMs, 163.0, 0.1);
    CHECK_NEAR (meter.last().bpm, 120.0, 0.05);
}

TEST_CASE ("ClickLatency: a stray noise among the clicks does not upset the grid")
{
    // A thump between two clicks, a fifth of a beat after one: every click also sits on a grid
    // five times as fine, which would put the lateness at 63 ms.
    for (double strayAtBeat : { 2.2, 0.2 })
    {
        ClickLatencyMeter meter;
        meter.prepare (sr);
        auto input = clicks (8.0, 48000, 120.0);
        addClick (input, 48000.0 + strayAtBeat * 24000.0);

        feedWithProgramChangeAt (meter, input, 48000 + samples (163.0));
        CHECK (meter.last().valid);
        CHECK_NEAR (meter.last().lateMs, 163.0, 0.1);
        CHECK_NEAR (meter.last().bpm, 120.0, 0.05);
    }

    // And one just before the click starts, which is the first thing heard.
    ClickLatencyMeter meter;
    meter.prepare (sr);
    auto input = clicks (8.0, 48000, 120.0);
    addClick (input, 48000.0 - 7000.0);
    feedWithProgramChangeAt (meter, input, 48000 + samples (163.0));
    CHECK_NEAR (meter.last().lateMs, 163.0, 0.1);
    CHECK_NEAR (meter.last().bpm, 120.0, 0.05);
}

TEST_CASE ("ClickLatency: the result does not depend on the block size, tempo or sample rate")
{
    for (int blockSize : { 1, 64, 100, 512, 4096 })
    {
        ClickLatencyMeter meter;
        meter.prepare (sr);
        feedWithProgramChangeAt (meter, clicks (8.0, 40000, 133.0), 40000 + 7777, blockSize);
        CHECK (meter.measurementCount() == 1);
        CHECK_NEAR (meter.last().lateMs, 1000.0 * 7777.0 / sr, 0.1);
        CHECK_NEAR (meter.last().bpm, 133.0, 0.05);
    }

    // The same 163 ms at 44.1 kHz and 72 bpm.
    ClickLatencyMeter meter;
    meter.prepare (44100.0);
    std::vector<float> input ((size_t) (12.0 * 44100.0), 0.0f);
    for (int k = 0; k < 12; ++k)
        addClick (input, 44100.0 + k * 60.0 * 44100.0 / 72.0);
    feedWithProgramChangeAt (meter, input, 44100 + (int) std::lround (0.163 * 44100.0));
    CHECK_NEAR (meter.last().lateMs, 163.0, 0.1);
    CHECK_NEAR (meter.last().bpm, 72.0, 0.05);
}

TEST_CASE ("ClickLatency: counts clicks while it gathers them, and finishes early when the click stops")
{
    ClickLatencyMeter meter;
    meter.prepare (sr);
    feedSilence (meter, 0.5);
    meter.arm();

    // Four clicks at 120 bpm, then nothing.
    const auto input = clicks (6.0, 4800.0, 120.0, 4);
    feed (meter, std::vector<float> (input.begin(), input.begin() + 60000));
    CHECK (meter.isWaiting());
    CHECK (meter.clicksSoFar() == 3);
    CHECK (meter.measurementCount() == 0);

    feed (meter, std::vector<float> (input.begin() + 60000, input.end()));
    CHECK (! meter.isWaiting());
    CHECK (meter.measurementCount() == 1);
    CHECK (meter.last().clicks == 4);
    CHECK_NEAR (meter.last().lateMs, -100.0, 0.1);
}

TEST_CASE ("ClickLatency: without enough clicks there is no measurement")
{
    ClickLatencyMeter meter;
    meter.prepare (sr);
    meter.setTimeout (3.0);

    // Nothing at all.
    meter.arm();
    feedSilence (meter, 2.0);
    CHECK (meter.isWaiting());
    feedSilence (meter, 1.5);
    CHECK (! meter.isWaiting());
    CHECK (meter.attemptCount() == 1);
    CHECK (meter.measurementCount() == 0);
    CHECK (! meter.last().valid);

    // Two clicks are not a tempo.
    meter.arm();
    feed (meter, clicks (4.0, 4800.0, 120.0, 2));
    CHECK (! meter.isWaiting());
    CHECK (meter.attemptCount() == 2);
    CHECK (meter.measurementCount() == 0);

    // Nor are noises that keep no time.
    meter.arm();
    std::vector<float> noises ((size_t) (6.0 * sr), 0.0f);
    for (double at : { 0.3, 0.71, 1.9, 2.37, 3.6 })
        addClick (noises, at * sr);
    feed (meter, noises);
    CHECK (meter.attemptCount() == 3);
    CHECK (meter.measurementCount() == 0);
    CHECK (! meter.last().valid);

    // Clicks with no program change being timed are only listened to.
    feedSilence (meter, 3.0);
    feed (meter, clicks (4.0, 4800.0, 120.0));
    CHECK (meter.attemptCount() == 3);
    CHECK (meter.measurementCount() == 0);
}

TEST_CASE ("ClickLatency: hum and hiss below the threshold do not count as clicks")
{
    ClickLatencyMeter meter;
    meter.prepare (sr);

    // A steady hum at -46 dBFS with the click on top, starting one second in.
    auto input = clicks (8.0, 48000.0, 120.0);
    for (size_t i = 0; i < input.size(); ++i)
        input[i] += 0.005f * (float) std::sin (2.0 * 3.14159265358979323846 * 50.0 * (double) i / sr);

    feedWithProgramChangeAt (meter, input, 48000 + samples (163.0));
    CHECK (meter.measurementCount() == 1);
    CHECK_NEAR (meter.last().lateMs, 163.0, 0.2);
    CHECK_NEAR (meter.last().bpm, 120.0, 0.05);
}

TEST_CASE ("ClickLatency: loud hum raises the bar, and the threshold can be set")
{
    ClickLatencyMeter meter;
    meter.prepare (sr);
    meter.setTimeout (2.0);

    // Hum well above the default threshold: once the meter has heard it for a
    // while it is treated as the floor, so it takes a real click to trigger.
    std::vector<float> hum (96000);
    for (size_t i = 0; i < hum.size(); ++i)
        hum[i] = 0.05f * (float) std::sin (2.0 * 3.14159265358979323846 * 50.0 * (double) i / sr);
    feed (meter, hum);
    meter.arm();
    feed (meter, hum);
    feed (meter, hum);
    CHECK (! meter.isWaiting());
    CHECK (meter.measurementCount() == 0);

    // A quiet click is found once the threshold is lowered to suit it.
    ClickLatencyMeter deaf;
    deaf.prepare (sr);
    deaf.setTimeout (5.0);
    deaf.arm();
    feed (deaf, clicks (6.0, 2400.0, 120.0, 1000, 0.005f));
    CHECK (deaf.measurementCount() == 0);

    ClickLatencyMeter sensitive;
    sensitive.prepare (sr);
    sensitive.setThreshold (0.002f);
    sensitive.arm();
    feed (sensitive, clicks (6.0, 2400.0, 120.0, 1000, 0.005f));
    CHECK (sensitive.measurementCount() == 1);
    CHECK_NEAR (sensitive.last().lateMs, -50.0, 0.1);
}

TEST_CASE ("ClickLatency: each program change gives a fresh measurement")
{
    ClickLatencyMeter meter;
    meter.prepare (sr);

    feedWithProgramChangeAt (meter, clicks (8.0, 48000, 120.0, 10), 48000 + samples (100.0));
    CHECK (meter.measurementCount() == 1);
    CHECK_NEAR (meter.last().lateMs, 100.0, 0.1);

    // The click stops, and starts again at another tempo with the next program change.
    feedSilence (meter, 3.0);
    feedWithProgramChangeAt (meter, clicks (8.0, 48000, 90.0, 10), 48000 + samples (200.0));
    CHECK (meter.measurementCount() == 2);
    CHECK_NEAR (meter.last().lateMs, 200.0, 0.1);
    CHECK_NEAR (meter.last().bpm, 90.0, 0.05);

    meter.prepare (sr);
    CHECK (meter.measurementCount() == 0);
    CHECK (meter.attemptCount() == 0);
    CHECK (! meter.last().valid);
}
