#pragma once

#include <array>

#include "AmpEngine.h"

namespace divague
{

enum class Mode : int { modern = 0, mesa, clean, count };
constexpr int numModes = (int) Mode::count;
constexpr int voicingsPerMode = 2;

/// Everything that is remembered separately for each amp mode.
struct ModeSettings
{
    int voicing = 0;   // which of the mode's captures
    int cab = 0;
    std::array<float, (size_t) numParams> values {};
};

struct ModeInfo
{
    const char* name;
    const char* voicingNames[voicingsPerMode];
    const char* description;
};

const ModeInfo& modeInfo (Mode mode) noexcept;

/// Index into the engine's model list for a given mode and voicing.
constexpr int modelIndexFor (Mode mode, int voicing) noexcept { return (int) mode * voicingsPerMode + voicing; }

/// Whether a parameter belongs to the per-mode amp section (true) or is shared (false).
bool isPerModeParam (Param p) noexcept;

/// Factory settings for a mode.
ModeSettings defaultSettings (Mode mode) noexcept;

/// Sends a mode's settings to the engine.
void applySettings (AmpEngine& engine, Mode mode, const ModeSettings& settings) noexcept;

/// Stable text identifier for persisting a parameter.
const char* paramId (Param p) noexcept;

} // namespace divague
