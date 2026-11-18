"""Pure logic: runs with the standard library only."""

import pytest

from guitarrero_prep import core
from guitarrero_prep.core import Marker, PrepError


# ---------------------------------------------------------------- slugs

@pytest.mark.parametrize("text, slug", [
    ("Canción Nº 1", "cancion-n-1"),
    ("Come Out And Play", "come-out-and-play"),
    ("  ¿Qué?  ¡Año Nuevo!  ", "que-ano-nuevo"),
    ("Self_Esteem (live) — v2", "self-esteem-live-v2"),
    ("---", ""),
    ("", ""),
])
def test_slugify(text, slug):
    assert core.slugify(text) == slug
    assert slug == "" or core.is_valid_id(slug)


def test_unique_slug_disambiguates_within_a_run():
    used = set()
    assert core.unique_slug("Intro", used) == "intro"
    assert core.unique_slug("intro!", used) == "intro-2"
    assert core.unique_slug("INTRO", used) == "intro-3"
    assert core.unique_slug("???", used) == "song"
    assert core.unique_slug("", used, "stem") == "stem"
    assert used == {"intro", "intro-2", "intro-3", "song", "stem"}


def test_is_valid_id():
    assert core.is_valid_id("niceto-2026-11")
    for bad in ("", "Abc", "a b", "a/b", "..", "a.b", "ñ"):
        assert not core.is_valid_id(bad)


# ---------------------------------------------------------------- beats and time

def test_beat_time_maths():
    assert core.beats_to_seconds(64, 120) == 32.0
    assert core.seconds_to_beats(32, 120) == 64.0
    assert core.beats_to_frames(8, 120, 44100) == 4 * 44100
    assert core.frame_range(8, 16, 120, 44100) == (4 * 44100, 4 * 44100)
    assert core.frame_range(16, 8, 120, 44100)[1] == 0


def test_frame_ranges_of_adjacent_songs_tile_the_timeline():
    bpm, rate = 158.0, 44100  # beats do not land on whole frames
    edges = [0, 64, 131, 512]
    ranges = [core.frame_range(a, b, bpm, rate) for a, b in zip(edges, edges[1:])]
    for (start, count), (next_start, _) in zip(ranges, ranges[1:]):
        assert start + count == next_start


@pytest.mark.parametrize("text, bpm", [
    ("85", 85.0), ("92.5\n", 92.5), ("  92,5 BPM \n", 92.5), ("142bpm", 142.0),
    ("", None), ("fast", None), ("0", None), ("-85", None), ("85 92", None), ("85 bpm in 4/4", None),
])
def test_parse_tempo(text, bpm):
    assert core.parse_tempo(text) == bpm


@pytest.mark.parametrize("title, program", [
    ("01-TA-INCENDIAO", 1), ("09-DESTELLO", 9), ("10 Extraño", 10), (" 3_luna", 3), ("12. Volcán", 12),
    ("127", 127), ("7", 7),
    ("Destello", None), ("Destello 9", None), ("", None), ("00-INTRO", None), ("128-LARGO", None),
    ("2001 Odisea", None), ("1st Song", None), ("92.5 FM", None), ("-3 Menos", None),
])
def test_title_program_change(title, program):
    assert core.title_program_change(title) == program


def test_beats_per_bar_and_time_signature():
    assert core.beats_per_bar([4, 4]) == 4
    assert core.beats_per_bar([6, 8]) == 3
    assert core.beats_per_bar([3, 4]) == 3
    assert core.parse_time_signature("6/8") == [6, 8]
    for bad in ("4", "4/", "a/b", "0/4"):
        with pytest.raises(PrepError):
            core.parse_time_signature(bad)


# ---------------------------------------------------------------- roles

@pytest.mark.parametrize("filename, role", [
    ("Drums.wav", "drums"), ("DRM bus.wav", "drums"), ("kit_room.flac", "drums"),
    ("Bass DI.wav", "bass"), ("bass drum.wav", "drums"),
    ("Lead Vox.wav", "vocals"), ("LeadVox.wav", "vocals"), ("vocals.wav", "vocals"),
    ("GTR 2.wav", "guitar"), ("Rhythm Guitar L.aif", "guitar"), ("gtr1.wav", "guitar"),
    ("Keys.wav", "keys"), ("Piano.wav", "keys"), ("Synth pad.wav", "keys"),
    ("Click.wav", "click"), ("metronome.wav", "click"),
    ("Mix.wav", "mix"), ("Master.wav", "mix"), ("mixdown.mp3", "mix"),
    ("other.wav", "other"), ("Strings.wav", "other"), ("Embassy.wav", "other"),
])
def test_infer_role(filename, role):
    assert core.infer_role(filename) == role
    assert role in core.ROLES


