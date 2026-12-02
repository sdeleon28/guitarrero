"""MIDI clips that launch songs in the app from the band's master session.

Every folder of stems of a project whose name starts with a number gets a clip
named after it, in the project's `midi/` folder: one bar holding a single short
note whose number is the song's (1 for 01-TA-INCENDIAO), on channel 16. Placed
in the master session where the song starts, it launches the song in the app.

A note, rather than a program change, because a note is only sent when the
playhead crosses it: DAWs send the last program change again whenever playback
starts, and mixers take program changes as scene changes.

Standard library only.
"""

from __future__ import annotations

import struct
from pathlib import Path

from . import core
from .core import PrepError

MIDI_FOLDER = "midi"
DEFAULT_CHANNEL = 16
TICKS_PER_BEAT = 960
NOTE_TICKS = TICKS_PER_BEAT // 8        # a thirty-second note: the playhead cannot start inside it
CLIP_BEATS = 4                          # a bar long, to be easy to grab in the session
VELOCITY = 127


def _var_len(value: int) -> bytes:
    """A MIDI variable-length quantity."""
    out = [value & 0x7F]
    value >>= 7
    while value:
        out.append(0x80 | (value & 0x7F))
        value >>= 7
    return bytes(reversed(out))


def launch_clip(title: str, note: int, bpm: float, channel: int = DEFAULT_CHANNEL) -> bytes:
    """A standard MIDI file (format 0) holding the clip that launches a song."""
    if not 1 <= note <= 127:
        raise PrepError(f"'{title}': a song is launched by a note from 1 to 127, not {note}")
    if not 1 <= channel <= 16:
        raise PrepError(f"MIDI channels go from 1 to 16, not {channel}")
    if bpm <= 0:
        raise PrepError(f"'{title}': the tempo has to be above 0, not {bpm:g}")

    name = title.encode("utf-8")
    tempo = round(60_000_000 / bpm)
    status = channel - 1
    events = b"".join([
        b"\x00\xff\x03" + _var_len(len(name)) + name,                     # track name
        b"\x00\xff\x51\x03" + tempo.to_bytes(3, "big"),                    # tempo
        b"\x00\xff\x58\x04\x04\x02\x18\x08",                               # 4/4
        b"\x00" + bytes([0x90 | status, note, VELOCITY]),                  # note on
        _var_len(NOTE_TICKS) + bytes([0x80 | status, note, 0]),            # note off
        _var_len(CLIP_BEATS * TICKS_PER_BEAT - NOTE_TICKS) + b"\xff\x2f\x00",  # end of track, a bar in
    ])
    header = b"MThd" + struct.pack(">IHHH", 6, 0, 1, TICKS_PER_BEAT)
    return header + b"MTrk" + struct.pack(">I", len(events)) + events


def _read_tempo(path: Path) -> float:
    try:
        bpm = core.parse_tempo(path.read_text(encoding="utf-8-sig"))
    except FileNotFoundError:
        raise PrepError(f"{path.parent} has no {path.name}: write the song's tempo in one") from None
    if bpm is None:
        raise PrepError(f"{path} does not hold a tempo: it should hold just a number, such as 92.5")
    return bpm


def run(project_dir: Path, channel: int = DEFAULT_CHANNEL, say=print) -> list[Path]:
    """Writes the launching clip of every numbered song folder of a project into its midi/ folder.

    Returns the files written. Folders whose name starts with no number launch nothing and
    are skipped; two folders with the same number are an error, since one note would launch both.
    """
    project_dir = Path(project_dir).expanduser()
    if not project_dir.is_dir():
        raise PrepError(f"{project_dir} is not a folder")

    songs, by_note = [], {}
    for folder in sorted(project_dir.iterdir(), key=lambda p: p.name.lower()):
        if not folder.is_dir() or folder.name.startswith(".") or folder.name == MIDI_FOLDER:
            continue
        note = core.title_program_change(folder.name)
        if note is None:
            say(f"  {folder.name}: skipped, its name starts with no number from 1 to 127")
            continue
        if note in by_note:
            raise PrepError(f"'{by_note[note]}' and '{folder.name}' would both be launched by note {note}")
        by_note[note] = folder.name
        songs.append((folder, note, _read_tempo(folder / core.TEMPO_FILE)))

    if not songs:
        raise PrepError(f"{project_dir} has no song folder whose name starts with a number")

    out_dir = project_dir / MIDI_FOLDER
    out_dir.mkdir(exist_ok=True)
    written = []
    for folder, note, bpm in songs:
        path = out_dir / f"{folder.name}.mid"
        path.write_bytes(launch_clip(folder.name, note, bpm, channel))
        say(f"  {path.name}: note {note}, channel {channel}, {bpm:g} bpm")
        written.append(path)
    return written
