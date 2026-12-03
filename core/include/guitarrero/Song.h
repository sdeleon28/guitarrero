#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace guitarrero
{

/// A named, coloured stretch of a song. It lasts until the next section starts.
struct Section
{
    std::string name;
    double beat = 0.0;            // quarter notes from the start of the song
    std::uint32_t colour = 0x808080; // 0xRRGGBB
};

/// The colour of something that was not given one.
constexpr std::uint32_t noColour = 0xff000000;

/// One audio file of a song's backing.
struct Stem
{
    std::string name;
    std::string role;             // drums, bass, vocals, guitar, keys, click, other, mix
    std::string file;             // relative to the song's folder
    std::uint32_t colour = noColour; // 0xRRGGBB of its fader in the mixer, when the import gave it one
};

/// An imported song: tempo, structure and backing audio. See docs/library-format.md.
struct Song
{
    std::string id, title;
    double bpm = 120.0;
    int numerator = 4, denominator = 4;
    double lengthBeats = 0.0;
    double audioOffsetSeconds = 0.0;
    int programChange = 0;           // the one it was imported with, 1..127, or 0 for none
    std::vector<Section> sections;   // sorted, never empty after parsing, first at beat 0
    std::vector<Stem> stems;

    /// Length of a bar in quarter notes.
    double beatsPerBar() const noexcept { return numerator * 4.0 / denominator; }

    /// Number of bars, counting a trailing partial bar.
    int numBars() const noexcept;

    /// Index of the section playing at a beat, clamped to the first and last section.
    int sectionAt (double beat) const noexcept;

    /// Where a section ends: the start of the next one, or the end of the song.
    double sectionEnd (int index) const noexcept;

    double secondsAt (double beat) const noexcept { return beat * 60.0 / bpm; }
    double beatAt (double seconds) const noexcept { return seconds * bpm / 60.0; }
};

/// Reads a song.json. Sorts the sections and makes sure they start at beat 0 and
/// that the song is at least as long as its structure. Returns false and fills
/// errorMessage when the document cannot be used.
bool parseSong (const std::string& json, Song& song, std::string* errorMessage = nullptr);

std::string toJson (const Song& song);

/// An ordered list of songs.
struct Setlist
{
    std::string id, name;
    std::vector<std::string> songs;  // song ids, in playing order; a song may appear twice
    float guitarLevel = 1.0f;        // the guitars' group fader, the same for every song of the set
    float backingLevel = 1.0f;       // the backing's group fader, likewise
    std::string extra;               // unknown keys of the source document, kept for writing back
};

bool parseSetlist (const std::string& json, Setlist& setlist, std::string* errorMessage = nullptr);
std::string toJson (const Setlist& setlist);

/// "#rrggbb" to 0xRRGGBB. Returns fallback for anything else.
std::uint32_t parseColour (const std::string& text, std::uint32_t fallback = 0x808080) noexcept;
std::string colourToString (std::uint32_t colour);

/// Turns a title into an id: lowercase ASCII letters and digits separated by
/// single dashes, with common accented letters folded ("Canción Nº 1" gives
/// "cancion-n-1"). Never returns an empty string.
std::string slugify (const std::string& text);

/// A slug based on text that is not in taken, made unique with a numeric suffix.
std::string uniqueSlug (const std::string& text, const std::vector<std::string>& taken);

/// A song's title as the Play screen heads it: after the program change that
/// launches it, unless the title already starts with that number ("06-BONJOUR"
/// on 6 stays as it is, "Flissa" on 3 reads "3   Flissa"). Program 0 is none.
std::string headedTitle (const std::string& title, int program);

/// A tempo as the screens show it: whole tempos without decimals ("120 bpm"),
/// others to one decimal ("92.5 bpm").
std::string tempoLabel (double bpm);

} // namespace guitarrero
