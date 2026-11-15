#include "divague/Presets.h"

#include <cmath>

#include "divague/Song.h"

namespace divague
{

namespace
{
    // Control positions for frequencies, matching the blocks' own mappings.
    float eqLowCutAt (double hz)   { return (float) (std::log (hz / 20.0) / std::log (20.0)); }
    float eqHighCutAt (double hz)  { return (float) std::log10 (hz / 2000.0); }

    /// Writes a preset in a few lines: blocks in order, the settings that differ from the factory ones, the mod control.
    class Make
    {
    public:
        Make (const char* name, const char* style, Instrument instrument = Instrument::guitar)
        {
            tone.name = name;
            tone.id = slugify (name);
            tone.style = style;
            tone.instrument = instrument;
        }

        Make& block (const char* type, const char* choice = nullptr, bool on = true)
        {
            tone.chain.push_back (makeBlock (*findBlockType (type), tone));
            if (choice != nullptr)
                tone.chain.back().choice = choice;
            tone.chain.back().on = on;
            return *this;
        }

        Make& set (const char* key, float value)
        {
            tone.set (key, value);
            return *this;
        }

        /// The strip's bottom gives `from` and its top gives `to`.
        Make& mod (const char* key, float from, float to)
        {
            tone.mod = { key, from, to };
            return *this;
        }

        operator Tone() const { return tone; }

    private:
        Tone tone;
    };