@pytest.mark.parametrize("name, colour", [
    ("BASS", "#2f6fe6"), ("Sub Bass", "#2f6fe6"), ("VOX-LEAD", "#00e0d6"), ("backing vox", "#00e0d6"),
    ("CLICK", "#f0d000"), ("KEYS", "#7ab8ff"), ("GLAZE", "#e63cc8"), ("Maqueta", "#f2f2f2"),
    ("FX", "#008a96"), ("sfx hits", "#008a96"), ("GTR L", "#e0352b"), ("Guitar Solo", "#e0352b"),
    ("VOX FX", "#00e0d6"),            # the first of the list that matches
    ("DRUMS", "#3aa655"), ("DRMS", "#3aa655"), ("Bata", "#3aa655"), ("BATERIA", "#3aa655"),
    ("bat oh", "#3aa655"), ("BATERÍA", "#3aa655"),
    ("COW", None), ("", None),
])
def test_stem_colour_by_what_the_name_contains(name, colour):
    assert core.stem_colour(name) == colour


def test_stem_names_and_audio_filenames():
    assert core.stem_display_name("lead_vox") == "Lead Vox"
    assert core.stem_display_name("Bass DI") == "Bass DI"
    assert core.is_audio_filename("a.WAV") and core.is_audio_filename("b.flac")
    assert not core.is_audio_filename(".hidden.wav")
    assert not core.is_audio_filename("notes.txt")
    assert not core.is_audio_filename("wav")


# ---------------------------------------------------------------- marker grouping

def markers(*items):
    return [Marker(float(beat), name, color) for beat, name, color in items]


def test_group_two_songs():
    spans, has_songs = core.group_markers(markers(
        (0, "{ Come Out And Play", "#d92e24"),
        (64, "Estrib 1", "#5761c6"),
        (512, "}", "#808080"),
        (520, "{Self Esteem", None),
        (600, "Solo", None),
        (700, "} end", None),
    ), "Setlist")
    assert has_songs
    assert [(s.title, s.start_beat, s.end_beat) for s in spans] == [
        ("Come Out And Play", 0.0, 512.0), ("Self Esteem", 520.0, 700.0)]
    assert [m.name for m in spans[0].markers] == ["Estrib 1"]
    assert spans[0].color == "#d92e24"


def test_group_drops_strays_and_incomplete_songs():
    spans, has_songs = core.group_markers(markers(
        (0, "before", None),          # outside any pair
        (4, "}", None),               # orphan closer
        (8, "{ Abandoned", None),     # unclosed: superseded by the next opener
        (12, "lost", None),
        (16, "{ Real", None),
        (20, "Verse", None),
        (32, "}", None),
        (36, "between", None),
        (40, "{ Never closed", None),
        (44, "tail", None),
    ), "P")
    assert has_songs
    assert [(s.title, s.start_beat, s.end_beat) for s in spans] == [("Real", 16.0, 32.0)]
    assert [m.name for m in spans[0].markers] == ["Verse"]


def test_group_sorts_by_beat_and_names_untitled_songs():
    spans, _ = core.group_markers(markers((32, "}", None), (8, "A", None), (0, "{", None)), "Jam")
    assert [(s.title, s.start_beat, s.end_beat) for s in spans] == [("Jam 1", 0.0, 32.0)]
    assert [m.name for m in spans[0].markers] == ["A"]


def test_group_without_braces_is_one_open_song():
    spans, has_songs = core.group_markers(markers((16, "Verse", None), (0, "Intro", "#112233")), "My Song")
    assert not has_songs
    (span,) = spans
    assert (span.title, span.start_beat, span.end_beat) == ("My Song", 0.0, None)
    assert [m.name for m in span.markers] == ["Intro", "Verse"]
    assert span.last_marker_beat() == 16.0


def test_group_without_complete_pair_drops_brace_markers():
    spans, has_songs = core.group_markers(markers(
        (0, "{ Unfinished", None), (8, "Verse", None)), "Proj")
    assert not has_songs
    assert spans[0].title == "Proj"
    assert [m.name for m in spans[0].markers] == ["Verse"]


def test_group_no_markers():
    spans, has_songs = core.group_markers([], "Empty")
    assert not has_songs and spans[0].markers == [] and spans[0].last_marker_beat() == 0.0


def test_match_song_folders_by_slug():
    titles = {"01-ta-incendiao": "01-TA-INCENDIAO", "10-extrano": "10-EXTRAÑO", "jam-2": "JAM!"}
    assert core.match_song_folders(["10 extraño", "01-TA-INCENDIAO"], titles) == {
        "10-extrano": "10 extraño", "01-ta-incendiao": "01-TA-INCENDIAO"}
    assert core.match_song_folders(["Jam 2"], titles) == {"jam-2": "Jam 2"}  # the second of two Jams
    assert core.match_song_folders([], titles) == {}


def test_match_song_folders_rejects_strays_and_duplicates():
    titles = {"luna": "Luna", "flissa": "Flissa"}
    with pytest.raises(PrepError, match="'Lunas' matches no song.*Luna, Flissa"):
        core.match_song_folders(["Lunas"], titles)
    with pytest.raises(PrepError, match="'luna' and 'LUNA' are both for 'Luna'"):
        core.match_song_folders(["luna", "LUNA"], titles)


