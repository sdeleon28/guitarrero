"""End to end: synthesised stems + markers JSON through the `bitwig` command."""

import json
import os
import shutil
import subprocess
import sys

import pytest

np = pytest.importorskip("numpy")
sf = pytest.importorskip("soundfile")

from conftest import RATE, TOOLS, dominant_frequency, read_json, tone, write_audio  # noqa: E402
from guitarrero_prep.cli import main  # noqa: E402

BPM = 120.0  # 2 beats per second


def write_markers(path, markers, project="Setlist Niceto"):
    path.write_text(json.dumps({"format": 1, "project": project, "bpm": BPM,
                                "timeSignature": [4, 4], "markers": markers}), encoding="utf-8")
    return path


@pytest.fixture
def stems_dir(tmp_path):
    """A 10 s project bounce: songs at 1–5 s and 5–9 s when cut by the markers below."""
    folder = tmp_path / "bounce"
    silence = np.zeros(RATE, dtype="float32")
    # Drums: 220 Hz during the first song, 440 Hz during the second.
    write_audio(folder / "Drums.wav", np.concatenate([silence, tone(4, 220), tone(4, 440), silence]))
    # Bass plays only in the first song, and its bounce stops early; stereo, 24 bit.
    bass = np.concatenate([silence, tone(4, 110)])
    write_audio(folder / "Bass DI.wav", np.stack([bass, bass], axis=1), subtype="PCM_24")
    # Lead guitar enters half way through the second song and the file ends at 8 s.
    write_audio(folder / "lead_gtr.wav", np.concatenate([np.zeros(7 * RATE, dtype="float32"), tone(1, 880)]))
    write_audio(folder / "Silent Keys.wav", np.zeros(10 * RATE, dtype="float32"))
    (folder / "notes.txt").write_text("not audio")
    return folder


TWO_SONGS = [
    {"beat": 0.0, "name": "count-in", "color": "#111111"},
    {"beat": 2.0, "name": "{ Canción Nº 1", "color": "#d92e24"},
    {"beat": 6.0, "name": "Estrib 1", "color": "#5761c6"},
    {"beat": 10.0, "name": "}", "color": "#808080"},
    {"beat": 10.0, "name": "{ Self Esteem", "color": "#3aa655"},
    {"beat": 14.0, "name": "Solo"},
    {"beat": 18.0, "name": "}", "color": "#808080"},
]


def run_two_songs(tmp_path, library, stems_dir, *extra):
    markers = write_markers(tmp_path / "Setlist Niceto.json", TWO_SONGS)
    assert main(["bitwig", str(markers), "--stems", str(stems_dir), "--library", str(library), *extra]) == 0


