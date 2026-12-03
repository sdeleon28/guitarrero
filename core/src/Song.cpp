#include "guitarrero/Song.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "JsonUtil.h"

namespace guitarrero
{

using jsonutil::Json;

int Song::numBars() const noexcept
{
    const double bar = beatsPerBar();
    if (bar <= 0.0 || lengthBeats <= 0.0)
        return 0;
    return (int) std::ceil (lengthBeats / bar - 1.0e-9);
}

int Song::sectionAt (double beat) const noexcept
{
    int index = 0;
    for (int i = 1; i < (int) sections.size(); ++i)
        if (sections[(size_t) i].beat <= beat)
            index = i;
    return index;
}

double Song::sectionEnd (int index) const noexcept
{
    if (index + 1 < (int) sections.size())
        return sections[(size_t) index + 1].beat;
    return lengthBeats;
}

bool parseSong (const std::string& text, Song& song, std::string* errorMessage)
{
    Json doc;
    if (! jsonutil::parseObject (text, doc, errorMessage))
        return false;

    const auto fail = [errorMessage] (const char* why)
    {
        if (errorMessage != nullptr)
            *errorMessage = why;
        return false;
    };

    Song s;
    s.id = jsonutil::stringOr (doc, "id");
    s.title = jsonutil::stringOr (doc, "title", s.id);
    s.bpm = jsonutil::numberOr (doc, "bpm", 0.0);
    s.lengthBeats = jsonutil::numberOr (doc, "lengthBeats", 0.0);
    s.audioOffsetSeconds = jsonutil::numberOr (doc, "audioOffsetSeconds", 0.0);

    const int pc = (int) jsonutil::numberOr (doc, "programChange", 0.0);
    s.programChange = pc >= 1 && pc <= 127 ? pc : 0;

    if (s.id.empty())
        return fail ("the song has no id");
    if (! (s.bpm >= 20.0 && s.bpm <= 400.0))
        return fail ("the tempo is missing or out of range");

    if (const auto ts = doc.find ("timeSignature"); ts != doc.end() && ts->is_array() && ts->size() == 2
                                                    && (*ts)[0].is_number_integer() && (*ts)[1].is_number_integer())
    {
        s.numerator = (*ts)[0].get<int>();
        s.denominator = (*ts)[1].get<int>();
    }
    if (s.numerator < 1 || s.numerator > 64 || s.denominator < 1 || s.denominator > 64)
        return fail ("the time signature is out of range");

    if (const auto sections = doc.find ("sections"); sections != doc.end() && sections->is_array())
    {
        for (const auto& item : *sections)
        {
            if (! item.is_object())
                continue;
            Section section;
            section.name = jsonutil::stringOr (item, "name");
            section.beat = std::max (0.0, jsonutil::numberOr (item, "beat", 0.0));
            section.colour = parseColour (jsonutil::stringOr (item, "color"));
            s.sections.push_back (std::move (section));
        }
    }

    std::stable_sort (s.sections.begin(), s.sections.end(),
                      [] (const Section& a, const Section& b) { return a.beat < b.beat; });

    // The structure always covers the song from its first beat.
    if (s.sections.empty())
        s.sections.push_back ({ s.title, 0.0, 0x808080 });
    else
        s.sections.front().beat = 0.0;

    // A song is at least one bar longer than the start of its last section.
    s.lengthBeats = std::max (s.lengthBeats, s.sections.back().beat + s.beatsPerBar());

    if (const auto stems = doc.find ("stems"); stems != doc.end() && stems->is_array())
    {
        for (const auto& item : *stems)
        {
            if (! item.is_object())
                continue;
            Stem stem;
            stem.file = jsonutil::stringOr (item, "file");
            stem.name = jsonutil::stringOr (item, "name", stem.file);
            stem.role = jsonutil::stringOr (item, "role", "other");
            stem.colour = parseColour (jsonutil::stringOr (item, "color"), noColour);
            // A stem lives next to song.json; anything that could point elsewhere is dropped.
            if (stem.file.empty() || stem.file.find ('/') != std::string::npos || stem.file.find ('\\') != std::string::npos
                || stem.file.front() == '.')
                continue;
            s.stems.push_back (std::move (stem));
        }
    }

    song = std::move (s);
    return true;
}

std::string toJson (const Song& song)
{
    Json doc = Json::object();
    doc["format"] = 1;
    doc["id"] = song.id;
    doc["title"] = song.title;
    doc["bpm"] = song.bpm;
    doc["timeSignature"] = { song.numerator, song.denominator };
    doc["lengthBeats"] = song.lengthBeats;
    doc["audioOffsetSeconds"] = song.audioOffsetSeconds;
    if (song.programChange >= 1 && song.programChange <= 127)
        doc["programChange"] = song.programChange;

    Json sections = Json::array();
    for (const auto& section : song.sections)
        sections.push_back ({ { "name", section.name }, { "beat", section.beat }, { "color", colourToString (section.colour) } });
    doc["sections"] = std::move (sections);

    Json stems = Json::array();
    for (const auto& stem : song.stems)
    {
        Json item = { { "name", stem.name }, { "role", stem.role }, { "file", stem.file } };
        if (stem.colour != noColour)
            item["color"] = colourToString (stem.colour);
        stems.push_back (std::move (item));
    }
    doc["stems"] = std::move (stems);

    return jsonutil::write (doc);
}

bool parseSetlist (const std::string& text, Setlist& setlist, std::string* errorMessage)
{
    Json doc;
    if (! jsonutil::parseObject (text, doc, errorMessage))
        return false;

    Setlist s;
    s.id = jsonutil::stringOr (doc, "id");
    s.name = jsonutil::stringOr (doc, "name", s.id);
    if (s.id.empty())
    {
        if (errorMessage != nullptr)
            *errorMessage = "the setlist has no id";
        return false;
    }

    if (const auto songs = doc.find ("songs"); songs != doc.end() && songs->is_array())
        for (const auto& item : *songs)
            if (item.is_string())
                s.songs.push_back (item.get<std::string>());

    if (const auto levels = doc.find ("levels"); levels != doc.end() && levels->is_object())
    {
        s.guitarLevel = std::clamp ((float) jsonutil::numberOr (*levels, "guitars", 1.0), 0.0f, 4.0f);
        s.backingLevel = std::clamp ((float) jsonutil::numberOr (*levels, "backing", 1.0), 0.0f, 4.0f);
    }

    s.extra = jsonutil::unknownKeys (doc, { "format", "id", "name", "songs", "levels" });
    setlist = std::move (s);
    return true;
}

std::string toJson (const Setlist& setlist)
{
    Json doc = jsonutil::startDocument (setlist.extra);
    doc["id"] = setlist.id;
    doc["name"] = setlist.name;
    doc["songs"] = setlist.songs;
    if (setlist.guitarLevel != 1.0f || setlist.backingLevel != 1.0f)
        doc["levels"] = { { "guitars", setlist.guitarLevel }, { "backing", setlist.backingLevel } };
    return jsonutil::write (doc);
}

std::uint32_t parseColour (const std::string& text, std::uint32_t fallback) noexcept
{
    if (text.size() != 7 || text[0] != '#')
        return fallback;

    std::uint32_t value = 0;
    for (size_t i = 1; i < 7; ++i)
    {
        const char c = text[i];
        std::uint32_t digit;
        if (c >= '0' && c <= '9')      digit = (std::uint32_t) (c - '0');
        else if (c >= 'a' && c <= 'f') digit = (std::uint32_t) (c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') digit = (std::uint32_t) (c - 'A' + 10);
        else return fallback;
        value = (value << 4) | digit;
    }
    return value;
}

std::string colourToString (std::uint32_t colour)
{
    char buffer[8];
    std::snprintf (buffer, sizeof (buffer), "#%06x", (unsigned) (colour & 0xffffff));
    return buffer;
}

namespace
{
    /// Base letter for the accented Latin-1 letters, 0 for everything else.
    char foldLatin1 (unsigned codepoint) noexcept
    {
        static const char table[] =
            "aaaaaaaceeeeiiii" // U+00C0..U+00CF
            "dnooooo\0ouuuuy\0s" // U+00D0..U+00DF
            "aaaaaaaceeeeiiii" // U+00E0..U+00EF
            "dnooooo\0ouuuuy\0y"; // U+00F0..U+00FF
        if (codepoint < 0xC0 || codepoint > 0xFF)
            return 0;
        return table[codepoint - 0xC0];
    }
}

std::string slugify (const std::string& text)
{
    std::string out;
    bool pendingDash = false;

    const auto append = [&] (char c)
    {
        if (pendingDash && ! out.empty())
            out += '-';
        pendingDash = false;
        out += c;
    };

    for (size_t i = 0; i < text.size();)
    {
        const auto byte = (unsigned char) text[i];
        unsigned codepoint = byte;
        size_t length = 1;

        if (byte >= 0xF0)      { codepoint = byte & 0x07u; length = 4; }
        else if (byte >= 0xE0) { codepoint = byte & 0x0Fu; length = 3; }
        else if (byte >= 0xC0) { codepoint = byte & 0x1Fu; length = 2; }

        for (size_t k = 1; k < length && i + k < text.size(); ++k)
            codepoint = (codepoint << 6) | ((unsigned char) text[i + k] & 0x3Fu);
        i += length;

        char c = 0;
        if (codepoint < 0x80)
        {
            if (codepoint >= 'A' && codepoint <= 'Z')
                c = (char) (codepoint - 'A' + 'a');
            else if ((codepoint >= 'a' && codepoint <= 'z') || (codepoint >= '0' && codepoint <= '9'))
                c = (char) codepoint;
        }
        else
        {
            c = foldLatin1 (codepoint);
        }

        if (c != 0)
            append (c);
        else
            pendingDash = true;
    }

    return out.empty() ? std::string ("untitled") : out;
}

std::string uniqueSlug (const std::string& text, const std::vector<std::string>& taken)
{
    const std::string base = slugify (text);
    const auto isTaken = [&taken] (const std::string& candidate)
    {
        return std::find (taken.begin(), taken.end(), candidate) != taken.end();
    };

    if (! isTaken (base))
        return base;
    for (int n = 2;; ++n)
    {
        const std::string candidate = base + "-" + std::to_string (n);
        if (! isTaken (candidate))
            return candidate;
    }
}

std::string headedTitle (const std::string& title, int program)
{
    if (program <= 0)
        return title;

    std::size_t digits = 0;
    while (digits < title.size() && digits < 4 && title[digits] >= '0' && title[digits] <= '9')
        ++digits;
    if (digits > 0 && std::stoi (title.substr (0, digits)) == program)
        return title;
    return std::to_string (program) + "   " + title;
}

std::string tempoLabel (double bpm)
{
    const double tenths = std::round (bpm * 10.0);
    const auto whole = (long long) (tenths / 10.0);
    const int decimal = (int) std::llround (tenths - (double) whole * 10.0);
    return std::to_string (whole) + (decimal != 0 ? "." + std::to_string (decimal) : std::string()) + " bpm";
}

} // namespace guitarrero
