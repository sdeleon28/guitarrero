#include "TestFramework.h"

#include "guitarrero/Song.h"

using namespace guitarrero;

static const char* const comeOutAndPlay = R"({
  "format": 1,
  "id": "come-out-and-play",
  "title": "Come Out And Play",
  "bpm": 158.0,
  "timeSignature": [4, 4],
  "lengthBeats": 512.0,
  "audioOffsetSeconds": 0.25,
  "programChange": 12,
  "sections": [
    { "name": "Intro",    "beat": 0.0,  "color": "#d92e24" },
    { "name": "Estrib 1", "beat": 64.0, "color": "#5761C6" }
  ],
  "stems": [
    { "name": "Drums",  "role": "drums",  "file": "drums.flac" },
    { "name": "Guitar", "role": "guitar", "file": "guitar.flac", "color": "#E0352B" }
  ],
  "somethingFromTheFuture": true
})";

TEST_CASE ("Song: a song.json is read in full")
{
    Song song;
    std::string error;
    REQUIRE (parseSong (comeOutAndPlay, song, &error));

    CHECK (song.id == "come-out-and-play");
    CHECK (song.title == "Come Out And Play");
    CHECK_NEAR (song.bpm, 158.0, 1e-9);
    CHECK (song.numerator == 4 && song.denominator == 4);
    CHECK_NEAR (song.lengthBeats, 512.0, 1e-9);
    CHECK_NEAR (song.audioOffsetSeconds, 0.25, 1e-9);
    CHECK (song.programChange == 12);

    REQUIRE (song.sections.size() == 2);
    CHECK (song.sections[0].name == "Intro");
    CHECK (song.sections[0].colour == 0xd92e24);
    CHECK (song.sections[1].name == "Estrib 1");
    CHECK_NEAR (song.sections[1].beat, 64.0, 1e-9);
    CHECK (song.sections[1].colour == 0x5761c6);

    REQUIRE (song.stems.size() == 2);
    CHECK (song.stems[0].name == "Drums");
    CHECK (song.stems[1].role == "guitar");
    CHECK (song.stems[1].file == "guitar.flac");
    CHECK (song.stems[1].colour == 0xe0352b);
    CHECK (song.stems[0].colour == noColour);           // the import had no colour for it
}

TEST_CASE ("Song: writing and reading back gives the same song")
{
    Song first, second;
    REQUIRE (parseSong (comeOutAndPlay, first));
    REQUIRE (parseSong (toJson (first), second));

    CHECK (second.id == first.id);
    CHECK (second.title == first.title);
    CHECK_NEAR (second.bpm, first.bpm, 1e-9);
    CHECK_NEAR (second.lengthBeats, first.lengthBeats, 1e-9);
    CHECK_NEAR (second.audioOffsetSeconds, first.audioOffsetSeconds, 1e-9);
    CHECK (second.programChange == 12);
    REQUIRE (second.sections.size() == first.sections.size());
    CHECK (second.sections[1].name == first.sections[1].name);
    CHECK (second.sections[1].colour == first.sections[1].colour);
    REQUIRE (second.stems.size() == first.stems.size());
    CHECK (second.stems[0].file == first.stems[0].file);
    CHECK (second.stems[0].colour == noColour);
    CHECK (second.stems[1].colour == 0xe0352b);
    CHECK (toJson (first).find ("#e0352b") != std::string::npos);
}

TEST_CASE ("Song: unusable documents are rejected with a reason")
{
    Song song;
    std::string error;

    CHECK (! parseSong ("not json at all", song, &error));
    CHECK (! error.empty());

    CHECK (! parseSong ("[1, 2, 3]", song, &error));
    CHECK (! parseSong (R"({ "title": "No id", "bpm": 120 })", song, &error));
    CHECK (! parseSong (R"({ "id": "no-tempo" })", song, &error));
    CHECK (! parseSong (R"({ "id": "x", "bpm": 0 })", song, &error));
    CHECK (! parseSong (R"({ "id": "x", "bpm": 120, "timeSignature": [0, 4] })", song, &error));
}

TEST_CASE ("Song: a failed parse leaves the song untouched")
{
    Song song;
    REQUIRE (parseSong (comeOutAndPlay, song));
    CHECK (! parseSong ("{}", song));
    CHECK (song.id == "come-out-and-play");
}

TEST_CASE ("Song: a song imported without a program change, or with one out of range, has none")
{
    Song song;
    REQUIRE (parseSong (R"({ "id": "x", "bpm": 120 })", song));
    CHECK (song.programChange == 0);
    CHECK (toJson (song).find ("programChange") == std::string::npos);

    REQUIRE (parseSong (R"({ "id": "x", "bpm": 120, "programChange": 128 })", song));
    CHECK (song.programChange == 0);
    REQUIRE (parseSong (R"({ "id": "x", "bpm": 120, "programChange": "seven" })", song));
    CHECK (song.programChange == 0);
}