def test_two_songs(tmp_path, library, stems_dir, capsys):
    run_two_songs(tmp_path, library, stems_dir)

    assert sorted(p.name for p in (library / "songs").iterdir()) == ["cancion-n-1", "self-esteem"]
    assert read_json(library / "setlists" / "setlist-niceto.json") == {
        "format": 1, "id": "setlist-niceto", "name": "Setlist Niceto",
        "songs": ["cancion-n-1", "self-esteem"]}

    first = read_json(library / "songs" / "cancion-n-1" / "song.json")
    assert first == {
        "format": 1, "id": "cancion-n-1", "title": "Canción Nº 1", "bpm": 120.0,
        "timeSignature": [4, 4], "lengthBeats": 8.0, "audioOffsetSeconds": 0.0,
        "sections": [{"name": "Canción Nº 1", "beat": 0.0, "color": "#d92e24"},
                     {"name": "Estrib 1", "beat": 4.0, "color": "#5761c6"}],
        "stems": [{"name": "Bass DI", "role": "bass", "file": "bass-di.flac", "color": "#2f6fe6"},
                  {"name": "Drums", "role": "drums", "file": "drums.flac", "color": "#3aa655"}],
    }
    second = read_json(library / "songs" / "self-esteem" / "song.json")
    assert second["lengthBeats"] == 8.0
    assert [(s["name"], s["beat"]) for s in second["sections"]] == [("Self Esteem", 0.0), ("Solo", 4.0)]
    assert second["sections"][0]["color"] == "#3aa655"
    # Bass and keys are silent in the second song; the guitar only exists there.
    assert second["stems"] == [{"name": "Drums", "role": "drums", "file": "drums.flac", "color": "#3aa655"},
                               {"name": "Lead Gtr", "role": "guitar", "file": "lead-gtr.flac", "color": "#e0352b"}]

    for song in (first, second):
        folder = library / "songs" / song["id"]
        assert sorted(p.name for p in folder.iterdir()) == sorted(
            ["song.json"] + [s["file"] for s in song["stems"]])
        for stem in song["stems"]:
            info = sf.info(str(folder / stem["file"]))
            assert (info.format, info.samplerate, info.frames) == ("FLAC", RATE, 4 * RATE)

    # Slices come from the right place on the timeline.
    drums_1, _ = sf.read(str(library / "songs" / "cancion-n-1" / "drums.flac"))
    drums_2, _ = sf.read(str(library / "songs" / "self-esteem" / "drums.flac"))
    assert dominant_frequency(drums_1, RATE) == pytest.approx(220, abs=1)
    assert dominant_frequency(drums_2, RATE) == pytest.approx(440, abs=1)
    assert abs(drums_1[0]) < 1e-3 and abs(drums_2[0]) < 0.07  # both tones start at phase 0
    # The guitar bounce ended a second early: padded with silence to the song length.
    guitar, _ = sf.read(str(library / "songs" / "self-esteem" / "lead-gtr.flac"))
    assert np.abs(guitar[: 2 * RATE]).max() == 0 and np.abs(guitar[3 * RATE:]).max() == 0
    assert np.abs(guitar[2 * RATE: 3 * RATE]).max() > 0.4
    # Channel count and bit depth follow the source.
    assert sf.info(str(library / "songs" / "cancion-n-1" / "bass-di.flac")).channels == 2
    assert sf.info(str(library / "songs" / "cancion-n-1" / "bass-di.flac")).subtype == "PCM_24"
    assert sf.info(str(library / "songs" / "cancion-n-1" / "drums.flac")).subtype == "PCM_16"

    assert "Silent Keys.wav" in capsys.readouterr().out


def test_no_braces_is_one_song_to_the_end_of_the_audio(tmp_path, library, stems_dir):
    markers = write_markers(tmp_path / "export.json", [
        {"beat": 0.0, "name": "Intro", "color": "#d92e24"},
        {"beat": 8.0, "name": "Verse"},
        {"beat": 64.0, "name": "past the end of the audio"},
    ], project="Mi Canción")
    assert main(["bitwig", str(markers), "--stems", str(stems_dir), "--library", str(library),
                 "--setlist", "ignored"]) == 0

    assert [p.name for p in (library / "songs").iterdir()] == ["mi-cancion"]
    assert not (library / "setlists").exists()
    song = read_json(library / "songs" / "mi-cancion" / "song.json")
    assert song["title"] == "Mi Canción"
    assert song["lengthBeats"] == 20.0  # the longest stem is 10 s
    assert [(s["name"], s["beat"]) for s in song["sections"]] == [("Intro", 0.0), ("Verse", 8.0)]
    assert [s["file"] for s in song["stems"]] == ["bass-di.flac", "drums.flac", "lead-gtr.flac"]
    for stem in song["stems"]:
        info = sf.info(str(library / "songs" / "mi-cancion" / stem["file"]))
        assert (info.samplerate, info.frames) == (RATE, 10 * RATE)


