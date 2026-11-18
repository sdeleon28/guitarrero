#include "guitarrero/Presets.h"

#include <cmath>

#include "guitarrero/Song.h"

namespace guitarrero
{

namespace
{
    /// Where a fader of the graphic EQ sits for a level in dB.
    float fader (double db) { return (float) ((db + 12.0) / 24.0); }

    /// Where a control that is one of a few choices sits for the choice with a name, such as the delay's Time for "1/8.".
    float choice (const char* blockType, const char* param, const char* name)
    {
        const auto* type = findBlockType (blockType);
        const auto& spec = type->params[(size_t) type->findParam (param)];
        for (int i = 0; i < spec.steps; ++i)
            if (spec.text (stepValue (i, spec.steps)) == name)
                return stepValue (i, spec.steps);
        return spec.defaultValue;
    }

    float delayTime (const char* note) { return choice ("delay", "time", note); }
    float lfoShape (const char* name) { return choice ("lfo", "shape", name); }
    float lfoCycle (const char* name) { return choice ("lfo", "length", name); }

    // The gate shuts 15 dB below its threshold out of the box, and its thresholds here are
    // set so that it shuts where the gates of these tones always did: rhythms open 9 dB
    // above that, leads 6 dB above with a 12 dB close. Leads and loose tones fade over
    // about 80 ms, so that a legato line or a slow chord dies away rather than stops.
    constexpr float legatoRelease = 0.6f;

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

        /// Has the tone's LFO (made at the start of the chain the first time) move a control by
        /// amount, -1..1, from where it is set.
        Make& move (const char* key, float amount)
        {
            moveWithLfo (tone, key, amount);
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
            .block ("gate").set ("gate.threshold", 0.68f)
            .block ("boost").set ("boost.drive", 0.08f).set ("boost.tone", 0.6f).set ("boost.level", 0.5f)
            .block ("amp", "modern-raw").set ("amp.master", 0.71f).set ("amp.gain", 0.62f).set ("amp.bass", 0.45f).set ("amp.treble", 0.55f).set ("amp.presence", 0.55f)
            .block ("cab", "mesa-os-4x12")
            .block ("geq").set ("geq.hz31", fader (-12.0)).set ("geq.hz62", fader (-3.0)).set ("geq.k16", fader (-6.0))
            .mod ("amp.gain", 0.42f, 0.72f));

        tones.push_back (Make ("Metalcore Lead", "Metalcore")
            .block ("gate").set ("gate.threshold", 0.54f).set ("gate.close", 0.4f).set ("gate.release", legatoRelease)
            .block ("amp", "modern-tight").set ("amp.master", 0.55f).set ("amp.gain", 0.6f).set ("amp.mid", 0.58f)
            .block ("cab", "mesa-os-4x12")
            .block ("delay").set ("delay.time", delayTime ("1/8.")).set ("delay.feedback", 0.35f).set ("delay.mix", 0.22f)
            .block ("reverb").set ("reverb.decay", 0.4f).set ("reverb.mix", 0.18f)
            .block ("volume")
            .mod ("delay.mix", 0.05f, 0.5f));

        tones.push_back (Make ("Metalcore Clean", "Metalcore")
            .block ("comp").set ("comp.amount", 0.5f)
            .block ("amp", "clean-glass").set ("amp.master", 0.9f).set ("amp.treble", 0.58f)
            .block ("cab", "bogren-clean")
            .block ("delay").set ("delay.time", delayTime ("1/8.")).set ("delay.mix", 0.2f)
            .block ("reverb").set ("reverb.decay", 0.55f).set ("reverb.mix", 0.35f)
            .mod ("reverb.mix", 0.1f, 0.7f));

