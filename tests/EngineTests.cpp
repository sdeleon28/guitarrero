#include "TestFramework.h"
#include "TestHelpers.h"

#include <chrono>

#include "divague/AmpEngine.h"
#include "divague/AmpModel.h"
#include "divague/Presets.h"

using namespace divague;
using namespace helpers;

static const double sr = 48000.0;

static const char* const modelFiles[] = { "modern_a", "modern_b", "mesa_a", "mesa_b", "clean_a", "clean_b" };
static const char* const cabFiles[] = { "mesa_os_57_m160", "ml_best", "bogren_gates", "bogren_clean" };

static std::unique_ptr<AmpEngine> makeEngine()
{
    auto engine = std::make_unique<AmpEngine>();
    for (const char* name : modelFiles)
    {
        const auto data = readFile (assetPath (std::string ("models/") + name + ".nam"));
        std::string error;
        const int index = engine->addModel (data.data(), data.size(), &error);
        if (index < 0)
            throw std::runtime_error (std::string (name) + ": " + error);
    }
    for (const char* name : cabFiles)
    {
        const auto ir = readFloats (assetPath (std::string ("cabs/processed/") + name + ".f32"));
        engine->addCab (ir.data(), (int) ir.size(), 48000.0);
    }
    return engine;
}

static void run (AmpEngine& engine, const std::vector<float>& in, std::vector<float>& l, std::vector<float>& r, int blockSize = 128)
{
    l.resize (in.size());
    r.resize (in.size());
    for (int pos = 0; pos < (int) in.size(); pos += blockSize)
    {
        const int n = std::min (blockSize, (int) in.size() - pos);
        engine.process (in.data() + pos, l.data() + pos, r.data() + pos, n);
    }
}

TEST_CASE ("AmpModel: rejects garbage and reports why")
{
    AmpModel model;
    std::string error;
    const std::string garbage = "this is not a capture";
    CHECK (! model.load (garbage.data(), garbage.size(), &error));
    CHECK (! error.empty());
    CHECK (! model.isLoaded());
}

TEST_CASE ("AmpModel: every bundled capture loads, runs and is loudness matched")
{
    std::vector<double> levels;
    for (const char* name : modelFiles)
    {
        const auto data = readFile (assetPath (std::string ("models/") + name + ".nam"));
        REQUIRE (! data.empty());

        AmpModel model;
        std::string error;
        const bool ok = model.load (data.data(), data.size(), &error);
        if (! ok) std::printf ("    %s: %s\n", name, error.c_str());
        REQUIRE (ok);
        CHECK_NEAR (model.expectedSampleRate(), 48000.0, 1.0);
        model.prepare (sr, 256);

        // Mid-level guitar-like input
        const auto in = pluck (110.0, sr, 24000, 0.25f);
        std::vector<float> out (in.size());
        for (int pos = 0; pos < (int) in.size(); pos += 256)
            model.process (in.data() + pos, out.data() + pos, std::min (256, (int) in.size() - pos));

        CHECK (allFinite (out));
        const double level = 20.0 * std::log10 (rms (out) + 1.0e-12);
        std::printf ("    %-10s normalisation %+6.1f dB, pluck level %6.1f dBFS\n", name,
                     20.0 * std::log10 (model.normalisationGain()), level);
        CHECK (level > -40.0);
        CHECK (level < -6.0);
        levels.push_back (level);
    }
}

TEST_CASE ("AmpModel: high gain captures distort, clean captures stay mostly linear")
{
    const auto compressionDb = [] (const char* name)
    {
        const auto data = readFile (assetPath (std::string ("models/") + name + ".nam"));
        AmpModel model;
        model.load (data.data(), data.size());
        model.prepare (sr, 256);
        const auto level = [&model] (float amplitude)
        {
            const auto in = sine (220.0, sr, 24000, amplitude);
            std::vector<float> out (in.size());
            for (int pos = 0; pos < 24000; pos += 256)
                model.process (in.data() + pos, out.data() + pos, std::min (256, 24000 - pos));
            return 20.0 * std::log10 (rms (out.data() + 12000, 12000) + 1.0e-12);
        };
        // How much louder the output gets for a 20 dB louder input
        return level (0.2f) - level (0.02f);
    };

    const double modern = compressionDb ("modern_a");
    const double clean = compressionDb ("clean_a");
    std::printf ("    20 dB input step: modern %+.1f dB, clean %+.1f dB\n", modern, clean);
    CHECK (modern < 8.0);
    CHECK (clean > 12.0);
}