def test_markers_only(tmp_path, library):
    markers = write_markers(tmp_path / "a.json", TWO_SONGS)
    assert main(["bitwig", str(markers), "--library", str(library), "--setlist", "Niceto 2026/11"]) == 0
    song = read_json(library / "songs" / "self-esteem" / "song.json")
    assert song["stems"] == [] and song["lengthBeats"] == 8.0
    assert read_json(library / "setlists" / "niceto-2026-11.json")["name"] == "Niceto 2026/11"

    plain = write_markers(tmp_path / "b.json", [{"beat": 4.0, "name": "Verse"},
                                                {"beat": 12.0, "name": "Outro"}], project="Jam")
    assert main(["bitwig", str(plain), "--library", str(library)]) == 0
    jam = read_json(library / "songs" / "jam" / "song.json")
    assert jam["lengthBeats"] == 12.0  # no audio: runs to the last marker
    assert [(s["name"], s["beat"]) for s in jam["sections"]] == [("Jam", 0.0), ("Verse", 4.0)]


def test_markers_only_reimport_keeps_existing_audio(tmp_path, library, stems_dir):
    run_two_songs(tmp_path, library, stems_dir)
    before = read_json(library / "songs" / "cancion-n-1" / "song.json")
    renamed = [dict(m, name="Puente") if m["name"] == "Estrib 1" else m for m in TWO_SONGS]
    markers = write_markers(tmp_path / "Setlist Niceto.json", renamed)
    assert main(["bitwig", str(markers), "--library", str(library)]) == 0
    after = read_json(library / "songs" / "cancion-n-1" / "song.json")
    assert after["sections"][1]["name"] == "Puente"
    assert after["stems"] == before["stems"]
    assert (library / "songs" / "cancion-n-1" / "drums.flac").is_file()


@pytest.fixture
def song_folders(tmp_path):
    """A folder per song, each bounced from its { marker at the tempo its tempo.txt says."""
    folder = tmp_path / "per-song"
    # Eight beats at 80 bpm are 6 s. The bass bounce stops early.
    write_audio(folder / "CANCION N 1" / "Drums.wav", tone(6, 220))
    write_audio(folder / "CANCION N 1" / "Bass DI.wav", tone(5, 110))
    write_audio(folder / "CANCION N 1" / "Silent Keys.wav", np.zeros(6 * RATE, dtype="float32"))
    (folder / "CANCION N 1" / "tempo.txt").write_text("80\n")
    # Eight beats at 160 bpm are 3 s; the bounce rings out for a quarter of a second more.
    write_audio(folder / "self esteem" / "Drums.wav", tone(3.25, 440))
    (folder / "self esteem" / "tempo.txt").write_text("160,0 bpm\n")
    (folder / "self esteem" / "notes.txt").write_text("not audio")
    (folder / ".hidden").mkdir()
    (folder / "midi").mkdir()      # the clips that launch the songs, written by the midi command
    (folder / "midi" / "CANCION N 1.mid").write_bytes(b"MThd")
    return folder


def test_a_folder_per_song_takes_each_tempo_from_its_tempo_file(tmp_path, library, song_folders, capsys):
    run_two_songs(tmp_path, library, song_folders)

    first = read_json(library / "songs" / "cancion-n-1" / "song.json")
    assert (first["bpm"], first["lengthBeats"], first["audioOffsetSeconds"]) == (80.0, 8.0, 0.0)
    assert [(s["name"], s["beat"]) for s in first["sections"]] == [("Canción Nº 1", 0.0), ("Estrib 1", 4.0)]
    assert first["stems"] == [{"name": "Bass DI", "role": "bass", "file": "bass-di.flac", "color": "#2f6fe6"},
                              {"name": "Drums", "role": "drums", "file": "drums.flac", "color": "#3aa655"}]
    second = read_json(library / "songs" / "self-esteem" / "song.json")
    assert (second["bpm"], second["lengthBeats"]) == (160.0, 8.0)
    assert second["stems"] == [{"name": "Drums", "role": "drums", "file": "drums.flac", "color": "#3aa655"}]

    # Each song holds its own bounce whole, from its first frame; a short stem is padded.
    for song_id, seconds, frequency in (("cancion-n-1", 6, 220), ("self-esteem", 3.25, 440)):
        drums, rate = sf.read(str(library / "songs" / song_id / "drums.flac"))
        assert (rate, len(drums)) == (RATE, int(seconds * RATE))
        assert dominant_frequency(drums, RATE) == pytest.approx(frequency, abs=1)
    bass, _ = sf.read(str(library / "songs" / "cancion-n-1" / "bass-di.flac"))
    assert len(bass) == 6 * RATE and np.abs(bass[5 * RATE:]).max() == 0

    assert read_json(library / "setlists" / "setlist-niceto.json")["songs"] == ["cancion-n-1", "self-esteem"]
    out = capsys.readouterr().out
    assert "Silent Keys.wav" in out and "80 bpm" in out and "160 bpm" in out
    assert "warning" not in out


