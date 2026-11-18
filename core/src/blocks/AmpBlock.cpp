#include "Blocks.h"

#include <cmath>

#include "guitarrero/AmpModel.h"
#include "guitarrero/Biquad.h"
#include "guitarrero/Catalogue.h"

namespace guitarrero
{

const std::vector<AmpInfo>& ampCatalogue()
{
    static const std::vector<AmpInfo> amps = {
        { "modern-raw",   "Modern Raw",   "Modern", "5150 III red channel",                            "modern_a" },
        { "modern-tight", "Modern Tight", "Modern", "5150 III red channel with an overdrive in front", "modern_b" },
        { "boogie-mark",  "Boogie Mark",  "Boogie", "Mark V in IIC+ mode, boosted",                    "mesa_a" },
        { "boogie-recto", "Boogie Recto", "Boogie", "Badlander Rectifier",                             "mesa_b" },
        { "clean-glass",  "Clean Glass",  "Clean",  "Mark V clean channel",                            "clean_a" },
        { "clean-twin",   "Clean Twin",   "Clean",  "Twin Reverb",                                     "clean_b" },
    };
    return amps;
}

int findAmp (std::string_view id) noexcept
{
    const auto& amps = ampCatalogue();
    for (int i = 0; i < (int) amps.size(); ++i)
        if (id == amps[(size_t) i].id)
            return i;
    return -1;
}

namespace blocks
{

namespace
{
    enum { gain = 0, bass, mid, treble, presence, master, lowCut };

    float lowCutHz (float v) { return 20.0f * std::pow (10.0f, v); }      // 20..200 Hz

    /// A neural capture of a real amplifier with a tone stack and master volume after it.
    class Amp final : public Block
    {
    public:
        Amp (const Resources& resourcesToUse, std::string ampId) : resources (resourcesToUse), id (std::move (ampId))
        {
            if (const auto* data = resources.capture (id))
                model.load (data->data(), data->size());
        }

        void prepare (double sampleRate) override
        {
            sr = sampleRate;

            // Measuring a capture's loudness takes a moment; it is done once per
            // capture and sample rate and shared by every amp block after that.
            Resources::Calibration known;
            if (resources.findCalibration (id, sampleRate, known))
                model.setCalibration (sampleRate, known.gain);
            model.prepare (sampleRate, maxProcessSize);
            if (model.isLoaded())
                resources.storeCalibration (id, sampleRate, { model.normalisationGain() });

            for (auto* s : { &gainSmooth, &masterSmooth })
                s->setTimeConstant (sampleRate, 0.02);
            lastBass = lastMid = lastTreble = lastPresence = lastLowCut = -1.0f;
            reset();
            snap();
        }

        void reset() noexcept override
        {
            for (auto* filter : { &rumble, &bassEq, &midEq, &trebleEq, &presenceEq })
                filter->reset();
        }

        void snap() noexcept override
        {
            gainSmooth.reset (gainTarget());
            masterSmooth.reset (masterTarget());
        }

        void process (float* left, float*, int n, const ProcessContext&) noexcept override
        {
            if (const float v = value (bass); v != lastBass)         { bassEq.setLowShelf (sr, 110.0, 0.7, -12.0 + 24.0 * v); lastBass = v; }
            if (const float v = value (mid); v != lastMid)           { midEq.setPeak (sr, 700.0, 0.7, -10.0 + 20.0 * v); lastMid = v; }
            if (const float v = value (treble); v != lastTreble)     { trebleEq.setHighShelf (sr, 2800.0, 0.7, -12.0 + 24.0 * v); lastTreble = v; }
            if (const float v = value (presence); v != lastPresence) { presenceEq.setPeak (sr, 5200.0, 0.8, -10.0 + 20.0 * v); lastPresence = v; }

            if (const float v = value (lowCut); v != lastLowCut)       { rumble.setHighPass (sr, lowCutHz (v)); lastLowCut = v; }

            rumble.processBlock (left, n);

            const float drive = gainTarget();
            for (int i = 0; i < n; ++i)
                scratch[(size_t) i] = left[i] * gainSmooth.process (drive);

            model.process (scratch.data(), left, n);

            bassEq.processBlock (left, n);
            midEq.processBlock (left, n);
            trebleEq.processBlock (left, n);
            presenceEq.processBlock (left, n);

            const float level = masterTarget();
            for (int i = 0; i < n; ++i)
                left[i] *= masterSmooth.process (level);
        }

    private:
        float gainTarget() const noexcept   { return dbToGain (-24.0f + 36.0f * value (gain)); }
        float masterTarget() const noexcept { const float m = value (master); return m * m * 2.78f; }

        const Resources& resources;
        const std::string id;
        AmpModel model;
        double sr = 48000.0;
        Biquad rumble, bassEq, midEq, trebleEq, presenceEq;
        OnePole gainSmooth, masterSmooth;
        float lastBass = -1.0f, lastMid = -1.0f, lastTreble = -1.0f, lastPresence = -1.0f, lastLowCut = -1.0f;
        std::array<float, (size_t) maxProcessSize> scratch {};
    };

    std::vector<ChoiceOption> ampChoices()
    {
        std::vector<ChoiceOption> options;
        for (const auto& info : ampCatalogue())
            options.push_back ({ info.id, info.name, info.family, info.description });
        return options;
    }
}

const BlockType& amp()
{
    static const BlockType type = {
        "amp", "Amp", "Amp",
        { { "gain", "Gain", 0.667f, readings::zeroToTen },
          { "bass", "Bass", 0.5f, readings::zeroToTen },
          { "mid", "Mid", 0.5f, readings::zeroToTen },
          { "treble", "Treble", 0.5f, readings::zeroToTen },
          { "presence", "Presence", 0.5f, readings::zeroToTen },
          { "master", "Master", 0.6f, readings::zeroToTen },
          // What reaches the amp below this is rumble for a guitar and the note itself for a bass.
          // The default, 55 Hz, is what the amp always did; bass tones bring it down.
          { "lowCut", "Low cut", 0.4393f, [] (float v) { return std::to_string ((int) std::lround (lowCutHz (v))) + " Hz"; } } },
        "Amp", ampChoices(),
        [] (const Resources& resources, const std::string& choice) -> std::unique_ptr<Block>
        {
            // An amp this version does not know still makes a sound, as the first amp.
            return std::make_unique<Amp> (resources, findAmp (choice) >= 0 ? choice : std::string (ampCatalogue().front().id));
        },
    };
    return type;
}

} // namespace blocks
} // namespace guitarrero
