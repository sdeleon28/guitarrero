#include "guitarrero/Pedalboard.h"

#include <algorithm>

#include "JsonUtil.h"

namespace guitarrero
{

using jsonutil::Json;

bool parsePedalboard (const std::string& text, Pedalboard& board, std::string* errorMessage)
{
    Json doc;
    if (! jsonutil::parseObject (text, doc, errorMessage))
        return false;

    Pedalboard b;
    b.id = jsonutil::stringOr (doc, "id");
    if (b.id.empty())
    {
        if (errorMessage != nullptr)
            *errorMessage = "the pedalboard has no id";
        return false;
    }
    b.name = jsonutil::stringOr (doc, "name", b.id);
    b.instrument = instrumentFromId (jsonutil::stringOr (doc, "instrument"));

    if (const auto slots = doc.find ("slots"); slots != doc.end() && slots->is_array())
    {
        for (const auto& item : *slots)
        {
            if ((int) b.slots.size() >= maxSongSlots)
                break;
            SlotAssignment slot;
            if (item.is_object())
            {
                slot.tone = jsonutil::stringOr (item, "tone");
                slot.fader = std::clamp ((float) jsonutil::numberOr (item, "fader", 1.0), 0.0f, 4.0f);
            }
            b.slots.push_back (std::move (slot));
        }
    }

    b.extra = jsonutil::unknownKeys (doc, { "format", "id", "name", "instrument", "slots" });
    board = std::move (b);
    return true;
}

std::string toJson (const Pedalboard& board)
{
    Json doc = jsonutil::startDocument (board.extra);
    doc["id"] = board.id;
    doc["name"] = board.name;
    doc["instrument"] = instrumentId (board.instrument);

    Json slots = Json::array();
    for (const auto& slot : board.slots)
        slots.push_back ({ { "tone", slot.tone }, { "fader", slot.fader } });
    doc["slots"] = std::move (slots);
    return jsonutil::write (doc);
}

} // namespace guitarrero