def test_a_tempo_that_does_not_fit_the_length_of_the_stems_is_pointed_out(
        tmp_path, library, song_folders, capsys):
    (song_folders / "self esteem" / "tempo.txt").write_text("106")  # meant 160
    run_two_songs(tmp_path, library, song_folders)
    assert read_json(library / "songs" / "self-esteem" / "song.json")["bpm"] == 106.0
    out = capsys.readouterr().out
    assert "warning: 'Self Esteem' lasts 5 s at 106 bpm but its stems last 3 s" in out
    assert "'Canción Nº 1' lasts" not in out


def test_a_song_without_a_folder_is_skipped(tmp_path, library, song_folders, capsys):
    shutil.rmtree(song_folders / "self esteem")
    run_two_songs(tmp_path, library, song_folders)

    assert [p.name for p in (library / "songs").iterdir()] == ["cancion-n-1"]
    assert read_json(library / "setlists" / "setlist-niceto.json")["songs"] == ["cancion-n-1"]
    out = capsys.readouterr().out
    assert "self-esteem: skipped, no folder of stems for 'Self Esteem'" in out
    assert "setlist setlist-niceto: 1 songs" in out


def test_a_skipped_song_already_in_the_library_is_left_as_it_is(tmp_path, library, song_folders):
    run_two_songs(tmp_path, library, song_folders)
    before = snapshot(library / "songs" / "self-esteem")
    shutil.rmtree(song_folders / "self esteem")
    (song_folders / "CANCION N 1" / "tempo.txt").write_text("84")
    renamed = [dict(m, name="Puente") if m["name"] in ("Estrib 1", "Solo") else m for m in TWO_SONGS]
    markers = write_markers(tmp_path / "Setlist Niceto.json", renamed)
    assert main(["bitwig", str(markers), "--stems", str(song_folders), "--library", str(library),
                 "--replace-setlist"]) == 0

    first = read_json(library / "songs" / "cancion-n-1" / "song.json")
    assert first["bpm"] == 84.0 and first["sections"][1]["name"] == "Puente"
    assert snapshot(library / "songs" / "self-esteem") == before
    # It is still a song of this project, so a setlist written now has it in its place.
    assert read_json(library / "setlists" / "setlist-niceto.json")["songs"] == ["cancion-n-1", "self-esteem"]


def test_markers_only_reimport_keeps_the_tempo_of_the_audio(tmp_path, library, song_folders):
    run_two_songs(tmp_path, library, song_folders)
    markers = write_markers(tmp_path / "Setlist Niceto.json", TWO_SONGS)
    assert main(["bitwig", str(markers), "--library", str(library)]) == 0  # the export says 120 bpm
    assert read_json(library / "songs" / "cancion-n-1" / "song.json")["bpm"] == 80.0
    assert read_json(library / "songs" / "self-esteem" / "song.json")["bpm"] == 160.0


