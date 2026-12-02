"""The clips that launch songs from the master session. Standard library only."""

import struct

import pytest

from guitarrero_prep import midi
from guitarrero_prep.__main__ import main
from guitarrero_prep.core import PrepError


def read_clip(data: bytes):
    """(ticks per beat, [(tick, event bytes)]) of a format 0 file, enough to check what midi writes."""
    assert data[:4] == b"MThd"
    length, fmt, tracks, ticks = struct.unpack(">IHHH", data[4:14])
    assert (length, fmt, tracks) == (6, 0, 1)
    assert data[14:18] == b"MTrk"
    (size,) = struct.unpack(">I", data[18:22])
    body, events, pos, tick = data[22:], [], 0, 0
    assert len(body) == size

    def var_len():
        nonlocal pos
        value = 0
        while True:
            byte = body[pos]
            pos += 1
            value = (value << 7) | (byte & 0x7F)
            if byte < 0x80:
                return value

    while pos < len(body):
        tick += var_len()
        start = pos
        if body[pos] == 0xFF:
            pos += 2
            length = var_len()
            pos += length
        else:
            pos += 3
        events.append((tick, body[start:pos]))
    return ticks, events


def test_a_clip_is_a_bar_holding_one_short_note_of_the_song_number_on_channel_16():
    ticks, events = read_clip(midi.launch_clip("09-DESTELLO", 9, 85))
    notes = [(tick, e) for tick, e in events if e[0] != 0xFF]
    assert notes == [(0, bytes([0x9F, 9, 127])), (ticks // 8, bytes([0x8F, 9, 0]))]

    meta = {e[1]: (tick, e[3:]) for tick, e in events if e[0] == 0xFF}
    assert meta[0x03] == (0, b"09-DESTELLO")
    assert meta[0x51] == (0, round(60_000_000 / 85).to_bytes(3, "big"))
    assert meta[0x2F] == (4 * ticks, b"")              # ends a bar in, to be easy to grab
    assert events[-1][1] == b"\xff\x2f\x00"


def test_another_channel_can_be_chosen_and_numbers_out_of_range_are_refused():
    _, events = read_clip(midi.launch_clip("x", 3, 120, channel=1))
    assert [e[0] for _, e in events if e[0] != 0xFF] == [0x90, 0x80]
    for note, channel in ((0, 16), (128, 16), (3, 0), (3, 17)):
        with pytest.raises(PrepError):
            midi.launch_clip("x", note, 120, channel)


def test_every_numbered_song_folder_gets_its_clip_in_the_project_midi_folder(tmp_path, capsys):
    project = tmp_path / "rocio"
    for name, tempo in (("01-TA-INCENDIAO", "85"), ("10-EXTRAÑO", "92,5 bpm"), ("Bises", "100")):
        (project / name).mkdir(parents=True)
        (project / name / "tempo.txt").write_text(tempo)
    (project / "notes.txt").write_text("not a song")

    assert main(["midi", str(project)]) == 0
    assert sorted(p.name for p in (project / "midi").iterdir()) == ["01-TA-INCENDIAO.mid", "10-EXTRAÑO.mid"]
    _, events = read_clip((project / "midi" / "10-EXTRAÑO.mid").read_bytes())
    assert events[3][1] == bytes([0x9F, 10, 127])
    out = capsys.readouterr().out
    assert "Bises: skipped" in out and "note 10, channel 16, 92.5 bpm" in out

    # Run again, the midi folder is not taken for a song, and the clips are written afresh.
    assert main(["midi", str(project), "--channel", "1"]) == 0
    _, events = read_clip((project / "midi" / "01-TA-INCENDIAO.mid").read_bytes())
    assert events[3][1] == bytes([0x90, 1, 127])


def test_two_folders_with_one_number_or_a_song_without_its_tempo_are_refused(tmp_path, capsys):
    project = tmp_path / "rocio"
    for name in ("06-BONJOUR", "06-BOUNJOUR"):
        (project / name).mkdir(parents=True)
        (project / name / "tempo.txt").write_text("120")
    assert main(["midi", str(project)]) == 1
    assert "both be launched by note 6" in capsys.readouterr().err

    (project / "06-BOUNJOUR" / "tempo.txt").unlink()
    (project / "06-BOUNJOUR").rmdir()
    (project / "07-VOLCAN").mkdir()
    assert main(["midi", str(project)]) == 1
    assert "has no tempo.txt" in capsys.readouterr().err
    assert not (project / "midi").exists()