        tones.push_back (Make ("Metalcore Ambient", "Metalcore")
            .block ("comp").set ("comp.amount", 0.45f)
            .block ("amp", "clean-glass").set ("amp.master", 0.85f)
            .block ("cab", "bogren-clean")
            .block ("delay").set ("delay.time", delayTime ("1/4")).set ("delay.feedback", 0.55f).set ("delay.mix", 0.4f)
            .block ("reverb").set ("reverb.decay", 0.75f).set ("reverb.mix", 0.55f)
            .block ("volume")
            .mod ("volume.level", 0.0f, 0.5f));

        // --- Punk: mid-forward crunch that takes a pick attack ---------------------------------
        tones.push_back (Make ("Punk Crunch", "Punk")
            .block ("gate").set ("gate.threshold", 0.58f)
            .block ("amp", "boogie-recto").set ("amp.master", 0.47f).set ("amp.gain", 0.5f).set ("amp.mid", 0.55f).set ("amp.treble", 0.55f)
            .block ("cab", "v30-studio-mix")
            .mod ("amp.gain", 0.35f, 0.65f));

        tones.push_back (Make ("Punk Lead", "Punk")
            .block ("gate").set ("gate.threshold", 0.52f).set ("gate.close", 0.4f).set ("gate.release", legatoRelease)
            .block ("amp", "boogie-mark").set ("amp.master", 0.83f).set ("amp.gain", 0.62f).set ("amp.mid", 0.55f)
            .block ("cab", "v30-studio-mix")
            .block ("delay").set ("delay.time", delayTime ("1/8")).set ("delay.feedback", 0.25f).set ("delay.mix", 0.15f)
            .block ("volume").set ("volume.level", 0.55f)
            .mod ("delay.mix", 0.0f, 0.45f));

        tones.push_back (Make ("Skate Punk Tight", "Punk")
            .block ("gate").set ("gate.threshold", 0.66f)
            .block ("boost").set ("boost.drive", 0.1f).set ("boost.level", 0.5f)
            .block ("amp", "modern-raw").set ("amp.master", 0.75f).set ("amp.gain", 0.5f).set ("amp.mid", 0.55f)
            .block ("cab", "bogren-rhythm")
            .mod ("boost.drive", 0.0f, 0.4f));

        // --- Grunge: loose, thick and scooped, with a clean that breaks up when dug into -------
        tones.push_back (Make ("Grunge Rhythm", "Grunge")
            .block ("gate").set ("gate.threshold", 0.48f).set ("gate.release", legatoRelease)
            .block ("amp", "boogie-recto").set ("amp.master", 0.45f).set ("amp.gain", 0.68f).set ("amp.bass", 0.6f).set ("amp.mid", 0.4f)
            .block ("cab", "mesa-os-4x12")
            .mod ("amp.gain", 0.4f, 0.8f));

        tones.push_back (Make ("Grunge Lead", "Grunge")
            .block ("gate").set ("gate.threshold", 0.42f).set ("gate.close", 0.4f).set ("gate.release", legatoRelease)
            .block ("boost").set ("boost.drive", 0.45f).set ("boost.tone", 0.5f).set ("boost.level", 0.5f)
            .block ("amp", "boogie-recto").set ("amp.master", 0.51f).set ("amp.gain", 0.62f).set ("amp.mid", 0.5f)
            .block ("cab", "mesa-os-4x12")
            .block ("delay").set ("delay.time", delayTime ("1/8")).set ("delay.mix", 0.12f)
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
            .block ("delay").set ("delay.time", delayTime ("1/4")).set ("delay.feedback", 0.5f).set ("delay.mix", 0.35f)
            .block ("reverb").set ("reverb.decay", 0.8f).set ("reverb.mix", 0.5f)
            .mod ("delay.feedback", 0.2f, 0.8f));

        tones.push_back (Make ("Stutter Clean", "Clean")
            .block ("amp", "clean-glass").set ("amp.master", 0.8f)
            .block ("cab", "bogren-clean")
            .block ("stutter").set ("stutter.rate", 0.6f).set ("stutter.depth", 1.0f)
            .block ("reverb").set ("reverb.mix", 0.2f)
            .mod ("stutter.depth", 0.0f, 1.0f));

