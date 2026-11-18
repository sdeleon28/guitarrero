#include "TestFramework.h"
#include "TestHelpers.h"

#include "guitarrero/Tuner.h"

using namespace guitarrero;
using namespace helpers;

namespace
{
    Tuner::Reading readingFor (const std::vector<float>& signal, double sampleRate = 48000.0, int blockSize = 128)
    {
        Tuner tuner;
        tuner.prepare (sampleRate);
        for (int pos = 0; pos < (int) signal.size(); pos += blockSize)
            tuner.push (signal.data() + pos, std::min (blockSize, (int) signal.size() - pos));
        return tuner.read();
    }

    /// A string-like tone: a fundamental with strong overtones, some louder than the fundamental.
    std::vector<float> stringTone (double frequency, double sampleRate, int numSamples)
    {
        std::vector<float> out ((size_t) numSamples, 0.0f);
        const float levels[] = { 0.5f, 0.9f, 0.6f, 0.35f, 0.25f, 0.1f };
        for (int h = 0; h < 6; ++h)
            for (int i = 0; i < numSamples; ++i)
                out[(size_t) i] += 0.1f * levels[h] * (float) std::sin (2.0 * 3.14159265358979323846 * frequency * (h + 1) * i / sampleRate + 0.7 * h);
        return out;
    }
}

TEST_CASE ("Tuner: names every open string of a guitar")
{
    const struct { double frequency; const char* name; int octave; } strings[] = {
        { 82.41, "E", 2 }, { 110.00, "A", 2 }, { 146.83, "D", 3 }, { 196.00, "G", 3 }, { 246.94, "B", 3 }, { 329.63, "E", 4 },
    };

    for (const auto& string : strings)
    {
        const auto reading = readingFor (stringTone (string.frequency, 48000.0, 24000));
        CHECK (reading.valid);
        CHECK (std::string (reading.name) == string.name);
        CHECK (reading.octave == string.octave);
        CHECK_NEAR (reading.frequency, string.frequency, string.frequency * 0.001);
        CHECK_NEAR (reading.cents, 0.0, 1.5);
    }
}

TEST_CASE ("Tuner: reads how many cents sharp or flat a note is")
{
    for (double cents : { -30.0, -8.0, -2.0, 3.0, 12.0, 40.0 })
    {
        const double frequency = 110.0 * std::pow (2.0, cents / 1200.0);
        const auto reading = readingFor (stringTone (frequency, 48000.0, 24000));
        REQUIRE (reading.valid);
        CHECK (std::string (reading.name) == "A");
        CHECK_NEAR (reading.cents, cents, 1.0);
    }
}

TEST_CASE ("Tuner: follows lowered tunings and a bass's low strings")
{
    auto reading = readingFor (stringTone (73.42, 48000.0, 24000));     // drop D
    REQUIRE (reading.valid);
    CHECK (std::string (reading.name) == "D");
    CHECK (reading.octave == 2);
    CHECK_NEAR (reading.cents, 0.0, 2.0);

    reading = readingFor (stringTone (61.74, 48000.0, 24000));          // a seven-string's low B
    REQUIRE (reading.valid);
    CHECK (std::string (reading.name) == "B");
    CHECK (reading.octave == 1);
}

TEST_CASE ("Tuner: silence, hiss and a faint hum give no reading")
{
    CHECK (! readingFor (std::vector<float> (24000, 0.0f)).valid);

    std::vector<float> hiss (24000);
    unsigned int seed = 11;
    for (auto& sample : hiss)
    {
        seed = seed * 1664525u + 1013904223u;
        sample = 0.1f * ((float) (seed >> 8) / 8388608.0f - 1.0f);
    }
    CHECK (! readingFor (hiss).valid);

    CHECK (! readingFor (sine (110.0, 48000.0, 24000, 0.0005f)).valid);

    Tuner unprepared;
    CHECK (! unprepared.read().valid);
    std::vector<float> some (64, 0.1f);
    unprepared.push (some.data(), 64);
    CHECK (! unprepared.read().valid);
}

TEST_CASE ("Tuner: works at other sample rates and block sizes")
{
    for (double rate : { 44100.0, 48000.0, 96000.0 })
        for (int blockSize : { 1, 64, 480, 4096 })
        {
            const auto reading = readingFor (stringTone (196.0, rate, (int) (rate * 0.5)), rate, blockSize);
            REQUIRE (reading.valid);
            CHECK (std::string (reading.name) == "G");
            CHECK_NEAR (reading.cents, 0.0, 1.5);
        }
}

TEST_CASE ("Tuner: follows a note change")
{
    Tuner tuner;
    tuner.prepare (48000.0);

    const auto low = stringTone (82.41, 48000.0, 24000);
    tuner.push (low.data(), (int) low.size());
    CHECK (std::string (tuner.read().name) == "E");

    const auto next = stringTone (110.0, 48000.0, 24000);
    tuner.push (next.data(), (int) next.size());
    CHECK (std::string (tuner.read().name) == "A");

    // After the string is damped there is nothing to read.
    std::vector<float> silence (24000, 0.0f);
    tuner.push (silence.data(), (int) silence.size());
    CHECK (! tuner.read().valid);
}

TEST_CASE ("Tuner: the reference pitch can be moved")
{
    Tuner tuner;
    tuner.prepare (48000.0);
    CHECK_NEAR (tuner.getReference(), 440.0, 1e-9);
    const auto tone = stringTone (432.0, 48000.0, 24000);
    tuner.push (tone.data(), (int) tone.size());

    const auto at440 = tuner.read();
    REQUIRE (at440.valid);
    CHECK (std::string (at440.name) == "A");
    CHECK_NEAR (at440.cents, -31.8, 1.5);

    tuner.setReference (432.0);
    const auto at432 = tuner.read();
    CHECK_NEAR (at432.cents, 0.0, 1.5);
    CHECK (at432.octave == 4);
}

TEST_CASE ("Tuner: notes are named in scientific pitch")
{
    auto reading = Tuner::describe (440.0, 440.0);
    CHECK (std::string (reading.name) == "A");
    CHECK (reading.octave == 4);
    CHECK (reading.midiNote == 69);
    CHECK_NEAR (reading.cents, 0.0, 1e-9);

    reading = Tuner::describe (261.63, 440.0);
    CHECK (std::string (reading.name) == "C");
    CHECK (reading.octave == 4);

    reading = Tuner::describe (277.18, 440.0);
    CHECK (std::string (reading.name) == "C#");

    reading = Tuner::describe (30.87, 440.0);
    CHECK (std::string (reading.name) == "B");
    CHECK (reading.octave == 0);

    CHECK (! Tuner::describe (0.0, 440.0).valid);
    CHECK (! Tuner::describe (-5.0, 440.0).valid);
    CHECK (! Tuner::describe (440.0, 0.0).valid);
}
