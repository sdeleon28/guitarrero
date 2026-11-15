#pragma once

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "AmpEngine.h"

namespace divague
{

// --- Catalogue ---------------------------------------------------------------
//
// Amps and cabinets are known by stable text ids. Saved tones only ever store
// those ids, so entries can be added, renamed or reordered without breaking a
// library; an id must never be reused for something that sounds different.

struct AmpInfo
{
    const char* id;           // stable, stored in tones
    const char* name;         // shown to the player
    const char* family;       // groups related amps in the interface
    const char* description;
    const char* asset;        // capture file name without extension
};

struct CabInfo
{
    const char* id;
    const char* name;
    const char* asset;        // impulse response file name without extension
};

/// Every amp, in the order their captures must be added to an engine.
const std::vector<AmpInfo>& ampCatalogue();

/// Every cabinet, in the order their impulse responses must be added to an engine.
const std::vector<CabInfo>& cabCatalogue();

/// Position in the catalogue, or -1 for an id this version does not know.
int findAmp (std::string_view id) noexcept;
int findCab (std::string_view id) noexcept;

// --- Parameters --------------------------------------------------------------

/// The part of the signal chain a parameter belongs to. The interface shows
/// one module at a time.
enum class Module : int { input = 0, gate, comp, boost, amp, cab, eq, stutter, delay, reverb, volume, count };

const char* moduleName (Module module) noexcept;

struct ParamInfo
{
    const char* id;       // stable, stored in tones and automation
    const char* name;     // shown to the player
    Module module;
    bool isSwitch;        // on/off: steps instead of gliding when automated
    bool perTone;         // false for settings of the device rather than of a tone
};

const ParamInfo& paramInfo (Param p) noexcept;

/// Stable text identifier of a parameter.
inline const char* paramId (Param p) noexcept { return paramInfo (p).id; }

/// The parameter with an id, or Param::count for an id this version does not know.
Param findParam (std::string_view id) noexcept;

// --- Tones ---------------------------------------------------------------------

/// A saved sound: an amp, a cabinet and the position of every control.
struct Tone
{
    std::string id, name;
    std::string amp, cab;                              // catalogue ids
    std::array<float, (size_t) numParams> values {};   // normalised 0..1
    std::string unknownParams;                         // parameters this version does not know, kept for writing back
    std::string extra;                                 // unknown keys of the document, kept for writing back
};

/// The factory sound of an amp. An unknown amp gives the first amp's.
Tone defaultTone (std::string_view ampId);

/// Reads a tones/<id>.json. Missing parameters take the amp's factory value.
/// An unknown amp or cabinet is kept as written so that saving does not lose it.
bool parseTone (const std::string& json, Tone& tone, std::string* errorMessage = nullptr);

std::string toJson (const Tone& tone);

/// A tone ready to be handed to an engine without any text lookups.
struct ResolvedTone
{
    int model = 0, cab = 0;
    std::array<float, (size_t) numParams> values {};
};

/// Looks the tone's amp and cabinet up in the catalogue. Unknown ids fall back
/// to the first entry, so a tone from a newer version still makes a sound.
ResolvedTone resolve (const Tone& tone) noexcept;

/// Sends every per-tone control, the capture and the cabinet to an engine.
/// Device settings such as the input trim are left alone. Real-time safe.
void applyTone (AmpEngine& engine, const ResolvedTone& tone) noexcept;

} // namespace divague