def test_a_song_is_launched_by_the_note_its_title_starts_with(tmp_path, library, capsys):
    markers = write_markers(tmp_path / "rocio.json", [
        {"beat": 0.0, "name": "{ 01-TA-INCENDIAO"}, {"beat": 8.0, "name": "}"},
        {"beat": 8.0, "name": "{ 09-DESTELLO"}, {"beat": 16.0, "name": "}"},
        {"beat": 16.0, "name": "{ Bises"}, {"beat": 24.0, "name": "}"},
    ], project="rocio")
    assert main(["bitwig", str(markers), "--library", str(library)]) == 0

    assert read_json(library / "songs" / "01-ta-incendiao" / "song.json")["programChange"] == 1
    assert read_json(library / "songs" / "09-destello" / "song.json")["programChange"] == 9
    assert "programChange" not in read_json(library / "songs" / "bises" / "song.json")
    out = capsys.readouterr().out
    assert "09-destello: 120 bpm, note 9, 8 beats" in out
    assert "bises: 120 bpm, 8 beats" in out


def test_song_folders_that_cannot_be_used_are_refused_before_anything_is_written(
        tmp_path, library, song_folders, capsys):
    markers = write_markers(tmp_path / "Setlist Niceto.json", TWO_SONGS)
    command = ["bitwig", str(markers), "--stems", str(song_folders), "--library", str(library)]

    (song_folders / "Selv Esteem").mkdir()
    assert main(command) == 1
    assert "'Selv Esteem' matches no song" in capsys.readouterr().err
    (song_folders / "Selv Esteem").rmdir()

    write_audio(song_folders / "Whole Timeline.wav", tone(1, 220))
    assert main(command) == 1
    assert "both audio files and folders" in capsys.readouterr().err
    (song_folders / "Whole Timeline.wav").unlink()

    plain = write_markers(tmp_path / "plain.json", [{"beat": 4.0, "name": "Verse"}], project="Jam")
    assert main(["bitwig", str(plain), "--stems", str(song_folders), "--library", str(library)]) == 1
    assert "{ }" in capsys.readouterr().err

    tempo = song_folders / "self esteem" / "tempo.txt"
    tempo.write_text("allegro")
    assert main(command) == 1
    assert "tempo.txt does not hold a tempo" in capsys.readouterr().err
    tempo.unlink()
    assert main(command) == 1
    assert "self esteem has no tempo.txt" in capsys.readouterr().err

    (song_folders / "self esteem" / "Drums.wav").unlink()
    assert main(command) == 1
    assert "no audio files in" in capsys.readouterr().err
    assert not library.exists()


def test_one_song_is_imported_alone_without_reading_the_stems_of_the_others(
        tmp_path, library, song_folders, capsys):
    markers = write_markers(tmp_path / "Setlist Niceto.json", TWO_SONGS)
    command = ["bitwig", str(markers), "--stems", str(song_folders), "--library", str(library)]

    # The other song's folder is in no state to be imported, and a stray folder sits beside them.
    (song_folders / "CANCION N 1" / "tempo.txt").unlink()
    (song_folders / "CANCION N 1" / "Drums.wav").write_bytes(b"still downloading")
    (song_folders / "old takes").mkdir()

    assert main(command + ["--song", "SELF-ESTEEM"]) == 0
    assert [p.name for p in (library / "songs").iterdir()] == ["self-esteem"]
    song = read_json(library / "songs" / "self-esteem" / "song.json")
    assert (song["bpm"], song["lengthBeats"]) == (160.0, 8.0)
    assert (library / "songs" / "self-esteem" / "drums.flac").is_file()
    assert read_json(library / "setlists" / "setlist-niceto.json")["songs"] == ["self-esteem"]
    out = capsys.readouterr().out
    assert "importing only Self Esteem" in out and "cancion-n-1" not in out

    # The other song, once its stems are there, comes in by itself and leaves the first as it is.
    before = snapshot(library / "songs" / "self-esteem")
    write_audio(song_folders / "CANCION N 1" / "Drums.wav", tone(6, 220))
    (song_folders / "CANCION N 1" / "tempo.txt").write_text("80")
    shutil.rmtree(song_folders / "self esteem")
    assert main(command + ["--song", "Canción Nº 1", "--replace-setlist"]) == 0
    assert read_json(library / "songs" / "cancion-n-1" / "song.json")["bpm"] == 80.0
    assert snapshot(library / "songs" / "self-esteem") == before
    assert read_json(library / "setlists" / "setlist-niceto.json")["songs"] == ["cancion-n-1", "self-esteem"]