# ---------------------------------------------------------------- sections and song.json

def test_span_sections_are_relative_and_start_with_the_title():
    spans, _ = core.group_markers(markers(
        (100, "{ Song", "#D92E24"), (116, "Verse", "#5761c6"), (132, "Chorus", "nonsense"),
        (164, "}", None)), "P")
    sections = core.span_sections(spans[0], 64.0)
    assert sections == [
        {"name": "Song", "beat": 0.0, "color": "#d92e24"},
        {"name": "Verse", "beat": 16.0, "color": "#5761c6"},
        {"name": "Chorus", "beat": 32.0, "color": core.PALETTE[2]},
    ]


def test_sections_without_braces():
    spans, _ = core.group_markers(markers((0, "Intro", "#112233"), (16, "Verse", None)), "My Song")
    assert [s["name"] for s in core.span_sections(spans[0], 32.0)] == ["Intro", "Verse"]

    spans, _ = core.group_markers(markers((8, "Verse", None)), "My Song")
    sections = core.span_sections(spans[0], 32.0)
    assert [(s["name"], s["beat"]) for s in sections] == [("My Song", 0.0), ("Verse", 8.0)]

    spans, _ = core.group_markers([], "My Song")
    assert core.span_sections(spans[0], 0.0) == [
        {"name": "My Song", "beat": 0.0, "color": core.PALETTE[0]}]


def test_build_sections_filters_sorts_and_dedupes():
    sections = core.build_sections("T", [
        (40, "past the end", None), (8, "B", None), (-4, "negative", None),
        (4, "A", None), (8, "B again", "#abcdef"), (32, "at the end", None),
    ], length_beats=32.0)
    assert [(s["name"], s["beat"]) for s in sections] == [("T", 0.0), ("A", 4.0), ("B again", 8.0)]
    assert sections[2]["color"] == "#abcdef"
    assert len({s["color"] for s in sections}) == 3


def test_sections_from_file():
    data = [{"name": "Verse", "beat": 16}, {"name": "Intro", "beat": 0, "color": "#010203"}]
    expected = [{"name": "Intro", "beat": 0.0, "color": "#010203"},
                {"name": "Verse", "beat": 16.0, "color": core.PALETTE[1]}]
    assert core.sections_from_file(data, "T", 64.0) == expected
    assert core.sections_from_file({"sections": data}, "T", 64.0) == expected
    for bad in ("x", {"other": 1}, [{"name": "no beat"}], [3]):
        with pytest.raises(PrepError):
            core.sections_from_file(bad, "T", 64.0)


def test_build_song_matches_the_documented_shape():
    song = core.build_song("come-out-and-play", "Come Out And Play", 158, [4, 4], 512,
                           [{"name": "Intro", "beat": 0.0, "color": "#d92e24"}],
                           [{"name": "Drums", "role": "drums", "file": "drums.flac"}])
    assert list(song) == ["format", "id", "title", "bpm", "timeSignature", "lengthBeats",
                          "audioOffsetSeconds", "sections", "stems"]
    assert song["format"] == 1 and song["bpm"] == 158.0 and song["lengthBeats"] == 512.0
    assert song["timeSignature"] == [4, 4] and song["audioOffsetSeconds"] == 0.0
    assert isinstance(song["bpm"], float)

    with_program = core.build_song("x", "X", 120, [4, 4], 16, [], [], program_change=3)
    assert with_program["programChange"] == 3
    assert list(with_program)[-3:] == ["programChange", "sections", "stems"]


def test_build_setlist():
    assert core.build_setlist("niceto", "Niceto", ["a", "b"]) == {
        "format": 1, "id": "niceto", "name": "Niceto", "songs": ["a", "b"]}


# ---------------------------------------------------------------- export parsing

def test_parse_export():
    project = core.parse_export({
        "format": 1, "project": "Setlist Niceto", "bpm": 158.0, "timeSignature": [4, 4],
        "markers": [{"beat": 0.0, "name": "{ Come Out And Play", "color": "#d92e24"}],
        "futureKey": True,
    })
    assert (project.name, project.bpm, project.time_signature) == ("Setlist Niceto", 158.0, [4, 4])
    assert project.markers == [Marker(0.0, "{ Come Out And Play", "#d92e24")]


def test_parse_export_defaults_and_errors():
    project = core.parse_export({"bpm": 120}, fallback_name="from-file")
    assert (project.name, project.time_signature, project.markers) == ("from-file", [4, 4], [])
    for bad in ([], {}, {"bpm": 0}, {"bpm": "fast"}, {"bpm": 120, "timeSignature": [4]},
                {"bpm": 120, "markers": [{"name": "no beat"}]}):
        with pytest.raises(PrepError):
            core.parse_export(bad)


def test_missing_dependency_message_says_what_to_install():
    assert "pip install demucs" in str(core.MissingDependency("demucs", "Splitting"))
