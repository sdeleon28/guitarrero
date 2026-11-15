#include "divague/Tone.h"

#include <algorithm>

#include "JsonUtil.h"

namespace divague
{

using jsonutil::Json;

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

const std::vector<CabInfo>& cabCatalogue()
{
    static const std::vector<CabInfo> cabs = {
        { "mesa-os-4x12",   "Mesa OS 4x12",   "mesa_os_57_m160" },
        { "v30-studio-mix", "V30 Studio Mix", "ml_best" },
        { "bogren-rhythm",  "Bogren Rhythm",  "bogren_gates" },
        { "bogren-clean",   "Bogren Clean",   "bogren_clean" },
    };
    return cabs;
}

int findAmp (std::string_view id) noexcept
{
    const auto& amps = ampCatalogue();
    for (int i = 0; i < (int) amps.size(); ++i)
        if (id == amps[(size_t) i].id)
            return i;
    return -1;
}

int findCab (std::string_view id) noexcept
{
    const auto& cabs = cabCatalogue();
    for (int i = 0; i < (int) cabs.size(); ++i)
        if (id == cabs[(size_t) i].id)
            return i;
    return -1;
}

const char* moduleName (Module module) noexcept
{
    static const char* const names[] = { "Input", "Gate", "Comp", "Boost", "Amp", "Cab", "EQ", "Stutter", "Delay", "Reverb", "Volume" };
    static_assert (sizeof (names) / sizeof (names[0]) == (size_t) Module::count, "one name per module");
    const int index = (int) module;
    return index >= 0 && index < (int) Module::count ? names[index] : "";
}

const ParamInfo& paramInfo (Param p) noexcept
{
    // In the order of the Param enum. Ids are stored in tones and automation: never change one.
    static const ParamInfo infos[] = {
        { "inputTrim",     "Input",    Module::input,  false, false },
        { "gate",          "Gate",     Module::gate,   false, true },
        { "boostOn",       "Boost",    Module::boost,  true,  true },
        { "boostDrive",    "Drive",    Module::boost,  false, true },
        { "boostTone",     "Tone",     Module::boost,  false, true },
        { "boostLevel",    "Level",    Module::boost,  false, true },
        { "gain",          "Gain",     Module::amp,    false, true },
        { "bass",          "Bass",     Module::amp,    false, true },
        { "mid",           "Mid",      Module::amp,    false, true },
        { "treble",        "Treble",   Module::amp,    false, true },
        { "presence",      "Presence", Module::amp,    false, true },
        { "master",        "Master",   Module::amp,    false, true },
        { "cabOn",         "Cabinet",  Module::cab,    true,  true },
        { "delayOn",       "Delay",    Module::delay,  true,  true },
        { "delayTime",     "Time",     Module::delay,  false, true },
        { "delayFeedback", "Repeats",  Module::delay,  false, true },
        { "delayMix",      "Mix",      Module::delay,  false, true },
        { "reverbOn",      "Reverb",   Module::reverb, true,  true },
        { "reverbDecay",   "Decay",    Module::reverb, false, true },
        { "reverbMix",     "Mix",      Module::reverb, false, true },
        { "volume",        "Volume",   Module::volume, false, true },
        { "compOn",        "Comp",     Module::comp,   true,  true },
        { "compAmount",    "Squeeze",  Module::comp,   false, true },
        { "compLevel",     "Level",    Module::comp,   false, true },
        { "eqOn",          "EQ",       Module::eq,     true,  true },
        { "eqLowCut",      "Low cut",  Module::eq,     false, true },
        { "eqMid",         "Mid",      Module::eq,     false, true },
        { "eqMidFreq",     "Mid at",   Module::eq,     false, true },
        { "eqHighCut",     "High cut", Module::eq,     false, true },
        { "stutterOn",     "Stutter",  Module::stutter, true, true },
        { "stutterRate",   "Rate",     Module::stutter, false, true },
        { "stutterDepth",  "Depth",    Module::stutter, false, true },
    };
    static_assert (sizeof (infos) / sizeof (infos[0]) == (size_t) numParams, "one entry per parameter");

    static const ParamInfo unknown = { "", "", Module::input, false, false };
    const int index = (int) p;
    return index >= 0 && index < numParams ? infos[index] : unknown;
}

Param findParam (std::string_view id) noexcept
{
    for (int i = 0; i < numParams; ++i)
        if (id == paramInfo ((Param) i).id)
            return (Param) i;
    return Param::count;
}

Tone defaultTone (std::string_view ampId)
{
    const int found = findAmp (ampId);
    const AmpInfo& amp = ampCatalogue()[(size_t) std::max (0, found)];

    Tone tone;
    tone.amp = amp.id;
    tone.name = amp.name;
    for (int i = 0; i < numParams; ++i)
        tone.values[(size_t) i] = AmpEngine::defaultValue ((Param) i);

    const auto set = [&tone] (Param p, float v) { tone.values[(size_t) p] = v; };
    const std::string_view family = amp.family;

    if (family == "Modern")
    {
        tone.cab = "mesa-os-4x12";
        set (Param::gate, 0.45f);
        set (Param::boostOn, 1.0f);
        set (Param::boostDrive, 0.05f);
        set (Param::boostLevel, 0.45f);
        set (Param::gain, 0.6f);
    }
    else if (family == "Boogie")
    {
        tone.cab = "v30-studio-mix";
        set (Param::gate, 0.45f);
        set (Param::gain, 0.62f);
        set (Param::mid, 0.42f);
        set (Param::presence, 0.55f);
    }
    else
    {
        tone.cab = "bogren-clean";
        set (Param::gate, 0.0f);
        set (Param::gain, 0.667f);
        set (Param::treble, 0.55f);
    }
    return tone;
}

bool parseTone (const std::string& text, Tone& tone, std::string* errorMessage)
{
    Json doc;
    if (! jsonutil::parseObject (text, doc, errorMessage))
        return false;

    const std::string id = jsonutil::stringOr (doc, "id");
    if (id.empty())
    {
        if (errorMessage != nullptr)
            *errorMessage = "the tone has no id";
        return false;
    }

    const std::string amp = jsonutil::stringOr (doc, "amp");
    Tone t = defaultTone (amp);
    t.id = id;
    t.name = jsonutil::stringOr (doc, "name", id);
    if (! amp.empty())
        t.amp = amp;                                  // kept even when this version does not know it
    t.cab = jsonutil::stringOr (doc, "cab", t.cab);

    Json unknown = Json::object();
    if (const auto params = doc.find ("params"); params != doc.end() && params->is_object())
    {
        for (const auto& [key, value] : params->items())
        {
            const Param p = findParam (key);
            if (p != Param::count && paramInfo (p).perTone && value.is_number())
                t.values[(size_t) p] = std::clamp (value.get<float>(), 0.0f, 1.0f);
            else if (p == Param::count)
                unknown[key] = value;
        }
    }

    t.unknownParams = unknown.empty() ? std::string() : unknown.dump();
    t.extra = jsonutil::unknownKeys (doc, { "format", "id", "name", "amp", "cab", "params" });
    tone = std::move (t);
    return true;
}

std::string toJson (const Tone& tone)
{
    Json doc = jsonutil::startDocument (tone.extra);
    doc["id"] = tone.id;
    doc["name"] = tone.name;
    doc["amp"] = tone.amp;
    doc["cab"] = tone.cab;

    Json params = Json::object();
    if (! tone.unknownParams.empty())
    {
        Json kept = Json::parse (tone.unknownParams, nullptr, false);
        if (kept.is_object())
            params = std::move (kept);
    }
    for (int i = 0; i < numParams; ++i)
        if (paramInfo ((Param) i).perTone)
            params[paramInfo ((Param) i).id] = tone.values[(size_t) i];
    doc["params"] = std::move (params);

    return jsonutil::write (doc);
}

ResolvedTone resolve (const Tone& tone) noexcept
{
    ResolvedTone resolved;
    resolved.model = std::max (0, findAmp (tone.amp));
    resolved.cab = std::max (0, findCab (tone.cab));
    resolved.values = tone.values;
    return resolved;
}

void applyTone (AmpEngine& engine, const ResolvedTone& tone) noexcept
{
    for (int i = 0; i < numParams; ++i)
        if (paramInfo ((Param) i).perTone)
            engine.setParam ((Param) i, tone.values[(size_t) i]);

    engine.setModel (tone.model);
    engine.setCab (tone.cab);
}

} // namespace divague
