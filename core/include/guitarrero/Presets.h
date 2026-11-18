#pragma once

#include <vector>

#include "Pedalboard.h"
#include "Tone.h"

namespace guitarrero
{

/// The tones the app comes with: ready-made chains for the usual jobs, each
/// with a mod control that does something useful.
/// They are copied into a library once and are the player's to change from
/// then on. Their ids never change, so the boards below can refer to them.
const std::vector<Tone>& presetTones();

/// The pedalboards the app comes with: four preset tones that go together.
const std::vector<Pedalboard>& presetBoards();

/// Raised whenever presets are added, so a library that already has the
/// earlier ones is given only the new ones.
constexpr int presetVersion = 3;

/// The version in which a preset tone or board first appeared.
int presetIntroducedIn (const std::string& id) noexcept;

} // namespace guitarrero