def test_a_song_asked_for_by_name_has_to_be_in_the_project_and_have_its_stems(
        tmp_path, library, song_folders, stems_dir, capsys):
    markers = write_markers(tmp_path / "Setlist Niceto.json", TWO_SONGS)
    command = ["bitwig", str(markers), "--stems", str(song_folders), "--library", str(library)]

    assert main(command + ["--song", "Selv Esteem"]) == 1
    assert "the project has no song 'Selv Esteem'; its songs are: Canción Nº 1, Self Esteem" \
        in capsys.readouterr().err

    shutil.rmtree(song_folders / "self esteem")
    assert main(command + ["--song", "Self Esteem"]) == 1
    assert "has no folder of stems for 'Self Esteem'" in capsys.readouterr().err
    assert not library.exists()

    # Bounces of the whole timeline are cut to that song alone, and no stems bring its structure alone.
    assert main(["bitwig", str(markers), "--stems", str(stems_dir), "--library", str(library),
                 "--song", "Self Esteem", "--song", "self esteem"]) == 0
    assert [p.name for p in (library / "songs").iterdir()] == ["self-esteem"]
    renamed = [dict(m, name="Puente") if m["name"] == "Solo" else m for m in TWO_SONGS]
    markers = write_markers(tmp_path / "Setlist Niceto.json", renamed)
    assert main(["bitwig", str(markers), "--library", str(library), "--song", "Self Esteem"]) == 0
    assert [p.name for p in (library / "songs").iterdir()] == ["self-esteem"]
    song = read_json(library / "songs" / "self-esteem" / "song.json")
    assert song["sections"][1]["name"] == "Puente" and len(song["stems"]) == 2


def test_colliding_titles_get_distinct_ids(tmp_path, library):
    markers = write_markers(tmp_path / "a.json", [
        {"beat": 0, "name": "{ Jam"}, {"beat": 8, "name": "}"},
        {"beat": 8, "name": "{ JAM!"}, {"beat": 16, "name": "}"},
    ])
    assert main(["bitwig", str(markers), "--library", str(library)]) == 0
    assert read_json(library / "setlists" / "setlist-niceto.json")["songs"] == ["jam", "jam-2"]
    assert read_json(library / "songs" / "jam-2" / "song.json")["title"] == "JAM!"


def snapshot(root):
    return {str(p.relative_to(root)): (p.stat().st_mtime_ns, p.read_bytes())
            for p in sorted(root.rglob("*")) if p.is_file()}


def test_reimport_replaces_song_but_not_other_files(tmp_path, library, stems_dir):
    run_two_songs(tmp_path, library, stems_dir)
    folder = library / "songs" / "cancion-n-1"
    (folder / "user.json").write_text('{"tone": "mine"}')
    (folder / "notes.txt").write_text("keep me")
    (folder / "old-stem.flac").write_bytes(b"stale")
    user_before = (folder / "user.json").stat().st_mtime_ns

    (stems_dir / "Bass DI.wav").unlink()
    run_two_songs(tmp_path, library, stems_dir)

    assert sorted(p.name for p in folder.iterdir()) == ["drums.flac", "notes.txt", "song.json", "user.json"]
    assert (folder / "user.json").read_text() == '{"tone": "mine"}'
    assert (folder / "user.json").stat().st_mtime_ns == user_before
    assert [s["file"] for s in read_json(folder / "song.json")["stems"]] == ["drums.flac"]
    assert not list(library.rglob("*.tmp"))