        // --- Reggae: a thin, bright, tight chop for the off-beat, a warm lead with a dub echo, and a
        // round, dark chop for the polished kind of reggae where the guitar and the keys are one sound ---
        tones.push_back (Make ("Reggae Rhythm", "Reggae")
            .block ("comp").set ("comp.amount", 0.6f).set ("comp.level", 0.62f)
            .block ("amp", "clean-twin").set ("amp.master", 1.0f).set ("amp.gain", 0.55f).set ("amp.bass", 0.3f).set ("amp.mid", 0.55f).set ("amp.treble", 0.62f)
            .block ("cab", "bogren-clean")
            .block ("geq").set ("geq.hz31", fader (-12.0)).set ("geq.hz62", fader (-12.0)).set ("geq.hz125", fader (-6.0)).set ("geq.k16", fader (-6.0))
            .block ("reverb").set ("reverb.decay", 0.25f).set ("reverb.mix", 0.12f)
            .mod ("reverb.mix", 0.0f, 0.45f));

        tones.push_back (Make ("Reggae Lead", "Reggae")
            .block ("comp").set ("comp.amount", 0.45f)
            .block ("amp", "clean-twin").set ("amp.master", 0.48f).set ("amp.gain", 0.74f).set ("amp.bass", 0.5f).set ("amp.mid", 0.62f).set ("amp.treble", 0.45f)
            .block ("cab", "bogren-clean")
            .block ("delay").set ("delay.time", delayTime ("1/8.")).set ("delay.feedback", 0.45f).set ("delay.mix", 0.18f)
            .block ("reverb").set ("reverb.decay", 0.45f).set ("reverb.mix", 0.2f)
            .block ("volume")
            .mod ("delay.mix", 0.0f, 0.6f));

        // The amp and cabinet put most of a clean guitar between 2.5 and 5 kHz, where the pick clicks.
        // Here the weight is moved down to the body of the chord, and the compressor comes after the
        // cabinet and the EQ, where it evens the chops out without bringing the pick back up. The strip
        // opens the top again for a chop that cuts more.
        tones.push_back (Make ("Reggae Skank", "Reggae")
            .block ("amp", "clean-twin").set ("amp.master", 0.65f).set ("amp.gain", 0.6f).set ("amp.bass", 0.4f).set ("amp.mid", 0.75f)
                                        .set ("amp.treble", 0.1f).set ("amp.presence", 0.15f).set ("amp.lowCut", 0.9f)
            .block ("cab", "bogren-clean")
            .block ("geq").set ("geq.hz31", fader (-12.0)).set ("geq.hz62", fader (-12.0)).set ("geq.hz125", fader (-6.0))
                          .set ("geq.hz250", fader (3.0)).set ("geq.hz500", fader (5.0)).set ("geq.k1", fader (2.0))
                          .set ("geq.k2", fader (-5.0)).set ("geq.k4", fader (-12.0)).set ("geq.k8", fader (-12.0)).set ("geq.k16", fader (-12.0))
            .block ("comp").set ("comp.amount", 0.6f)
            .block ("reverb").set ("reverb.decay", 0.2f).set ("reverb.mix", 0.15f)
            .mod ("amp.treble", 0.1f, 0.55f));

        // --- Modulation: an LFO tied to the song moves a control, and the strip brings it in ------
        tones.push_back (Make ("Filter Sweep", "Modulation")
            .block ("comp").set ("comp.amount", 0.4f)
            .block ("amp", "clean-glass").set ("amp.master", 0.85f)
            .block ("cab", "bogren-clean")
            .block ("filter").set ("filter.cutoff", 0.3f).set ("filter.resonance", 0.55f)
            .block ("delay").set ("delay.time", delayTime ("1/8.")).set ("delay.mix", 0.15f)
            .block ("reverb").set ("reverb.mix", 0.2f)
            .block ("volume").set ("volume.level", 0.65f)
            .move ("filter.cutoff", 0.5f).set ("lfo.shape", lfoShape ("Sine")).set ("lfo.length", lfoCycle ("1 bar"))
            .mod ("lfo.depth", 0.0f, 1.0f));

