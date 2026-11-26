#include "guitarrero/Tone.h"

#include <algorithm>
#include <cmath>

#include "JsonUtil.h"
#include "blocks/Blocks.h"

namespace guitarrero
{

using jsonutil::Json;

namespace
{
    constexpr std::string_view switchParam = "on";

    float defaultOf (const BlockState& block, std::string_view paramId, float fallback) noexcept
    {
        if (const auto* type = findBlockType (block.type))
            if (const int index = type->findParam (paramId); index >= 0)
                return type->params[(size_t) index].defaultValue;
        return fallback;
    }

    struct LegacyParam { const char* oldId; const char* key; };

    // The controls of the fixed chain that came before blocks, and where each lives now.
    const LegacyParam legacyParams[] = {
        { "gate", "gate.threshold" },
        { "boostOn", "boost.on" }, { "boostDrive", "boost.drive" }, { "boostTone", "boost.tone" }, { "boostLevel", "boost.level" },
        { "gain", "amp.gain" }, { "bass", "amp.bass" }, { "mid", "amp.mid" }, { "treble", "amp.treble" },
        { "presence", "amp.presence" }, { "master", "amp.master" },
        { "cabOn", "cab.on" },
        { "delayOn", "delay.on" }, { "delayTime", "delay.time" }, { "delayFeedback", "delay.feedback" }, { "delayMix", "delay.mix" },
        { "reverbOn", "reverb.on" }, { "reverbDecay", "reverb.decay" }, { "reverbMix", "reverb.mix" },
        { "volume", "volume.level" },
        { "compOn", "comp.on" }, { "compAmount", "comp.amount" }, { "compLevel", "comp.level" },
        { "eqOn", "eq.on" }, { "eqLowCut", "eq.lowCut" }, { "eqMid", "eq.mid" }, { "eqMidFreq", "eq.midFreq" }, { "eqHighCut", "eq.highCut" },
        { "stutterOn", "stutter.on" }, { "stutterRate", "stutter.rate" }, { "stutterDepth", "stutter.depth" },
    };

    /// A block of a kind whose id is the kind's own, as the converted chain uses.
    BlockState plainBlock (const char* type, bool on)
    {
        BlockState block;
        block.id = type;
        block.type = type;
        block.on = on;
        return block;
    }

    /// The fixed chain of old, every part present, as a tone.
    Tone legacyChain (const std::string& ampId, const std::string& cabId)
    {
        Tone tone;
        for (const char* type : { "gate", "comp", "boost", "amp", "cab", "eq", "stutter", "delay", "reverb", "volume" })
            tone.chain.push_back (plainBlock (type, false));

        tone.findBlock ("gate")->on = true;
        tone.findBlock ("amp")->on = true;
        tone.findBlock ("amp")->choice = ampId;
        tone.findBlock ("cab")->on = true;
        tone.findBlock ("cab")->choice = cabId;
        tone.findBlock ("volume")->on = true;
        tone.findBlock ("gate")->params["threshold"] = 0.4f;     // the old default
        for (const auto& [id, value] : blocks::gateTimingsOfOld())
            tone.findBlock ("gate")->params[id] = value;
        return tone;
    }

    /// The EQ that came before the graphic one is no longer made: a tone that has one gets a
    /// graphic EQ in its place, set to the nearest curve. The block keeps its id, so that
    /// whatever switches it on and off still finds it.
    void replaceOldEq (Tone& tone)
    {
        for (auto& block : tone.chain)
        {
            if (block.type != "eq")
                continue;

            // Of the old controls only the mid has a fader that does the same job.
            std::string blockId, paramId;
            if (splitKey (tone.mod.control, blockId, paramId) && blockId == block.id)
                tone.mod = paramId == "mid" ? ModControl { makeKey (block.id, blocks::graphicEqFaderNearMid (block.params)), tone.mod.from, tone.mod.to }
                                            : ModControl();

            block.params = blocks::graphicEqMatching (block.params);
            block.type = "geq";
        }
    }