def test_identical_reimport_touches_nothing(tmp_path, library, stems_dir, capsys):
    run_two_songs(tmp_path, library, stems_dir)
    before = snapshot(library)
    for path in library.rglob("*"):  # make any rewrite show up as a newer mtime
        if path.is_file():
            os.utime(path, ns=(1_000_000_000, 1_000_000_000))
    capsys.readouterr()
    run_two_songs(tmp_path, library, stems_dir)
    after = snapshot(library)
    assert after.keys() == before.keys()
    for name, (mtime, content) in after.items():
        assert mtime == 1_000_000_000, f"{name} was rewritten"
        assert content == before[name][1]
    assert "(unchanged)" in capsys.readouterr().out


def files_of(root):
    return sorted(str(p.relative_to(root)) for p in root.rglob("*") if p.is_file())


def test_running_again_with_song_folders_duplicates_nothing(tmp_path, library, song_folders, capsys):
    run_two_songs(tmp_path, library, song_folders)
    expected = ["setlists/setlist-niceto.json",
                "songs/cancion-n-1/bass-di.flac", "songs/cancion-n-1/drums.flac",
                "songs/cancion-n-1/song.json",
                "songs/self-esteem/drums.flac", "songs/self-esteem/song.json"]
    assert files_of(library) == expected
    before = snapshot(library)
    for path in library.rglob("*"):  # make any rewrite show up as a newer mtime
        if path.is_file():
            os.utime(path, ns=(1_000_000_000, 1_000_000_000))
    capsys.readouterr()

    # The same bounces again, the setlist kept and then rewritten: not a byte changes.
    run_two_songs(tmp_path, library, song_folders)
    run_two_songs(tmp_path, library, song_folders, "--replace-setlist")
    after = snapshot(library)
    assert sorted(after) == expected
    for name, (mtime, content) in after.items():
        assert mtime == 1_000_000_000, f"{name} was rewritten"
        assert content == before[name][1]
    assert capsys.readouterr().out.count("(unchanged)") == 5  # two songs twice, the setlist once

    # One song bounced again by itself, under another spelling of its name and with other stems.
    shutil.rmtree(song_folders / "self esteem")
    (song_folders / "CANCION N 1").rename(song_folders / "Canción Nº 1")
    (song_folders / "Canción Nº 1" / "Bass DI.wav").rename(song_folders / "Canción Nº 1" / "Bass Amp.wav")
    run_two_songs(tmp_path, library, song_folders, "--replace-setlist")
    assert files_of(library) == [name.replace("bass-di", "bass-amp") for name in expected]
    assert read_json(library / "setlists" / "setlist-niceto.json")["songs"] == ["cancion-n-1", "self-esteem"]
    song = read_json(library / "songs" / "cancion-n-1" / "song.json")
    assert [s["file"] for s in song["stems"]] == ["bass-amp.flac", "drums.flac"]


def test_existing_setlist_is_kept_unless_replace_is_asked(tmp_path, library, stems_dir, capsys):
    run_two_songs(tmp_path, library, stems_dir)
    setlist = library / "setlists" / "setlist-niceto.json"
    edited = {"format": 1, "id": "setlist-niceto", "name": "Edited in the app", "songs": ["self-esteem"],
              "levels": {"guitars": 0.5, "backing": 0.8}}
    setlist.write_text(json.dumps(edited))
    capsys.readouterr()

    run_two_songs(tmp_path, library, stems_dir)
    assert read_json(setlist) == edited
    out = capsys.readouterr().out
    assert "already exists" in out and "--replace-setlist" in out

    run_two_songs(tmp_path, library, stems_dir, "--replace-setlist")
    assert read_json(setlist)["songs"] == ["cancion-n-1", "self-esteem"]
    assert read_json(setlist)["name"] == "Setlist Niceto"
    assert read_json(setlist)["levels"] == {"guitars": 0.5, "backing": 0.8}     # set in the app, kept