TEST_CASE ("Song: a song without structure is one section named after it")
{
    Song song;
    REQUIRE (parseSong (R"({ "id": "jam", "title": "Jam", "bpm": 100, "lengthBeats": 32 })", song));
    REQUIRE (song.sections.size() == 1);
    CHECK (song.sections[0].name == "Jam");
    CHECK_NEAR (song.sections[0].beat, 0.0, 1e-9);
    CHECK (song.stems.empty());
    CHECK (song.numBars() == 8);
}

TEST_CASE ("Song: sections are sorted and always start at beat 0")
{
    Song song;
    REQUIRE (parseSong (R"({ "id": "x", "bpm": 120, "lengthBeats": 64,
        "sections": [ { "name": "B", "beat": 32 }, { "name": "A", "beat": 8 }, "junk", { "name": "C", "beat": 48 } ] })", song));
    REQUIRE (song.sections.size() == 3);
    CHECK (song.sections[0].name == "A");
    CHECK_NEAR (song.sections[0].beat, 0.0, 1e-9);
    CHECK (song.sections[1].name == "B");
    CHECK (song.sections[2].name == "C");
    CHECK (song.sections[0].colour == 0x808080);
}

TEST_CASE ("Song: the length always covers the structure")
{
    Song song;
    REQUIRE (parseSong (R"({ "id": "x", "bpm": 120, "sections": [ { "name": "A", "beat": 0 }, { "name": "B", "beat": 16 } ] })", song));
    CHECK_NEAR (song.lengthBeats, 20.0, 1e-9);
}

TEST_CASE ("Song: stems that point outside the song folder are dropped")
{
    Song song;
    REQUIRE (parseSong (R"({ "id": "x", "bpm": 120, "lengthBeats": 16, "stems": [
        { "file": "../../secrets.flac" }, { "file": "sub/dir.flac" }, { "file": ".hidden" }, { "file": "" },
        { "file": "ok.flac" } ] })", song));
    REQUIRE (song.stems.size() == 1);
    CHECK (song.stems[0].file == "ok.flac");
    CHECK (song.stems[0].name == "ok.flac");
    CHECK (song.stems[0].role == "other");
    CHECK (song.stems[0].colour == noColour);
}

TEST_CASE ("Song: bars follow the time signature")
{
    Song song;
    REQUIRE (parseSong (R"({ "id": "x", "bpm": 120, "timeSignature": [6, 8], "lengthBeats": 30 })", song));
    CHECK_NEAR (song.beatsPerBar(), 3.0, 1e-9);
    CHECK (song.numBars() == 10);

    REQUIRE (parseSong (R"({ "id": "x", "bpm": 120, "timeSignature": [4, 4], "lengthBeats": 30 })", song));
    CHECK (song.numBars() == 8); // seven full bars and a partial one
}

TEST_CASE ("Song: the section at a beat and where it ends")
{
    Song song;
    REQUIRE (parseSong (comeOutAndPlay, song));
    CHECK (song.sectionAt (-4.0) == 0);
    CHECK (song.sectionAt (0.0) == 0);
    CHECK (song.sectionAt (63.99) == 0);
    CHECK (song.sectionAt (64.0) == 1);
    CHECK (song.sectionAt (9999.0) == 1);
    CHECK_NEAR (song.sectionEnd (0), 64.0, 1e-9);
    CHECK_NEAR (song.sectionEnd (1), 512.0, 1e-9);
}

TEST_CASE ("Song: beats and seconds convert through the tempo")
{
    Song song;
    REQUIRE (parseSong (R"({ "id": "x", "bpm": 150, "lengthBeats": 16 })", song));
    CHECK_NEAR (song.secondsAt (5.0), 2.0, 1e-9);
    CHECK_NEAR (song.beatAt (2.0), 5.0, 1e-9);
}

TEST_CASE ("Setlist: reads, writes and keeps keys it does not know")
{
    Setlist setlist;
    REQUIRE (parseSetlist (R"({ "format": 1, "id": "niceto", "name": "Niceto", "songs": ["a", "b", 7, "a"],
                               "venue": { "city": "Buenos Aires" } })", setlist));
    CHECK (setlist.id == "niceto");
    CHECK (setlist.name == "Niceto");
    REQUIRE (setlist.songs.size() == 3);
    CHECK (setlist.songs[2] == "a");

    setlist.name = "Niceto Club";
    setlist.songs.push_back ("c");
    const std::string written = toJson (setlist);
    CHECK (written.find ("Buenos Aires") != std::string::npos);

    Setlist again;
    REQUIRE (parseSetlist (written, again));
    CHECK (again.name == "Niceto Club");
    CHECK (again.songs.size() == 4);
    CHECK (again.extra == setlist.extra);
}