TEST_CASE ("AmpEngine: silence in gives silence out in every mode")
{
    auto engine = makeEngine();
    engine->prepare (sr, 128);

    for (int mode = 0; mode < numModes; ++mode)
    {
        applySettings (*engine, (Mode) mode, defaultSettings ((Mode) mode));
        engine->setParam (Param::reverbOn, 1.0f);
        engine->setParam (Param::delayOn, 1.0f);
        std::vector<float> in (48000, 0.0f), l, r;
        run (*engine, in, l, r);
        CHECK (allFinite (l));
        CHECK (20.0 * std::log10 (rms (l.data() + 24000, 24000) + 1.0e-12) < -60.0);
    }
}

TEST_CASE ("AmpEngine: produces healthy, bounded output in every mode and voicing")
{
    auto engine = makeEngine();
    engine->prepare (sr, 128);
    const auto in = pluck (82.4, sr, 48000, 0.3f);

    for (int mode = 0; mode < numModes; ++mode)
        for (int voicing = 0; voicing < voicingsPerMode; ++voicing)
        {
            auto settings = defaultSettings ((Mode) mode);
            settings.voicing = voicing;
            applySettings (*engine, (Mode) mode, settings);

            std::vector<float> l, r, warm;
            run (*engine, std::vector<float> (9600, 0.0f), warm, r); // let the switch fade finish
            run (*engine, in, l, r);

            CHECK (allFinite (l));
            CHECK (allFinite (r));
            CHECK (peak (l) <= 1.0f);
            const double level = 20.0 * std::log10 (rms (l) + 1.0e-12);
            std::printf ("    %-7s %-6s %6.1f dBFS rms, peak %.2f\n", modeInfo ((Mode) mode).name,
                         modeInfo ((Mode) mode).voicingNames[voicing], level, peak (l));
            CHECK (level > -40.0);
            CHECK (level < -3.0);
        }
}

TEST_CASE ("AmpEngine: output never exceeds full scale even when abused")
{
    auto engine = makeEngine();
    engine->prepare (sr, 512);
    for (int i = 0; i < numParams; ++i)
        engine->setParam ((Param) i, 1.0f);
    engine->setParam (Param::gate, 0.0f);

    std::vector<float> in (48000), l, r;
    unsigned int seed = 99;
    for (auto& s : in) { seed = seed * 1664525u + 1013904223u; s = (float) (seed >> 8) / 8388608.0f - 1.0f; }
    run (*engine, in, l, r, 512);
    CHECK (allFinite (l));
    CHECK (peak (l) < 1.0f);
    CHECK (peak (r) < 1.0f);
}

TEST_CASE ("AmpEngine: switching captures and cabinets mid-stream is click free and safe")
{
    auto engine = makeEngine();
    engine->prepare (sr, 64);
    engine->setParam (Param::gate, 0.0f);
    const auto in = sine (110.0, sr, 4800, 0.2f);
    std::vector<float> l, r;
    float worstJump = 0.0f, previous = 0.0f;

    for (int step = 0; step < 60; ++step)
    {
        engine->setModel (step % engine->numModels());
        engine->setCab ((step / 2) % engine->numCabs());
        run (*engine, in, l, r, 64);
        CHECK (allFinite (l));
        for (float s : l)
        {
            worstJump = std::fmax (worstJump, std::fabs (s - previous));
            previous = s;
        }
    }
    // A hard switch would produce sample-to-sample jumps close to full scale.
    CHECK (worstJump < 0.5f);
}

TEST_CASE ("AmpEngine: tone controls shape the output")
{
    auto engine = makeEngine();
    engine->prepare (sr, 128);
    applySettings (*engine, Mode::clean, defaultSettings (Mode::clean));
    engine->setParam (Param::cabOn, 0.0f);

    const auto levelWith = [&] (Param p, float v, double freq)
    {
        engine->setParam (p, v);
        std::vector<float> l, r;
        run (*engine, sine (freq, sr, 24000, 0.05f), l, r);
        engine->setParam (p, 0.5f);
        return 20.0 * std::log10 (rms (l.data() + 12000, 12000) + 1.0e-12);
    };

    CHECK (levelWith (Param::bass, 1.0f, 80.0) - levelWith (Param::bass, 0.0f, 80.0) > 12.0);
    CHECK (levelWith (Param::treble, 1.0f, 6000.0) - levelWith (Param::treble, 0.0f, 6000.0) > 12.0);
    CHECK (levelWith (Param::mid, 1.0f, 700.0) - levelWith (Param::mid, 0.0f, 700.0) > 10.0);
    CHECK (levelWith (Param::master, 0.0f, 440.0) < -80.0);
}