@pytest.mark.skipif(shutil.which("ffmpeg") is None, reason="ffmpeg not installed")
def test_stems_with_another_sample_rate_are_resampled(tmp_path, library, stems_dir, capsys):
    write_audio(stems_dir / "Vox.wav", tone(10, 330, rate=22050), rate=22050)
    run_two_songs(tmp_path, library, stems_dir)
    out = capsys.readouterr().out
    assert "resampling Vox.wav from 22050 Hz to 44100 Hz" in out
    info = sf.info(str(library / "songs" / "self-esteem" / "vox.flac"))
    assert (info.samplerate, info.frames) == (RATE, 4 * RATE)
    data, _ = sf.read(str(library / "songs" / "self-esteem" / "vox.flac"))
    assert dominant_frequency(data, RATE) == pytest.approx(330, abs=1)


@pytest.mark.skipif(shutil.which("ffmpeg") is None, reason="ffmpeg not installed")
def test_formats_soundfile_cannot_read_go_through_ffmpeg(tmp_path, library):
    stems = tmp_path / "stems"
    source = write_audio(stems / "Guitar.wav", tone(4, 330))
    subprocess.run(["ffmpeg", "-v", "error", "-i", str(source), "-c:a", "aac", str(stems / "Guitar.m4a")],
                   check=True)
    source.unlink()
    markers = write_markers(tmp_path / "a.json", [{"beat": 0, "name": "{ One"}, {"beat": 4, "name": "}"}])
    assert main(["bitwig", str(markers), "--stems", str(stems), "--library", str(library)]) == 0
    song = read_json(library / "songs" / "one" / "song.json")
    assert song["stems"] == [{"name": "Guitar", "role": "guitar", "file": "guitar.flac", "color": "#e0352b"}]
    assert sf.info(str(library / "songs" / "one" / "guitar.flac")).frames == 2 * RATE


def test_errors_are_reported_without_traceback(tmp_path, library, capsys):
    assert main(["bitwig", str(tmp_path / "missing.json"), "--library", str(library)]) == 1
    assert "cannot read" in capsys.readouterr().err
    bad = tmp_path / "bad.json"
    bad.write_text('{"markers": []}')
    assert main(["bitwig", str(bad), "--library", str(library)]) == 1
    assert "bpm" in capsys.readouterr().err
    empty = tmp_path / "empty"
    empty.mkdir()
    good = write_markers(tmp_path / "good.json", TWO_SONGS)
    assert main(["bitwig", str(good), "--stems", str(empty), "--library", str(library)]) == 1
    assert "no audio files" in capsys.readouterr().err
    assert not library.exists()


def test_list_and_module_entry_point(tmp_path, library, stems_dir):
    run_two_songs(tmp_path, library, stems_dir)
    result = subprocess.run([sys.executable, "-m", "guitarrero_prep", "list", "--library", str(library)],
                            cwd=TOOLS, capture_output=True, text=True)
    assert result.returncode == 0, result.stderr
    assert "Songs (2):" in result.stdout and "Setlists (1):" in result.stdout
    assert "cancion-n-1  Canción Nº 1  [120 bpm, 0:04, 2 sections, 2 stems]" in result.stdout
    assert "setlist-niceto  Setlist Niceto: cancion-n-1, self-esteem" in result.stdout

    result = subprocess.run([sys.executable, "-m", "guitarrero_prep", "--help"],
                            cwd=TOOLS, capture_output=True, text=True)
    assert result.returncode == 0
    for command in ("bitwig", "stems", "split", "list"):
        assert command in result.stdout
    assert "serve" not in result.stdout