    std::vector<Tone> makeTones()
    {
        std::vector<Tone> tones;

        // Master volumes are set so that the presets sit at about the same level as each other,
        // leads a little above rhythms.

        // --- Metalcore: tight high gain, a singing lead, glassy cleans and a wash -----------
        tones.push_back (Make ("Metalcore Rhythm", "Metalcore")
            .block ("gate").set ("gate.threshold", 0.5f)
            .block ("boost").set ("boost.drive", 0.08f).set ("boost.tone", 0.6f).set ("boost.level", 0.5f)
            .block ("amp", "modern-raw").set ("amp.master", 0.71f).set ("amp.gain", 0.62f).set ("amp.bass", 0.45f).set ("amp.treble", 0.55f).set ("amp.presence", 0.55f)
            .block ("cab", "mesa-os-4x12")
            .block ("eq").set ("eq.lowCut", eqLowCutAt (80.0)).set ("eq.highCut", eqHighCutAt (10000.0))
            .mod ("amp.gain", 0.42f, 0.72f));

        tones.push_back (Make ("Metalcore Lead", "Metalcore")
            .block ("gate").set ("gate.threshold", 0.42f)
            .block ("amp", "modern-tight").set ("amp.master", 0.55f).set ("amp.gain", 0.6f).set ("amp.mid", 0.58f)
            .block ("cab", "mesa-os-4x12")
            .block ("delay").set ("delay.time", 0.38f).set ("delay.feedback", 0.35f).set ("delay.mix", 0.22f)
            .block ("reverb").set ("reverb.decay", 0.4f).set ("reverb.mix", 0.18f)
            .block ("volume")
            .mod ("delay.mix", 0.05f, 0.5f));

        tones.push_back (Make ("Metalcore Clean", "Metalcore")
            .block ("comp").set ("comp.amount", 0.5f)
            .block ("amp", "clean-glass").set ("amp.master", 0.9f).set ("amp.treble", 0.58f)
            .block ("cab", "bogren-clean")
            .block ("delay").set ("delay.time", 0.4f).set ("delay.mix", 0.2f)
            .block ("reverb").set ("reverb.decay", 0.55f).set ("reverb.mix", 0.35f)
            .mod ("reverb.mix", 0.1f, 0.7f));

        tones.push_back (Make ("Metalcore Ambient", "Metalcore")
            .block ("comp").set ("comp.amount", 0.45f)
            .block ("amp", "clean-glass").set ("amp.master", 0.85f)
            .block ("cab", "bogren-clean")
            .block ("delay").set ("delay.time", 0.52f).set ("delay.feedback", 0.55f).set ("delay.mix", 0.4f)
            .block ("reverb").set ("reverb.decay", 0.75f).set ("reverb.mix", 0.55f)
            .block ("volume")
            .mod ("volume.level", 0.0f, 0.5f));

        // --- Punk: mid-forward crunch that takes a pick attack ---------------------------------
        tones.push_back (Make ("Punk Crunch", "Punk")
            .block ("gate").set ("gate.threshold", 0.4f)
            .block ("amp", "boogie-recto").set ("amp.master", 0.47f).set ("amp.gain", 0.5f).set ("amp.mid", 0.55f).set ("amp.treble", 0.55f)
            .block ("cab", "v30-studio-mix")
            .mod ("amp.gain", 0.35f, 0.65f));

        tones.push_back (Make ("Punk Lead", "Punk")
            .block ("gate").set ("gate.threshold", 0.4f)
            .block ("amp", "boogie-mark").set ("amp.master", 0.83f).set ("amp.gain", 0.62f).set ("amp.mid", 0.55f)
            .block ("cab", "v30-studio-mix")
            .block ("delay").set ("delay.time", 0.3f).set ("delay.feedback", 0.25f).set ("delay.mix", 0.15f)
            .block ("volume").set ("volume.level", 0.55f)
            .mod ("delay.mix", 0.0f, 0.45f));

        tones.push_back (Make ("Skate Punk Tight", "Punk")
            .block ("gate").set ("gate.threshold", 0.48f)
            .block ("boost").set ("boost.drive", 0.1f).set ("boost.level", 0.5f)
            .block ("amp", "modern-raw").set ("amp.master", 0.75f).set ("amp.gain", 0.5f).set ("amp.mid", 0.55f)
            .block ("cab", "bogren-rhythm")
            .mod ("boost.drive", 0.0f, 0.4f));

        // --- Grunge: loose, thick and scooped, with a clean that breaks up when dug into -------
        tones.push_back (Make ("Grunge Rhythm", "Grunge")
            .block ("gate").set ("gate.threshold", 0.3f)
            .block ("amp", "boogie-recto").set ("amp.master", 0.45f).set ("amp.gain", 0.68f).set ("amp.bass", 0.6f).set ("amp.mid", 0.4f)
            .block ("cab", "mesa-os-4x12")
            .mod ("amp.gain", 0.4f, 0.8f));

        tones.push_back (Make ("Grunge Lead", "Grunge")
            .block ("gate").set ("gate.threshold", 0.3f)
            .block ("boost").set ("boost.drive", 0.45f).set ("boost.tone", 0.5f).set ("boost.level", 0.5f)
            .block ("amp", "boogie-recto").set ("amp.master", 0.51f).set ("amp.gain", 0.62f).set ("amp.mid", 0.5f)
            .block ("cab", "mesa-os-4x12")
            .block ("delay").set ("delay.time", 0.33f).set ("delay.mix", 0.12f)
            .mod ("boost.drive", 0.1f, 0.8f));

        tones.push_back (Make ("Grunge Clean", "Grunge")
            .block ("amp", "clean-twin").set ("amp.master", 0.53f).set ("amp.gain", 0.62f).set ("amp.treble", 0.5f)
            .block ("cab", "bogren-clean")
            .block ("reverb").set ("reverb.decay", 0.4f).set ("reverb.mix", 0.2f)
            .mod ("amp.gain", 0.5f, 0.85f));

        // --- Clean -----------------------------------------------------------------------------
        tones.push_back (Make ("Glass Clean", "Clean")
            .block ("comp").set ("comp.amount", 0.45f)
            .block ("amp", "clean-glass").set ("amp.master", 0.91f)
            .block ("cab", "bogren-clean")
            .block ("reverb").set ("reverb.decay", 0.45f).set ("reverb.mix", 0.22f)
            .mod ("reverb.mix", 0.0f, 0.6f));

        tones.push_back (Make ("Twin Clean", "Clean")
            .block ("amp", "clean-twin").set ("amp.master", 0.46f)
            .block ("cab", "bogren-clean")
            .block ("reverb").set ("reverb.decay", 0.45f).set ("reverb.mix", 0.25f)
            .block ("volume")
            .mod ("volume.level", 0.0f, 0.5f));

        tones.push_back (Make ("Ambient Clean", "Clean")
            .block ("comp").set ("comp.amount", 0.4f)
            .block ("amp", "clean-glass").set ("amp.master", 0.8f)
            .block ("cab", "bogren-clean")
            .block ("delay").set ("delay.time", 0.45f).set ("delay.feedback", 0.5f).set ("delay.mix", 0.35f)
            .block ("reverb").set ("reverb.decay", 0.8f).set ("reverb.mix", 0.5f)
            .mod ("delay.feedback", 0.2f, 0.8f));

        tones.push_back (Make ("Stutter Clean", "Clean")
            .block ("amp", "clean-glass").set ("amp.master", 0.8f)
            .block ("cab", "bogren-clean")
            .block ("stutter").set ("stutter.rate", 0.6f).set ("stutter.depth", 1.0f)
            .block ("reverb").set ("reverb.mix", 0.2f)
            .mod ("stutter.depth", 0.0f, 1.0f));

        // --- Reggae: a thin, bright, tight chop for the off-beat, and a warm lead with a dub echo ---
        tones.push_back (Make ("Reggae Rhythm", "Reggae")
            .block ("comp").set ("comp.amount", 0.6f).set ("comp.level", 0.62f)
            .block ("amp", "clean-twin").set ("amp.master", 1.0f).set ("amp.gain", 0.55f).set ("amp.bass", 0.3f).set ("amp.mid", 0.55f).set ("amp.treble", 0.62f)
            .block ("cab", "bogren-clean")
            .block ("eq").set ("eq.lowCut", eqLowCutAt (180.0)).set ("eq.highCut", eqHighCutAt (9000.0))
            .block ("reverb").set ("reverb.decay", 0.25f).set ("reverb.mix", 0.12f)
            .mod ("reverb.mix", 0.0f, 0.45f));

        tones.push_back (Make ("Reggae Lead", "Reggae")
            .block ("comp").set ("comp.amount", 0.45f)
            .block ("amp", "clean-twin").set ("amp.master", 0.48f).set ("amp.gain", 0.74f).set ("amp.bass", 0.5f).set ("amp.mid", 0.62f).set ("amp.treble", 0.45f)
            .block ("cab", "bogren-clean")
            .block ("delay").set ("delay.time", 0.42f).set ("delay.feedback", 0.45f).set ("delay.mix", 0.18f)
            .block ("reverb").set ("reverb.decay", 0.45f).set ("reverb.mix", 0.2f)
            .block ("volume")
            .mod ("delay.mix", 0.0f, 0.6f));

        return tones;
    }

