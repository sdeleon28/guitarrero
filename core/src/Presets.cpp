#include "divague/Presets.h"

namespace divague
{

const ModeInfo& modeInfo (Mode mode) noexcept
{
    static const ModeInfo infos[] = {
        { "MODERN", { "RAW", "TIGHT" }, "5150 III red channel" },
        { "BOOGIE", { "MARK", "RECTO" }, "California high gain" },
        { "CLEAN",  { "GLASS", "TWIN" }, "Modern clean" },
    };
    return infos[(int) mode];
}

bool isPerModeParam (Param p) noexcept
{
    switch (p)
    {
        case Param::inputTrim:
        case Param::delayOn:
        case Param::delayTime:
        case Param::delayFeedback:
        case Param::delayMix:
        case Param::reverbOn:
        case Param::reverbDecay:
        case Param::reverbMix:
            return false;
        default:
            return true;
    }
}

ModeSettings defaultSettings (Mode mode) noexcept
{
    ModeSettings s;
    AmpEngine defaults;
    for (int i = 0; i < numParams; ++i)
        s.values[(size_t) i] = defaults.getParam ((Param) i);

    const auto set = [&s] (Param p, float v) { s.values[(size_t) p] = v; };

    switch (mode)
    {
        case Mode::modern:
            s.voicing = 0; s.cab = 0;
            set (Param::gate, 0.45f);
            set (Param::boostOn, 1.0f); set (Param::boostDrive, 0.05f); set (Param::boostLevel, 0.45f);
            set (Param::gain, 0.6f);
            break;
        case Mode::mesa:
            s.voicing = 0; s.cab = 1;
            set (Param::gate, 0.45f);
            set (Param::gain, 0.62f);
            set (Param::mid, 0.42f); set (Param::presence, 0.55f);
            break;
        case Mode::clean:
            s.voicing = 0; s.cab = 3;
            set (Param::gate, 0.0f);
            set (Param::gain, 0.667f);
            set (Param::treble, 0.55f);
            break;
        case Mode::count:
            break;
    }
    return s;
}

void applySettings (AmpEngine& engine, Mode mode, const ModeSettings& settings) noexcept
{
    for (int i = 0; i < numParams; ++i)
        if (isPerModeParam ((Param) i))
            engine.setParam ((Param) i, settings.values[(size_t) i]);

    engine.setModel (modelIndexFor (mode, settings.voicing));
    engine.setCab (settings.cab);
}

const char* paramId (Param p) noexcept
{
    static const char* ids[] = {
        "inputTrim", "gate", "boostOn", "boostDrive", "boostTone", "boostLevel", "gain",
        "bass", "mid", "treble", "presence", "master", "cabOn",
        "delayOn", "delayTime", "delayFeedback", "delayMix", "reverbOn", "reverbDecay", "reverbMix",
    };
    return ids[(int) p];
}

} // namespace divague
