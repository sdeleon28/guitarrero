"""Re-importing a song with bars added or taken away at its start moves what was recorded on it."""

import json

import pytest

np = pytest.importorskip("numpy")
sf = pytest.importorskip("soundfile")

from conftest import RATE, read_json, write_audio  # noqa: E402
from guitarrero_prep import shift  # noqa: E402
from guitarrero_prep.cli import main  # noqa: E402
from guitarrero_prep.core import PrepError  # noqa: E402


def sections(*pairs):
    return [{"name": name, "beat": float(beat)} for name, beat in pairs]


OLD = sections(("01-SONG", 0), ("intro", 8), ("verso", 24), ("estrib", 56), ("verso", 88))
NEW = sections(("01-SONG", 0), ("introshow", 8), ("intro", 80), ("verso", 96), ("estrib", 128),
               ("verso", 160))


def test_a_song_that_gained_bars_in_front_moved_by_as_many_beats():
    assert shift.find_shift(OLD, NEW) == (72.0, 8.0)
    assert shift.find_shift(OLD, OLD) is None


def test_sections_that_moved_unevenly_are_left_to_an_anchor():
    longer_verse = sections(("01-SONG", 0), ("intro", 8), ("verso", 24), ("estrib", 64), ("verso", 96))
    assert shift.find_shift(OLD, longer_verse) is None
    assert shift.moved_unevenly(OLD, longer_verse)
    assert shift.find_shift(OLD, longer_verse, anchor="estrib") == (8.0, 56.0)
    with pytest.raises(PrepError, match="no section 'solo'"):
        shift.find_shift(OLD, NEW, anchor="solo")


def test_switches_move_but_the_tone_the_song_starts_with_still_starts_it():
    switches = [{"beat": 0.0, "slot": 1}, {"beat": 8.0, "slot": 0}, {"beat": 152.0, "slot": -1}]
    assert shift.shift_switches(switches, 72) == [
        {"beat": 0.0, "slot": 1}, {"beat": 80.0, "slot": 0}, {"beat": 224.0, "slot": -1}]
    # Bars taken away leave the tone that was live where the song now starts.
    assert shift.shift_switches(switches, -16) == [{"beat": 0.0, "slot": 0}, {"beat": 136.0, "slot": -1}]


def test_points_move_and_a_value_set_at_the_start_holds_across_the_new_bars():
    assert shift.shift_points([[0.0, 0.5], [16.0, 1.0]], 8) == [[0.0, 0.5], [8.0, 0.5], [24.0, 1.0]]
    assert shift.shift_points([[4.0, 0.2]], 8) == [[12.0, 0.2]]
    # Cut through a ramp, the lane starts where the ramp had got to.
    assert shift.shift_points([[0.0, 0.0], [16.0, 1.0]], -4) == [[0.0, 0.25], [12.0, 1.0]]


def test_user_json_moves_everything_placed_on_beats_and_keeps_the_rest():
    user = {
        "format": 1, "programChange": 3,
        "slots": [{"tone": "clean", "fader": 0.8}],
        "switches": [{"beat": 0.0, "slot": 0}, {"beat": 24.0, "slot": 1}],
        "automation": [{"slot": 1, "param": "delay.mix", "points": [[24.0, 0.0], [32.0, 0.4]]}],
        "volume": [[8.0, 1.0]],
        "stems": {"drums.flac": {"gain": 0.8, "mute": False}},
        "structure": {"lengthBeats": 128.0,
                      "sections": sections(("01-SONG", 0), ("intro", 8), ("verso", 24), ("verso", 40))},
        "future": {"kept": True},
    }
    moved = shift.shift_user(user, 72, 8.0, NEW)
    assert moved["switches"] == [{"beat": 0.0, "slot": 0}, {"beat": 96.0, "slot": 1}]
    assert moved["automation"][0]["points"] == [[96.0, 0.0], [104.0, 0.4]]
    assert moved["volume"] == [[80.0, 1.0]]
    # The new song's sections in front of the intro, the player's own from there.
    assert moved["structure"] == {"lengthBeats": 200.0, "sections": sections(
        ("01-SONG", 0), ("introshow", 8), ("intro", 80), ("verso", 96), ("verso", 112))}
    for key in ("format", "programChange", "slots", "stems", "future"):
        assert moved[key] == user[key]


def test_loops_move_and_those_cut_off_are_dropped():
    takes = {"format": 1, "nextGroup": 3, "groups": [
        {"id": "loop-1", "start": 0.0, "end": 8.0, "takes": ["loop-1-1.flac"], "comp": [[0.0, 8.0, 0]]},
        {"id": "loop-2", "start": 32.0, "end": 48.0, "takes": ["loop-2-1.flac", "loop-2-2.flac"],
         "comp": [[32.0, 40.0, 1], [40.0, 48.0, 0]]}]}
    later, dropped = shift.shift_takes(takes, 72)
    assert dropped == [] and later["nextGroup"] == 3
    assert later["groups"][1] == {"id": "loop-2", "start": 104.0, "end": 120.0,
                                  "takes": ["loop-2-1.flac", "loop-2-2.flac"],
                                  "comp": [[104.0, 112.0, 1], [112.0, 120.0, 0]]}
    earlier, dropped = shift.shift_takes(takes, -4)
    assert dropped == ["loop-1-1.flac"] and [g["id"] for g in earlier["groups"]] == ["loop-2"]