        tones.push_back (Make ("Surf Tremolo", "Modulation")
            .block ("amp", "clean-twin").set ("amp.master", 0.5f).set ("amp.treble", 0.6f)
            .block ("cab", "bogren-clean")
            .block ("reverb").set ("reverb.decay", 0.55f).set ("reverb.mix", 0.3f)
            .block ("volume").set ("volume.level", 0.55f)
            .move ("volume.level", -0.4f).set ("lfo.shape", lfoShape ("Triangle")).set ("lfo.length", lfoCycle ("1/8"))
            .mod ("lfo.depth", 0.2f, 1.0f));

        // A new place for the filter every sixteenth, the same places every time round the bar.
        tones.push_back (Make ("Robot Filter", "Modulation")
            .block ("gate").set ("gate.threshold", 0.55f)
            .block ("amp", "boogie-mark").set ("amp.master", 0.6f).set ("amp.gain", 0.5f)
            .block ("cab", "v30-studio-mix")
            .block ("filter").set ("filter.cutoff", 0.4f).set ("filter.resonance", 0.7f)
            .block ("volume").set ("volume.level", 0.78f)
            .move ("filter.cutoff", 0.4f).set ("lfo.shape", lfoShape ("Random")).set ("lfo.length", lfoCycle ("1/16"))
            .mod ("filter.mix", 0.3f, 1.0f));

        tones.push_back (Make ("Phase Clean", "Modulation")
            .block ("comp").set ("comp.amount", 0.45f)
            .block ("amp", "clean-glass").set ("amp.master", 0.85f)
            .block ("cab", "bogren-clean")
            .block ("phaser").set ("phaser.position", 0.2f).set ("phaser.feedback", 0.5f)
            .block ("reverb").set ("reverb.decay", 0.5f).set ("reverb.mix", 0.25f)
            .move ("phaser.position", 0.55f).set ("lfo.shape", lfoShape ("Sine")).set ("lfo.length", lfoCycle ("2 bars"))
            .mod ("lfo.depth", 0.0f, 1.0f));

        // The filter and the place between the sides wander together, never the same way twice in a row.
        tones.push_back (Make ("Drift Pad", "Modulation")
            .block ("comp").set ("comp.amount", 0.4f)
            .block ("amp", "clean-glass").set ("amp.master", 0.8f)
            .block ("cab", "bogren-clean")
            .block ("filter").set ("filter.cutoff", 0.55f).set ("filter.resonance", 0.35f)
            .block ("delay").set ("delay.time", delayTime ("1/4")).set ("delay.feedback", 0.5f).set ("delay.mix", 0.35f)
            .block ("reverb").set ("reverb.decay", 0.8f).set ("reverb.mix", 0.5f)
            .block ("pan").set ("pan.position", 0.2f)
            .move ("filter.cutoff", 0.25f).move ("pan.position", 0.6f).set ("lfo.shape", lfoShape ("Drift")).set ("lfo.length", lfoCycle ("1 bar"))
            .mod ("delay.feedback", 0.2f, 0.8f));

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
        board ("Modulation", Instrument::guitar, { "Filter Sweep", "Surf Tremolo", "Phase Clean", "Robot Filter" }),
    };
    return boards;
}

int presetIntroducedIn (const std::string& id) noexcept
{
    // The first presets arrived together. A later one names its version here.
    for (const char* modulation : { "filter-sweep", "surf-tremolo", "robot-filter", "phase-clean", "drift-pad", "modulation-board" })
        if (id == modulation)
            return 3;
    return id == "reggae-skank" ? 2 : 1;
}

} // namespace guitarrero
