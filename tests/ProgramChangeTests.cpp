#include "TestFramework.h"

#include <vector>

#include "divague/ProgramChange.h"

using namespace divague;

namespace
{
    constexpr double sr = 48000.0;

    /// Silence with a short click starting at a given sample.
    std::vector<float> clickAt (int numSamples, int clickSample, float level = 0.5f)
    {
        std::vector<float> out ((size_t) numSamples, 0.0f);
        for (int i = clickSample; i < clickSample + 48 && i < numSamples; ++i)
            if (i >= 0)
                out[(size_t) i] = (i - clickSample) % 2 == 0 ? level : -level;
        return out;
    }

    void feed (ClickLatencyMeter& meter, const std::vector<float>& input, int blockSize = 128)
    {
        for (int pos = 0; pos < (int) input.size(); pos += blockSize)
            meter.process (input.data() + pos, std::min (blockSize, (int) input.size() - pos));
    }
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

TEST_CASE ("ClickLatency: measures from the program change to the first click")
{
    ClickLatencyMeter meter;
    meter.prepare (sr);
    CHECK (meter.measurementCount() == 0);
    CHECK (meter.lastMilliseconds() < 0.0);
    CHECK (! meter.isWaiting());

    meter.arm();
    feed (meter, clickAt (48000, 12000));     // a quarter of a second after the program change
    CHECK (meter.measurementCount() == 1);
    CHECK_NEAR (meter.lastMilliseconds(), 250.0, 0.05);
    CHECK (! meter.isWaiting());
}

TEST_CASE ("ClickLatency: the result does not depend on the block size")
{
    for (int blockSize : { 1, 64, 100, 512, 4096 })
    {
        ClickLatencyMeter meter;
        meter.prepare (sr);
        meter.arm();
        feed (meter, clickAt (24000, 7777), blockSize);
        CHECK (meter.measurementCount() == 1);
        CHECK_NEAR (meter.lastMilliseconds(), 1000.0 * 7777.0 / sr, 0.05);
    }
}

TEST_CASE ("ClickLatency: clicks are ignored unless a program change is being timed")
{
    ClickLatencyMeter meter;
    meter.prepare (sr);
    feed (meter, clickAt (24000, 1000));
    CHECK (meter.measurementCount() == 0);

    // Only the first click after the program change counts; later ones are the song going on.
    meter.arm();
    auto input = clickAt (48000, 4800);
    const auto later = clickAt (48000, 28800);
    for (size_t i = 0; i < input.size(); ++i)
        input[i] += later[i];
    feed (meter, input);
    CHECK (meter.measurementCount() == 1);
    CHECK_NEAR (meter.lastMilliseconds(), 100.0, 0.05);
}

TEST_CASE ("ClickLatency: waits until the click comes, and gives up after the timeout")
{
    ClickLatencyMeter meter;
    meter.prepare (sr);
    meter.setTimeout (1.0);
    meter.arm();

    feed (meter, std::vector<float> (24000, 0.0f));
    CHECK (meter.isWaiting());
    CHECK (meter.measurementCount() == 0);

    feed (meter, std::vector<float> (48000, 0.0f));
    CHECK (! meter.isWaiting());
    CHECK (meter.measurementCount() == 0);

    // A click after giving up is not a measurement.
    feed (meter, clickAt (4800, 100));
    CHECK (meter.measurementCount() == 0);
}

TEST_CASE ("ClickLatency: hum and hiss below the threshold do not count as a click")
{
    ClickLatencyMeter meter;
    meter.prepare (sr);

    // A steady hum at -46 dBFS with a click on top one second in.
    std::vector<float> input (96000);
    for (size_t i = 0; i < input.size(); ++i)
        input[i] = 0.005f * (float) std::sin (2.0 * 3.14159265358979323846 * 50.0 * (double) i / sr);
    const auto click = clickAt (96000, 48000);
    for (size_t i = 0; i < input.size(); ++i)
        input[i] += click[i];

    meter.arm();
    feed (meter, input);
    CHECK (meter.measurementCount() == 1);
    CHECK_NEAR (meter.lastMilliseconds(), 1000.0, 0.1);
}

TEST_CASE ("ClickLatency: loud hum raises the bar, and the threshold can be set")
{
    ClickLatencyMeter meter;
    meter.prepare (sr);

    // Hum well above the default threshold: once the meter has heard it for a
    // while it is treated as the floor, so it takes a real click to trigger.
    std::vector<float> hum (96000);
    for (size_t i = 0; i < hum.size(); ++i)
        hum[i] = 0.05f * (float) std::sin (2.0 * 3.14159265358979323846 * 50.0 * (double) i / sr);
    feed (meter, hum);
    meter.arm();
    feed (meter, hum);
    CHECK (meter.measurementCount() == 0);

    // A quiet click is found once the threshold is lowered to suit it.
    ClickLatencyMeter sensitive;
    sensitive.prepare (sr);
    sensitive.arm();
    feed (sensitive, clickAt (24000, 2400, 0.005f));
    CHECK (sensitive.measurementCount() == 0);

    sensitive.setTimeout (60.0);
    sensitive.setThreshold (0.002f);
    feed (sensitive, clickAt (24000, 2400, 0.005f));
    CHECK (sensitive.measurementCount() == 1);
}

TEST_CASE ("ClickLatency: each program change gives a fresh measurement")
{
    ClickLatencyMeter meter;
    meter.prepare (sr);

    meter.arm();
    feed (meter, clickAt (24000, 4800));
    CHECK_NEAR (meter.lastMilliseconds(), 100.0, 0.05);

    feed (meter, std::vector<float> (48000, 0.0f));
    meter.arm();
    feed (meter, clickAt (24000, 9600));
    CHECK (meter.measurementCount() == 2);
    CHECK_NEAR (meter.lastMilliseconds(), 200.0, 0.05);

    meter.prepare (sr);
    CHECK (meter.measurementCount() == 0);
    CHECK (meter.lastMilliseconds() < 0.0);
}
