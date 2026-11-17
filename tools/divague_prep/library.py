"""The library on disk: writing songs and setlists, reading it back for `list`."""

from __future__ import annotations

import json
import os
import tempfile
from dataclasses import dataclass
from pathlib import Path

from . import core

DEFAULT_LIBRARY = "~/Music/Divague"
_REPLACED_AUDIO = (".flac", ".wav")


@dataclass
class StemAudio:
    name: str
    role: str
    file: str            # file name inside the song folder
    data: object         # numpy array (frames, channels)
    samplerate: int
    subtype: str = "PCM_24"

    def entry(self) -> dict:
        entry = {"name": self.name, "role": self.role, "file": self.file}
        colour = core.stem_colour(self.name)
        if colour is not None:
            entry["color"] = colour
        return entry


def songs_dir(library: Path) -> Path:
    return Path(library) / "songs"


def setlists_dir(library: Path) -> Path:
    return Path(library) / "setlists"


def _replace_if_changed(temp: Path, target: Path) -> bool:
    """Move `temp` over `target` unless they hold the same bytes; True if `target` changed."""
    try:
        if target.is_file() and target.stat().st_size == temp.stat().st_size \
                and target.read_bytes() == temp.read_bytes():
            return False
        os.replace(temp, target)
        return True
    finally:
        if temp.exists():
            temp.unlink()


def write_json_atomic(path: Path, data) -> bool:
    """Write JSON through a temporary file. An up-to-date file is not touched; True if written."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    handle, temp = tempfile.mkstemp(dir=path.parent, prefix=f".{path.name}.", suffix=".tmp")
    try:
        with os.fdopen(handle, "w", encoding="utf-8") as out:
            json.dump(data, out, ensure_ascii=False, indent=2)
            out.write("\n")
        os.chmod(temp, 0o644)  # mkstemp makes it private; the app reads these files
    except BaseException:
        os.unlink(temp)
        raise
    return _replace_if_changed(Path(temp), path)


def write_song(library: Path, song: dict, stems: list[StemAudio] | None) -> bool:
    """Write song.json and its audio, removing previous audio; other files are left alone.

    `stems` None means the audio is not being re-rendered: the files stay as they are.

    Files whose bytes would not change keep their modification time, so
    re-running an import is not seen as an edit. Returns whether anything changed.
    """
    from .audio import write_flac  # keeps `list` free of numpy/soundfile

    folder = songs_dir(library) / song["id"]
    folder.mkdir(parents=True, exist_ok=True)
    changed = False
    if stems is None:
        return write_json_atomic(folder / "song.json", song)
    written = set()
    for stem in stems:
        temp = folder / f".{stem.file}.tmp"
        try:
            write_flac(temp, stem.data, stem.samplerate, stem.subtype)
            changed |= _replace_if_changed(temp, folder / stem.file)
        finally:
            if temp.exists():
                temp.unlink()
        written.add(stem.file)
    for existing in folder.iterdir():
        if (existing.is_file() and existing.suffix.lower() in _REPLACED_AUDIO
                and not existing.name.startswith(".") and existing.name not in written):
            existing.unlink()
            changed = True
    return write_json_atomic(folder / "song.json", song) or changed


def write_setlist(library: Path, setlist: dict, replace: bool = False) -> str:
    """Setlists are edited in the app, so an existing one is kept unless `replace`.

    Returns 'kept' (exists, not replaced), 'unchanged' or 'written'.
    """
    path = setlists_dir(library) / f"{setlist['id']}.json"
    if path.exists() and not replace:
        return "kept"
    return "written" if write_json_atomic(path, setlist) else "unchanged"


def existing_stems(library: Path, song_id: str) -> list[dict]:
    """Stem entries of a song already in the library whose audio files are still there."""
    folder = songs_dir(library) / song_id
    song = _read_json(folder / "song.json")
    stems = song.get("stems") if isinstance(song, dict) else None
    return [s for s in stems or []
            if isinstance(s, dict) and isinstance(s.get("file"), str) and (folder / s["file"]).is_file()]


def has_song(library: Path, song_id: str) -> bool:
    return (songs_dir(library) / song_id / "song.json").is_file()


def existing_bpm(library: Path, song_id: str) -> float | None:
    """Tempo of a song already in the library."""
    song = _read_json(songs_dir(library) / song_id / "song.json")
    try:
        bpm = float(song.get("bpm"))
    except (AttributeError, TypeError, ValueError):
        return None
    return bpm if bpm > 0 else None


def existing_program_change(library: Path, song_id: str) -> int | None:
    """The program change a song already in the library was imported with."""
    song = _read_json(songs_dir(library) / song_id / "song.json")
    program = song.get("programChange") if isinstance(song, dict) else None
    return program if isinstance(program, int) and not isinstance(program, bool) and 1 <= program <= 127 else None


def _read_json(path: Path):
    try:
        with open(path, encoding="utf-8") as handle:
            return json.load(handle)
    except (OSError, ValueError):
        return None


def read_songs(library: Path) -> list[tuple[Path, dict]]:
    """(folder, song.json contents) of every readable song, sorted by id."""
    root = songs_dir(library)
    songs = []
    if root.is_dir():
        for folder in sorted(root.iterdir()):
            if folder.is_dir() and core.is_valid_id(folder.name):
                song = _read_json(folder / "song.json")
                if isinstance(song, dict):
                    songs.append((folder, song))
    return songs


def read_setlists(library: Path) -> list[dict]:
    root = setlists_dir(library)
    setlists = []
    if root.is_dir():
        for path in sorted(root.glob("*.json")):
            data = _read_json(path)
            if core.is_valid_id(path.stem) and isinstance(data, dict):
                songs = data.get("songs")
                setlists.append({
                    "id": path.stem,
                    "name": str(data.get("name") or path.stem),
                    "songs": [s for s in songs if isinstance(s, str)] if isinstance(songs, list) else [],
                })
    return setlists


def describe(library: Path) -> str:
    """Text for the `list` command."""
    songs = read_songs(library)
    setlists = read_setlists(library)
    lines = [f"Library: {library}", f"Songs ({len(songs)}):"]
    width = max((len(folder.name) for folder, _ in songs), default=0)
    for folder, song in songs:
        try:
            bpm = float(song.get("bpm") or 0)
            seconds = int(round(core.beats_to_seconds(float(song.get("lengthBeats") or 0), bpm))) if bpm else 0
        except (TypeError, ValueError):
            bpm, seconds = 0.0, 0
        stems = song.get("stems") if isinstance(song.get("stems"), list) else []
        sections = song.get("sections") if isinstance(song.get("sections"), list) else []
        lines.append(f"  {folder.name:<{width}}  {song.get('title', '')}  "
                     f"[{bpm:g} bpm, {seconds // 60}:{seconds % 60:02d}, "
                     f"{len(sections)} sections, {len(stems)} stems]")
    lines.append(f"Setlists ({len(setlists)}):")
    for setlist in setlists:
        lines.append(f"  {setlist['id']}  {setlist['name']}: {', '.join(setlist['songs']) or '(empty)'}")
    return "\n".join(lines)