    Pedalboard board (const char* name, Instrument instrument, std::initializer_list<const char*> toneNames)
    {
        Pedalboard b;
        b.name = name;
        b.id = slugify (std::string (name) + " board");
        b.instrument = instrument;
        for (const char* tone : toneNames)
            b.slots.push_back ({ slugify (tone), 1.0f });
        return b;
    }
}

const std::vector<Tone>& presetTones()
{
    static const std::vector<Tone> tones = makeTones();
    return tones;
}

const std::vector<Pedalboard>& presetBoards()
{
    static const std::vector<Pedalboard> boards = {
        board ("Metalcore", Instrument::guitar, { "Metalcore Rhythm", "Metalcore Lead", "Metalcore Clean", "Metalcore Ambient" }),
        board ("Punk",      Instrument::guitar, { "Punk Crunch", "Punk Lead", "Skate Punk Tight", "Glass Clean" }),
        board ("Grunge",    Instrument::guitar, { "Grunge Rhythm", "Grunge Lead", "Grunge Clean", "Twin Clean" }),
        board ("Clean",     Instrument::guitar, { "Glass Clean", "Twin Clean", "Ambient Clean", "Stutter Clean" }),
        board ("Reggae",    Instrument::guitar, { "Reggae Rhythm", "Reggae Lead", "Ambient Clean", "Twin Clean" }),
    };
    return boards;
}

int presetIntroducedIn (const std::string&) noexcept
{
    // Every preset so far arrived together. A later one names its version here.
    return 1;
}

} // namespace divague