TEST_CASE ("Setlist: keeps the levels of its guitars and its backing")
{
    Setlist setlist;
    REQUIRE (parseSetlist (R"({ "id": "niceto", "songs": [] })", setlist));
    CHECK_NEAR (setlist.guitarLevel, 1.0, 1e-6);
    CHECK_NEAR (setlist.backingLevel, 1.0, 1e-6);
    CHECK (toJson (setlist).find ("levels") == std::string::npos);     // nothing to say at unity

    setlist.guitarLevel = 0.5f;
    setlist.backingLevel = 1.5f;
    Setlist again;
    REQUIRE (parseSetlist (toJson (setlist), again));
    CHECK_NEAR (again.guitarLevel, 0.5, 1e-6);
    CHECK_NEAR (again.backingLevel, 1.5, 1e-6);
    CHECK (again.extra.find ("levels") == std::string::npos);

    REQUIRE (parseSetlist (R"({ "id": "x", "levels": { "guitars": 99, "backing": "loud" } })", again));
    CHECK_NEAR (again.guitarLevel, 4.0, 1e-6);
    CHECK_NEAR (again.backingLevel, 1.0, 1e-6);
}

TEST_CASE ("Setlist: a document without an id is rejected")
{
    Setlist setlist;
    std::string error;
    CHECK (! parseSetlist (R"({ "name": "Nameless" })", setlist, &error));
    CHECK (! error.empty());
    CHECK (! parseSetlist ("nope", setlist));
}

TEST_CASE ("Colour: hex strings convert both ways")
{
    CHECK (parseColour ("#d92e24") == 0xd92e24);
    CHECK (parseColour ("#FFFFFF") == 0xffffff);
    CHECK (parseColour ("#000000", 0x123456) == 0x000000);
    CHECK (parseColour ("d92e24", 0x123456) == 0x123456);
    CHECK (parseColour ("#d92e2", 0x123456) == 0x123456);
    CHECK (parseColour ("#d92e2g", 0x123456) == 0x123456);
    CHECK (parseColour ("", 0x123456) == 0x123456);
    CHECK (colourToString (0xd92e24) == "#d92e24");
    CHECK (colourToString (0x00000a) == "#00000a");
}

TEST_CASE ("Slug: titles become ids")
{
    CHECK (slugify ("Come Out And Play") == "come-out-and-play");
    CHECK (slugify ("  Self   Esteem!  ") == "self-esteem");
    CHECK (slugify ("Canci\xC3\xB3n N\xC2\xBA 1") == "cancion-n-1");
    CHECK (slugify ("\xC3\x91" "and\xC3\xBA / A\xC3\xB1o") == "nandu-ano");
    CHECK (slugify ("AC/DC") == "ac-dc");
    CHECK (slugify ("") == "untitled");
    CHECK (slugify ("!!!") == "untitled");
    CHECK (slugify ("\xE6\x97\xA5\xE6\x9C\xAC") == "untitled");
}

TEST_CASE ("Slug: a taken id gets a numeric suffix")
{
    CHECK (uniqueSlug ("Intro", {}) == "intro");
    CHECK (uniqueSlug ("Intro", { "intro" }) == "intro-2");
    CHECK (uniqueSlug ("Intro", { "intro", "intro-2", "intro-3" }) == "intro-4");
    CHECK (uniqueSlug ("Intro", { "outro" }) == "intro");
}

TEST_CASE ("Song: the heading leaves out a program change the title already starts with")
{
    CHECK (headedTitle ("06-BONJOUR", 6) == "06-BONJOUR");
    CHECK (headedTitle ("10-EXTRANO", 10) == "10-EXTRANO");
    CHECK (headedTitle ("Flissa", 3) == "3   Flissa");
    CHECK (headedTitle ("06-BONJOUR", 2) == "2   06-BONJOUR");
    CHECK (headedTitle ("1979", 19) == "19   1979");
    CHECK (headedTitle ("06-BONJOUR", 0) == "06-BONJOUR");
}

TEST_CASE ("Song: the tempo label leaves out the decimal of a whole tempo")
{
    CHECK (tempoLabel (120.0) == "120 bpm");
    CHECK (tempoLabel (92.5) == "92.5 bpm");
    CHECK (tempoLabel (89.96) == "90 bpm");
    CHECK (tempoLabel (133.333) == "133.3 bpm");
}