    void readLegacy (const Json& doc, Tone& tone)
    {
        const Tone factory = defaultTone (jsonutil::stringOr (doc, "amp"));
        const std::string amp = jsonutil::stringOr (doc, "amp", factory.firstOfType ("amp")->choice);
        const std::string cab = jsonutil::stringOr (doc, "cab", factory.firstOfType ("cab")->choice);
        const Tone header = tone;

        tone = legacyChain (amp, cab);
        tone.id = header.id;
        tone.name = header.name;
        tone.instrument = header.instrument;
        tone.style = header.style;
        tone.mod = header.mod;
        tone.extra = header.extra;

        // What the amp's factory sound set, the old tone had too unless it said otherwise.
        for (const auto& block : factory.chain)
            if (auto* mine = tone.findBlock (block.type))
            {
                mine->on = block.on;
                if (block.type == "gate")
                {
                    // The factory gates of old all opened here, with the old timings.
                    mine->params["threshold"] = 0.45f;
                    continue;
                }
                for (const auto& [param, value] : block.params)
                    mine->params[param] = value;
            }

        const auto params = doc.find ("params");
        if (params == doc.end() || ! params->is_object())
            return;

        for (const auto& [oldId, value] : params->items())
        {
            const std::string key = legacyKey (oldId);
            if (key.empty() || ! value.is_number())
                continue;
            tone.set (key, std::clamp (value.get<float>(), 0.0f, 1.0f));
        }

        // The old gate had no switch: its threshold at zero meant off.
        if (const auto gate = params->find ("gate"); gate != params->end() && gate->is_number())
            tone.findBlock ("gate")->on = gate->get<float>() > 0.001f;
    }
}

float ModControl::valueAt (float position) const noexcept
{
    return from + std::clamp (position, 0.0f, 1.0f) * (to - from);
}

float ModControl::positionOf (float value) const noexcept
{
    const float span = to - from;
    return std::abs (span) < 1.0e-6f ? 0.0f : std::clamp ((value - from) / span, 0.0f, 1.0f);
}

const char* instrumentId (Instrument instrument) noexcept
{
    return instrument == Instrument::bass ? "bass" : "guitar";
}

Instrument instrumentFromId (std::string_view id) noexcept
{
    return id == "bass" ? Instrument::bass : Instrument::guitar;
}

BlockState* Tone::findBlock (std::string_view blockId) noexcept
{
    for (auto& block : chain)
        if (block.id == blockId)
            return &block;
    return nullptr;
}

const BlockState* Tone::findBlock (std::string_view blockId) const noexcept
{
    for (const auto& block : chain)
        if (block.id == blockId)
            return &block;
    return nullptr;
}

const BlockState* Tone::firstOfType (std::string_view type) const noexcept
{
    for (const auto& block : chain)
        if (block.type == type)
            return &block;
    return nullptr;
}

float Tone::get (std::string_view key, float fallback) const noexcept
{
    const std::size_t dot = key.rfind ('.');
    if (dot == std::string_view::npos)
        return fallback;

    const auto* block = findBlock (key.substr (0, dot));
    if (block == nullptr)
        return fallback;

    const std::string_view param = key.substr (dot + 1);
    if (param == switchParam)
        return block->on ? 1.0f : 0.0f;

    for (const auto& [id, value] : block->params)
        if (id == param)
            return value;
    return defaultOf (*block, param, fallback);
}

bool Tone::set (std::string_view key, float value)
{
    const std::size_t dot = key.rfind ('.');
    if (dot == std::string_view::npos)
        return false;

    auto* block = findBlock (key.substr (0, dot));
    if (block == nullptr)
        return false;

    const std::string_view param = key.substr (dot + 1);
    if (param == switchParam)
        block->on = value > 0.5f;
    else
        block->params[std::string (param)] = value;
    return true;
}

std::string makeKey (std::string_view blockId, std::string_view paramId)
{
    return std::string (blockId) + "." + std::string (paramId);
}

bool splitKey (std::string_view key, std::string& blockId, std::string& paramId)
{
    const std::size_t dot = key.rfind ('.');
    if (dot == std::string_view::npos || dot == 0 || dot + 1 >= key.size())
        return false;
    blockId = std::string (key.substr (0, dot));
    paramId = std::string (key.substr (dot + 1));
    return true;
}

bool isSwitchKey (std::string_view key) noexcept
{
    const std::size_t dot = key.rfind ('.');
    return dot != std::string_view::npos && key.substr (dot + 1) == switchParam;
}

BlockState makeBlock (const BlockType& type, const Tone& tone)
{
    BlockState block;
    block.type = type.id;
    block.on = true;
    if (! type.choices.empty())
        block.choice = type.choices.front().id;
    for (const auto& param : type.params)
        block.params[param.id] = param.defaultValue;

    // "delay", then "delay-2", "delay-3"...
    block.id = type.id;
    for (int n = 2; tone.findBlock (block.id) != nullptr; ++n)
        block.id = std::string (type.id) + "-" + std::to_string (n);
    return block;
}

void removeBlock (Tone& tone, std::string_view blockId)
{
    tone.chain.erase (std::remove_if (tone.chain.begin(), tone.chain.end(), [blockId] (const BlockState& b) { return b.id == blockId; }),
                      tone.chain.end());

    std::string block, param;
    for (auto& mover : tone.chain)
        for (int route = 0; route < (int) mover.targets.size(); ++route)
            if (splitKey (mover.targets[(size_t) route], block, param) && block == blockId)
                clearRoute (tone, { mover.id, route });
}

bool isRouteInUse (const Tone& tone, const BlockState& mover, int route)
{
    if (route < 0 || route >= (int) mover.targets.size())
        return false;
    std::string block, param;
    if (! splitKey (mover.targets[(size_t) route], block, param) || param == switchParam || block == mover.id)
        return false;
    const auto* moved = tone.findBlock (block);
    const auto* type = moved != nullptr ? findBlockType (moved->type) : nullptr;
    return type != nullptr && type->findParam (param) >= 0;
}

std::vector<RouteRef> routesTo (const Tone& tone, std::string_view key)
{
    std::vector<RouteRef> found;
    for (const auto& mover : tone.chain)
        for (int route = 0; route < (int) mover.targets.size(); ++route)
            if (mover.targets[(size_t) route] == key && isRouteInUse (tone, mover, route))
                found.push_back ({ mover.id, route });
    return found;
}

namespace
{
    /// Whether a control is there to be moved by a moving block: in the tone, not a switch, not its own.
    bool canMove (const Tone& tone, std::string_view moverId, const std::string& key)
    {
        std::string blockId, paramId;
        if (! splitKey (key, blockId, paramId) || paramId == switchParam || blockId == moverId)
            return false;
        const auto* moved = tone.findBlock (blockId);
        const auto* movedType = moved != nullptr ? findBlockType (moved->type) : nullptr;
        return movedType != nullptr && movedType->findParam (paramId) >= 0;
    }
}

RouteRef addRoute (Tone& tone, std::string_view moverId, const std::string& key, float amount)
{
    auto* mover = tone.findBlock (moverId);
    const auto* type = mover != nullptr ? findBlockType (mover->type) : nullptr;
    if (type == nullptr || ! canMove (tone, moverId, key))
        return {};

    for (int route = 0; route < type->routes; ++route)
    {
        if (isRouteInUse (tone, *mover, route))
            continue;
        if ((int) mover->targets.size() <= route)
            mover->targets.resize ((size_t) route + 1);
        mover->targets[(size_t) route] = key;
        mover->params[routeAmountId (route)] = std::clamp (0.5f + 0.5f * amount, 0.0f, 1.0f);
        mover->params[routeStartId (route)] = 0.5f;
        return { mover->id, route };
    }
    return {};
}

RouteRef moveWithLfo (Tone& tone, const std::string& key, float amount)
{
    if (const auto existing = routesTo (tone, key); ! existing.empty())
        return existing.front();

    for (const auto& block : tone.chain)
        if (block.type == "lfo")
            if (const auto route = addRoute (tone, block.id, key, amount); route.isSet())
                return route;

    if (! canMove (tone, "", key))
        return {};
    tone.chain.insert (tone.chain.begin(), makeBlock (*findBlockType ("lfo"), tone));
    return addRoute (tone, tone.chain.front().id, key, amount);
}

void setRouteRange (Tone& tone, const RouteRef& ref, float from, float to)
{
    auto* mover = tone.findBlock (ref.block);
    if (mover == nullptr || ref.route < 0 || ref.route >= maxRoutes)
        return;
    mover->params[routeStartId (ref.route)] = std::clamp (0.5f + 0.5f * from, 0.0f, 1.0f);
    mover->params[routeAmountId (ref.route)] = std::clamp (0.5f + 0.5f * to, 0.0f, 1.0f);
}

void clearRoute (Tone& tone, const RouteRef& ref)
{
    auto* mover = tone.findBlock (ref.block);
    if (mover == nullptr || ref.route < 0 || ref.route >= (int) mover->targets.size())
        return;
    mover->targets[(size_t) ref.route].clear();
    mover->params[routeAmountId (ref.route)] = 0.5f;
    mover->params[routeStartId (ref.route)] = 0.5f;
    while (! mover->targets.empty() && mover->targets.back().empty())
        mover->targets.pop_back();
}

void stopMoving (Tone& tone, std::string_view key)
{
    for (const auto& ref : routesTo (tone, key))
        clearRoute (tone, ref);
}

Tone defaultTone (std::string_view ampId)
{
    const int found = findAmp (ampId);
    const AmpInfo& amp = ampCatalogue()[(size_t) std::max (0, found)];
    const std::string_view family = amp.family;

    Tone tone;
    tone.name = amp.name;

    const auto add = [&tone] (const char* type) { tone.chain.push_back (makeBlock (*findBlockType (type), tone)); };

    add ("gate");
    if (family == "Modern")
    {
        add ("boost");
        tone.set ("boost.drive", 0.05f);
        tone.set ("boost.level", 0.45f);
    }
    add ("amp");
    add ("cab");
    tone.findBlock ("amp")->choice = amp.id;

    if (family == "Modern")
    {
        tone.set ("amp.gain", 0.6f);
        tone.findBlock ("cab")->choice = "mesa-os-4x12";
    }
    else if (family == "Boogie")
    {
        tone.set ("amp.gain", 0.62f);
        tone.set ("amp.mid", 0.42f);
        tone.set ("amp.presence", 0.55f);
        tone.findBlock ("cab")->choice = "v30-studio-mix";
    }
    else
    {
        tone.set ("gate.on", 0.0f);
        tone.set ("amp.treble", 0.55f);
        tone.findBlock ("cab")->choice = "bogren-clean";
    }
    return tone;
}

std::string legacyKey (std::string_view oldParamId)
{
    for (const auto& legacy : legacyParams)
        if (oldParamId == legacy.oldId)
            return legacy.key;
    return {};
}

bool parseTone (const std::string& text, Tone& tone, std::string* errorMessage)
{
    Json doc;
    if (! jsonutil::parseObject (text, doc, errorMessage))
        return false;

    Tone t;
    t.id = jsonutil::stringOr (doc, "id");
    if (t.id.empty())
    {
        if (errorMessage != nullptr)
            *errorMessage = "the tone has no id";
        return false;
    }
    t.name = jsonutil::stringOr (doc, "name", t.id);
    t.instrument = instrumentFromId (jsonutil::stringOr (doc, "instrument"));
    t.style = jsonutil::stringOr (doc, "style");

    if (const auto mod = doc.find ("mod"); mod != doc.end() && mod->is_object())
    {
        t.mod.control = jsonutil::stringOr (*mod, "control");
        t.mod.from = std::clamp ((float) jsonutil::numberOr (*mod, "from", 0.0), 0.0f, 1.0f);
        t.mod.to = std::clamp ((float) jsonutil::numberOr (*mod, "to", 1.0), 0.0f, 1.0f);
    }

    const auto chain = doc.find ("chain");
    if (chain == doc.end() || ! chain->is_array())
    {
        // Saved before chains existed.
        t.extra = jsonutil::unknownKeys (doc, { "format", "id", "name", "amp", "cab", "params", "instrument", "style", "mod" });
        readLegacy (doc, t);
        replaceOldEq (t);
        tone = std::move (t);
        return true;
    }

    for (const auto& item : *chain)
    {
        if (! item.is_object())
            continue;
        BlockState block;
        block.type = jsonutil::stringOr (item, "type");
        block.id = jsonutil::stringOr (item, "id", block.type);
        block.choice = jsonutil::stringOr (item, "choice");
        block.on = jsonutil::boolOr (item, "on", true);
        if (block.type.empty() || block.id.empty() || block.id.find ('.') != std::string::npos || t.findBlock (block.id) != nullptr)
            continue;

        if (const auto params = item.find ("params"); params != item.end() && params->is_object())
            for (const auto& [id, value] : params->items())
                if (value.is_number())
                    block.params[id] = std::clamp (value.get<float>(), 0.0f, 1.0f);

        // A gate saved before its timings could be set keeps the ones it had.
        if (block.type == "gate" && block.params.find ("close") == block.params.end())
            for (const auto& [id, value] : blocks::gateTimingsOfOld())
                block.params.try_emplace (id, value);

        if (const auto targets = item.find ("targets"); targets != item.end() && targets->is_array())
            for (const auto& target : *targets)
                if (block.targets.size() < (size_t) maxRoutes)
                    block.targets.push_back (target.is_string() ? target.get<std::string>() : std::string());
        while (! block.targets.empty() && block.targets.back().empty())
            block.targets.pop_back();

        block.extra = jsonutil::unknownKeys (item, { "id", "type", "choice", "on", "params", "targets" });
        t.chain.push_back (std::move (block));
    }

    t.extra = jsonutil::unknownKeys (doc, { "format", "id", "name", "chain", "instrument", "style", "mod" });
    replaceOldEq (t);
    tone = std::move (t);
    return true;
}

std::string toJson (const Tone& tone)
{
    Json doc = jsonutil::startDocument (tone.extra);
    doc["format"] = 2;
    doc["id"] = tone.id;
    doc["name"] = tone.name;
    doc["instrument"] = instrumentId (tone.instrument);
    if (! tone.style.empty())
        doc["style"] = tone.style;
    if (tone.mod.isSet())
        doc["mod"] = { { "control", tone.mod.control }, { "from", tone.mod.from }, { "to", tone.mod.to } };
    else
        doc.erase ("mod");

    Json chain = Json::array();
    for (const auto& block : tone.chain)
    {
        Json item = Json::object();
        if (! block.extra.empty())
        {
            Json kept = Json::parse (block.extra, nullptr, false);
            if (kept.is_object())
                item = std::move (kept);
        }
        item["id"] = block.id;
        item["type"] = block.type;
        if (! block.choice.empty())
            item["choice"] = block.choice;
        item["on"] = block.on;
        Json params = Json::object();
        for (const auto& [id, value] : block.params)
            params[id] = value;
        item["params"] = std::move (params);
        if (! block.targets.empty())
            item["targets"] = block.targets;
        else
            item.erase ("targets");
        chain.push_back (std::move (item));
    }
    doc["chain"] = std::move (chain);
    return jsonutil::write (doc);
}

std::vector<int> songTonesFirst (const std::vector<Tone>& library, const std::vector<std::string>& songTones)
{
    std::vector<int> order;
    std::vector<bool> placed (library.size(), false);
    for (const auto& id : songTones)
        for (int i = 0; i < (int) library.size() && ! id.empty(); ++i)
            if (library[(size_t) i].id == id && ! placed[(size_t) i])
            {
                placed[(size_t) i] = true;
                order.push_back (i);
                break;
            }
    for (int i = 0; i < (int) library.size(); ++i)
        if (! placed[(size_t) i])
            order.push_back (i);
    return order;
}

} // namespace guitarrero