TEST_CASE ("AmpEngine: delay and reverb add a tail only when switched on")
{
    auto engine = makeEngine();
    engine->prepare (sr, 128);
    applySettings (*engine, Mode::clean, defaultSettings (Mode::clean));

    const auto tailDb = [&] (bool delayOn, bool reverbOn)
    {
        engine->setParam (Param::delayOn, delayOn ? 1.0f : 0.0f);
        engine->setParam (Param::reverbOn, reverbOn ? 1.0f : 0.0f);
        std::vector<float> l, r, flush;
        run (*engine, std::vector<float> (96000 * 4, 0.0f), flush, r); // drain earlier tails
        auto in = sine (440.0, sr, 4800, 0.2f);
        in.resize (48000, 0.0f);
        run (*engine, in, l, r);
        return 20.0 * std::log10 (rms (l.data() + 19200, 9600) + rms (r.data() + 19200, 9600) + 1.0e-12);
    };

    const double dry = tailDb (false, false);
    CHECK (dry < -70.0);
    CHECK (tailDb (true, false) > dry + 20.0);
    CHECK (tailDb (false, true) > dry + 20.0);
}

TEST_CASE ("AmpEngine: gate keeps a high gain amp quiet between notes")
{
    auto engine = makeEngine();
    engine->prepare (sr, 128);
    applySettings (*engine, Mode::modern, defaultSettings (Mode::modern));

    // Hum and hiss at -62 dBFS, the sort of noise floor pickups produce.
    std::vector<float> noise (48000);
    unsigned int seed = 5;
    for (size_t i = 0; i < noise.size(); ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        noise[i] = 0.0005f * ((float) (seed >> 8) / 8388608.0f - 1.0f)
                   + 0.0006f * (float) std::sin (2.0 * 3.14159265 * 50.0 * (double) i / sr);
    }

    std::vector<float> l, r;
    run (*engine, noise, l, r);
    const double gated = 20.0 * std::log10 (rms (l.data() + 24000, 24000) + 1.0e-12);

    engine->setParam (Param::gate, 0.0f);
    run (*engine, noise, l, r);
    const double open = 20.0 * std::log10 (rms (l.data() + 24000, 24000) + 1.0e-12);

    std::printf ("    idle noise: gate off %.1f dBFS, gate on %.1f dBFS\n", open, gated);
    CHECK (gated < open - 30.0);
}

TEST_CASE ("AmpEngine: runs at other sample rates and block sizes")
{
    for (double rate : { 44100.0, 96000.0 })
    {
        auto engine = makeEngine();
        engine->prepare (rate, 1024);
        applySettings (*engine, Mode::mesa, defaultSettings (Mode::mesa));
        std::vector<float> l, r;
        run (*engine, pluck (110.0, rate, (int) rate, 0.3f), l, r, 1000);
        CHECK (allFinite (l));
        CHECK (rms (l) > 0.001);
        CHECK (peak (l) <= 1.0f);
    }
}

TEST_CASE ("Presets: modes map to distinct captures and keep shared effects untouched")
{
    CHECK (modelIndexFor (Mode::modern, 0) == 0);
    CHECK (modelIndexFor (Mode::mesa, 1) == 3);
    CHECK (modelIndexFor (Mode::clean, 1) == 5);
    CHECK (! isPerModeParam (Param::reverbMix));
    CHECK (! isPerModeParam (Param::inputTrim));
    CHECK (isPerModeParam (Param::gain));

    AmpEngine engine;
    engine.setParam (Param::reverbMix, 0.9f);
    engine.setParam (Param::gain, 0.1f);
    auto settings = defaultSettings (Mode::mesa);
    applySettings (engine, Mode::mesa, settings);
    CHECK_NEAR (engine.getParam (Param::reverbMix), 0.9f, 1.0e-6);
    CHECK_NEAR (engine.getParam (Param::gain), settings.values[(size_t) Param::gain], 1.0e-6);

    for (int i = 0; i < numParams; ++i)
        CHECK (std::string (paramId ((Param) i)).size() > 2);
}

TEST_CASE ("Performance: the full chain runs many times faster than real time")
{
    auto engine = makeEngine();
    engine->prepare (sr, 64);

    for (int mode = 0; mode < numModes; ++mode)
        for (int voicing = 0; voicing < voicingsPerMode; ++voicing)
        {
            auto settings = defaultSettings ((Mode) mode);
            settings.voicing = voicing;
            applySettings (*engine, (Mode) mode, settings);
            engine->setParam (Param::boostOn, 1.0f);
            engine->setParam (Param::delayOn, 1.0f);
            engine->setParam (Param::reverbOn, 1.0f);

            const auto in = pluck (82.4, sr, 48000 * 4, 0.3f);
            std::vector<float> l, r;
            run (*engine, std::vector<float> (4800, 0.0f), l, r, 64);

            const auto start = std::chrono::steady_clock::now();
            run (*engine, in, l, r, 64);
            const double seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();
            const double load = 100.0 * seconds / 4.0;
            std::printf ("    %-7s %-6s %5.1f%% of one core\n", modeInfo ((Mode) mode).name,
                         modeInfo ((Mode) mode).voicingNames[voicing], load);
            CHECK (load < 50.0);
        }
}
