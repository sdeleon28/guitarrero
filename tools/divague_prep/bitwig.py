"""`bitwig`: turn a Bitwig markers export (and optionally bounced stems) into songs and a setlist."""

from __future__ import annotations

import json
import tempfile
from pathlib import Path

from . import core, library
from .core import PrepError


def run(markers_path: Path, library_dir: Path, stems_dir: Path | None = None,
        setlist_name: str | None = None, replace_setlist: bool = False, say=print) -> dict:
    """Returns {'songs': [ids of the project's songs in the library, in timeline order],
    'setlist': id or None}."""
    markers_path = Path(markers_path)
    try:
        with open(markers_path, encoding="utf-8") as handle:
            data = json.load(handle)
    except OSError as error:
        raise PrepError(f"cannot read {markers_path}: {error.strerror}") from None
    except ValueError as error:
        raise PrepError(f"{markers_path} is not valid JSON: {error}") from None

    project = core.parse_export(data, fallback_name=markers_path.stem)
    spans, has_songs = core.group_markers(project.markers, project.name)
    say(f"{project.name}: "
        + (f"{len(spans)} songs" if has_songs else "no { } songs, treating the project as one song"))
    used_ids: set[str] = set()
    song_ids = [core.unique_slug(span.title, used_ids) for span in spans]

    with tempfile.TemporaryDirectory(prefix="divague-prep-") as workdir:
        timeline, song_files = [], None
        if stems_dir is not None:
            from . import audio  # numpy/soundfile only when there is audio to cut
            files = audio.list_audio_files(stems_dir)
            folders = audio.list_folders(stems_dir)
            if files and folders:
                raise PrepError(f"{stems_dir} holds both audio files and folders: give either bounces "
                                "of the whole timeline or one folder of stems per song")
            if folders:
                song_files = _song_files(folders, spans, song_ids, has_songs)
            elif files:
                timeline = audio.open_sources(files, Path(workdir), say)
            else:
                raise PrepError(f"no audio files in {stems_dir}")

        in_library = []
        for span, song_id in zip(spans, song_ids):
            bpm, stems = project.bpm, None
            if song_files is None:
                length_beats, cut = _cut(span, project.bpm, timeline, say)
                stems = cut if stems_dir is not None else None
                # Only a song's own folder says its program change: without one, it keeps its own.
                program = library.existing_program_change(library_dir, song_id)
            elif song_id in song_files:
                length_beats = span.end_beat - span.start_beat
                bpm, program, files = song_files[song_id]
                stems = _whole(span, length_beats, bpm, files, Path(workdir), say)
            else:
                # Not bounced (yet): whatever the library holds of this song stays as it is.
                say(f"  {song_id}: skipped, no folder of stems for '{span.title}'")
                if library.has_song(library_dir, song_id):
                    in_library.append(song_id)
                continue
            in_library.append(song_id)
            if stems is None:
                # No new audio: update the structure, keep the audio of an earlier import
                # and the tempo it was imported at.
                entries = library.existing_stems(library_dir, song_id)
                if entries:
                    bpm = library.existing_bpm(library_dir, song_id) or bpm
            else:
                entries = [stem.entry() for stem in stems]
            song = core.build_song(song_id, span.title, bpm, project.time_signature,
                                   length_beats, core.span_sections(span, length_beats), entries,
                                   program_change=program)
            changed = library.write_song(library_dir, song, stems)
            say(f"  {song_id}: {bpm:g} bpm, " + (f"program change {program}, " if program else "")
                + f"{length_beats:g} beats, {len(song['sections'])} sections, "
                f"{len(entries)} stems" + (" kept" if stems is None and entries else "")
                + ("" if changed else " (unchanged)"))

    setlist_id = None
    if has_songs:
        name = setlist_name or project.name
        setlist_id = core.slugify(name) or "setlist"
        outcome = library.write_setlist(library_dir, core.build_setlist(setlist_id, name, in_library),
                                        replace_setlist)
        if outcome == "kept":
            say(f"  setlist {setlist_id} already exists; left untouched "
                "(pass --replace-setlist to overwrite it)")
        else:
            say(f"  setlist {setlist_id}: {len(in_library)} songs"
                + ("" if outcome == "written" else " (unchanged)"))
    return {"songs": in_library, "setlist": setlist_id}


