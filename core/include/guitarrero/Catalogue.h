#pragma once

#include <string_view>
#include <vector>

namespace guitarrero
{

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

const std::vector<AmpInfo>& ampCatalogue();
const std::vector<CabInfo>& cabCatalogue();

/// Position in the catalogue, or -1 for an id this version does not know.
int findAmp (std::string_view id) noexcept;
int findCab (std::string_view id) noexcept;

} // namespace guitarrero
