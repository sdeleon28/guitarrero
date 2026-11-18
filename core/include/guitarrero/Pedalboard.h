#pragma once

#include <string>
#include <vector>

#include "SongData.h"
#include "Tone.h"

namespace guitarrero
{

/// A set of up to four tones that work well together, with their levels:
/// what a song's slots hold, saved so that it can be recalled in another song.
/// A board refers to tones of the library by id; it does not copy them.
struct Pedalboard
{
    std::string id, name;
    Instrument instrument = Instrument::guitar;
    std::vector<SlotAssignment> slots;      // at most maxSongSlots; an empty tone is an empty slot
    std::string extra;                      // unknown keys of the document, kept for writing back
};

bool parsePedalboard (const std::string& json, Pedalboard& board, std::string* errorMessage = nullptr);
std::string toJson (const Pedalboard& board);

} // namespace guitarrero