def _song_files(folders: list[Path], spans, song_ids: list[str],
                has_songs: bool) -> dict[str, tuple[float, int | None, list[Path]]]:
    """{song id: (its tempo, its program change if it has one, its stem files)} for a stems folder
    that holds one folder per song."""
    from . import audio
    if not has_songs:
        raise PrepError("a folder of stems per song needs the songs marked with { } in the project")
    titles = {song_id: span.title for song_id, span in zip(song_ids, spans)}
    by_name = {folder.name: folder for folder in folders}
    song_files = {}
    for song_id, name in core.match_song_folders(list(by_name), titles).items():
        files = audio.list_audio_files(by_name[name])
        if not files:
            raise PrepError(f"no audio files in {by_name[name]}")
        song_files[song_id] = (_read_tempo(by_name[name] / core.TEMPO_FILE),
                               _read_program_change(by_name[name] / core.PROGRAM_CHANGE_FILE), files)
    return song_files


def _read_tempo(path: Path) -> float:
    try:
        text = path.read_text(encoding="utf-8-sig")
    except FileNotFoundError:
        raise PrepError(f"{path.parent} has no {path.name}: write the song's tempo in one, "
                        "as a number of beats per minute") from None
    except (OSError, ValueError) as error:
        raise PrepError(f"cannot read {path}: {error}") from None
    bpm = core.parse_tempo(text)
    if bpm is None:
        raise PrepError(f"{path} does not hold a tempo: it should hold just a number, such as 92.5")
    return bpm


def _read_program_change(path: Path) -> int | None:
    """The program change a song's folder gives it; None when the folder has no file for it."""
    try:
        text = path.read_text(encoding="utf-8-sig")
    except FileNotFoundError:
        return None
    except (OSError, ValueError) as error:
        raise PrepError(f"cannot read {path}: {error}") from None
    program = core.parse_program_change(text)
    if program is None:
        raise PrepError(f"{path} does not hold a program change: it should hold just a number "
                        "from 1 to 127")
    return program


def _stems(sources, start: int, count: int, title: str, say) -> list[library.StemAudio]:
    """The non-silent stems of a song: `count` frames from `start` of every source."""
    from . import audio
    stems, used_files = [], set()
    for source in sources:
        data = audio.read_frames(source, start, count)
        if audio.peak_dbfs(data) < core.SILENCE_DBFS:
            say(f"    skipping {source.path.name} (silent in '{title}')")
            continue
        name = core.stem_display_name(source.path.stem)
        stems.append(library.StemAudio(name, core.infer_role(source.path.name),
                                       core.unique_slug(name, used_files, "stem") + ".flac",
                                       data, source.samplerate, source.subtype))
    return stems


def _whole(span: core.SongSpan, length_beats: float, bpm: float, files: list[Path], workdir: Path,
           say) -> list[library.StemAudio]:
    """Stems of a song bounced by itself from its { marker, kept whole."""
    from . import audio
    sources = audio.open_sources(files, workdir, say)
    samplerate = sources[0].samplerate  # open_sources made them all the same
    frames = max(s.frames for s in sources)
    if any(s.frames != frames for s in sources):
        say(f"    stems of '{span.title}' differ in length; padding to {frames / samplerate:.2f} s")
    seconds, expected = frames / samplerate, core.beats_to_seconds(length_beats, bpm)
    if abs(seconds - expected) > 0.1 * expected:
        say(f"    warning: '{span.title}' lasts {expected:.0f} s at {bpm:g} bpm but its stems last "
            f"{seconds:.0f} s; check its {core.TEMPO_FILE} and where the bounce starts and ends")
    return _stems(sources, 0, frames, span.title, say)


def _cut(span: core.SongSpan, bpm: float, sources, say) -> tuple[float, list[library.StemAudio]]:
    """Length in beats of a song and its non-silent stems cut from the project bounces."""
    if not sources:
        end_beat = span.end_beat if span.end_beat is not None else span.last_marker_beat()
        return end_beat - span.start_beat, []

    samplerate = sources[0].samplerate  # open_sources made them all the same
    if span.end_beat is not None:
        start, count = core.frame_range(span.start_beat, span.end_beat, bpm, samplerate)
        length_beats = span.end_beat - span.start_beat
    else:
        start = core.beats_to_frames(span.start_beat, bpm, samplerate)
        count = max(0, max(s.frames for s in sources) - start)
        length_beats = core.seconds_to_beats(count / samplerate, bpm)
    return length_beats, _stems(sources, start, count, span.title, say)
