#pragma once

// Private helpers shared by the JSON documents of the library.

#include <initializer_list>
#include <string>

#include "json.hpp"

namespace guitarrero::jsonutil
{

using Json = nlohmann::json;

/// Parses text into an object. Returns false and fills errorMessage when the
/// text is not JSON or not an object.
inline bool parseObject (const std::string& text, Json& out, std::string* errorMessage)
{
    out = Json::parse (text, nullptr, false);
    if (out.is_discarded() || ! out.is_object())
    {
        if (errorMessage != nullptr)
            *errorMessage = out.is_discarded() ? "not valid JSON" : "not a JSON object";
        return false;
    }
    return true;
}

inline std::string stringOr (const Json& object, const char* key, const std::string& fallback = {})
{
    const auto it = object.find (key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : fallback;
}

inline double numberOr (const Json& object, const char* key, double fallback)
{
    const auto it = object.find (key);
    return it != object.end() && it->is_number() ? it->get<double>() : fallback;
}

inline bool boolOr (const Json& object, const char* key, bool fallback)
{
    const auto it = object.find (key);
    return it != object.end() && it->is_boolean() ? it->get<bool>() : fallback;
}

/// The keys of a document this version does not understand, as JSON text
/// (empty when there are none), so they survive a load and save.
inline std::string unknownKeys (Json object, std::initializer_list<const char*> known)
{
    for (const char* key : known)
        object.erase (key);
    return object.empty() ? std::string() : object.dump();
}

/// Starts a document from the unknown keys kept by unknownKeys().
inline Json startDocument (const std::string& extra)
{
    Json doc = Json::object();
    if (! extra.empty())
    {
        Json parsed = Json::parse (extra, nullptr, false);
        if (parsed.is_object())
            doc = std::move (parsed);
    }
    doc["format"] = 1;
    return doc;
}

inline std::string write (const Json& doc) { return doc.dump (2) + "\n"; }

} // namespace guitarrero::jsonutil