def test_a_recording_gets_exact_silence_in_front_and_its_samples_untouched(tmp_path):
    take = np.random.default_rng(1).uniform(-0.9, 0.9, RATE).astype("float32")
    path = write_audio(tmp_path / "guitar.flac", take, subtype="PCM_24")
    before, _ = sf.read(str(path), dtype="int32")
    shift.shift_audio(path, 1.5)
    after, rate = sf.read(str(path), dtype="int32")
    assert rate == RATE and sf.info(str(path)).subtype == "PCM_24"
    assert len(after) == int(1.5 * RATE) + len(before)
    assert not after[:int(1.5 * RATE)].any()
    assert np.array_equal(after[int(1.5 * RATE):], before)
    shift.shift_audio(path, -1.5)
    assert np.array_equal(sf.read(str(path), dtype="int32")[0], before)


def markers(path, song_markers):
    path.write_text(json.dumps({"format": 1, "project": "rocio", "bpm": 120.0, "timeSignature": [4, 4],
                                "markers": song_markers}), encoding="utf-8")
    return path


BEFORE = [{"beat": 0.0, "name": "{ 01-SONG"}, {"beat": 8.0, "name": "intro"},
          {"beat": 24.0, "name": "verso"}, {"beat": 40.0, "name": "}"}]
WITH_SHOW_INTRO = [{"beat": 0.0, "name": "{ 01-SONG"}, {"beat": 8.0, "name": "introshow"},
                   {"beat": 16.0, "name": "intro"}, {"beat": 32.0, "name": "verso"},
                   {"beat": 48.0, "name": "}"}]


def test_reimporting_with_an_intro_added_moves_the_reference_take_and_the_tones(tmp_path, library, capsys):
    export = markers(tmp_path / "rocio.json", BEFORE)
    assert main(["bitwig", str(export), "--library", str(library)]) == 0
    folder = library / "songs" / "01-song"
    take = np.random.default_rng(2).uniform(-0.5, 0.5, 20 * RATE).astype("float32")  # 40 beats at 120 bpm
    write_audio(folder / "takes" / "guitar.flac", take, subtype="PCM_24")
    recorded, _ = sf.read(str(folder / "takes" / "guitar.flac"), dtype="int32")
    (folder / "user.json").write_text(json.dumps({
        "format": 1, "slots": [{"tone": "a"}, {"tone": "b"}],
        "switches": [{"beat": 0.0, "slot": 1}, {"beat": 8.0, "slot": 0}]}))

    markers(export, WITH_SHOW_INTRO)
    assert main(["bitwig", str(export), "--library", str(library)]) == 0

    # The intro starts 8 beats (4 s) later, and so does everything recorded against it.
    padded, _ = sf.read(str(folder / "takes" / "guitar.flac"), dtype="int32")
    assert len(padded) == len(recorded) + 4 * RATE
    assert not padded[:4 * RATE].any() and np.array_equal(padded[4 * RATE:], recorded)
    assert read_json(folder / "user.json")["switches"] == [{"beat": 0.0, "slot": 1}, {"beat": 16.0, "slot": 0}]
    assert "moved its takes, tones and automation 8 beats later" in capsys.readouterr().out

    # Importing the same markers again moves nothing more.
    assert main(["bitwig", str(export), "--library", str(library)]) == 0
    assert np.array_equal(sf.read(str(folder / "takes" / "guitar.flac"), dtype="int32")[0], padded)
    assert "moved its takes" not in capsys.readouterr().out


def test_sections_moved_unevenly_leave_the_takes_where_they_were(tmp_path, library, capsys):
    export = markers(tmp_path / "rocio.json", BEFORE)
    assert main(["bitwig", str(export), "--library", str(library)]) == 0
    folder = library / "songs" / "01-song"
    (folder / "user.json").write_text(json.dumps({"format": 1, "switches": [{"beat": 24.0, "slot": 1}]}))

    longer_intro = [dict(m, beat=m["beat"] + 8) if m["beat"] >= 24 else m for m in BEFORE]
    markers(export, longer_intro)
    assert main(["bitwig", str(export), "--library", str(library)]) == 0
    assert read_json(folder / "user.json")["switches"] == [{"beat": 24.0, "slot": 1}]
    assert "warning: the sections of '01-SONG' moved by different numbers of beats" in capsys.readouterr().out

    # Named, the section that moved says how far.
    markers(export, BEFORE)
    assert main(["bitwig", str(export), "--library", str(library)]) == 0
    markers(export, longer_intro)
    assert main(["bitwig", str(export), "--library", str(library), "--anchor", "verso"]) == 0
    assert read_json(folder / "user.json")["switches"] == [{"beat": 32.0, "slot": 1}]
