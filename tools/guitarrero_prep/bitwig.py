"""`bitwig`: turn a Bitwig markers export (and optionally bounced stems) into songs and a setlist."""

from __future__ import annotations

import json
import tempfile
from pathlib import Path

from . import core, library
from .core import PrepError


def run(markers_path: Path, library_dir: Path, stems_dir: Path | None = None,
        setlist_name: str | None = None, replace_setlist: bool = False, say=print,
        only: list[str] | None = None, anchor: str | None = None) -> dict:
    """`only` names the songs to import, the rest of the project being left as it is; every
    song is imported without it.

    A song already in the library whose sections all moved by the same number of beats, as
    when bars are added at its start, has its takes, tones and automation moved with them;
    `anchor` names the section that says how far, for when the others moved differently.

    Returns {'songs': [ids of the project's songs in the library, in timeline order],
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
    chosen = _chosen(only, spans, song_ids)
    if chosen is not None:
        say("  importing only " + ", ".join(span.title for span, song_id in zip(spans, song_ids)
                                            if song_id in chosen))

    with tempfile.TemporaryDirectory(prefix="guitarrero-prep-") as workdir:
        timeline, song_files = [], None
        if stems_dir is not None:
            from . import audio  # numpy/soundfile only when there is audio to cut
            files = audio.list_audio_files(stems_dir)
            # The project's launching clips live beside its songs' stems.
            folders = [f for f in audio.list_folders(stems_dir) if f.name != "midi"]
            if files and folders:
                raise PrepError(f"{stems_dir} holds both audio files and folders: give either bounces "
                                "of the whole timeline or one folder of stems per song")
            if folders:
                song_files = _song_files(stems_dir, folders, spans, song_ids, has_songs, chosen)
            elif files:
                timeline = audio.open_sources(files, Path(workdir), say)
            else:
                raise PrepError(f"no audio files in {stems_dir}")

        in_library = []
        for span, song_id in zip(spans, song_ids):
            bpm, stems = project.bpm, None
            if chosen is not None and song_id not in chosen:
                # Not asked for: whatever the library holds of this song stays as it is.
                if library.has_song(library_dir, song_id):
                    in_library.append(song_id)
                continue
            if song_files is None:
                length_beats, cut = _cut(span, project.bpm, timeline, say)
                stems = cut if stems_dir is not None else None
            elif song_id in song_files:
                length_beats = span.end_beat - span.start_beat
                bpm, files = song_files[song_id]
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
            program = core.title_program_change(span.title)
            song = core.build_song(song_id, span.title, bpm, project.time_signature,
                                   length_beats, core.span_sections(span, length_beats), entries,
                                   program_change=program)
            folder = library.songs_dir(library_dir) / song_id
            previous = library.read_json(folder / "song.json")
            shift = _shift(previous, song, anchor, say)
            changed = library.write_song(library_dir, song, stems)
            say(f"  {song_id}: {bpm:g} bpm, " + (f"note {program}, " if program else "")
                + f"{length_beats:g} beats, {len(song['sections'])} sections, "
                f"{len(entries)} stems" + (" kept" if stems is None and entries else "")
                + ("" if changed else " (unchanged)"))
            if shift is not None:
                from . import shift as shifting
                shifting.shift_song(folder, shift[0], shift[1], bpm, song["sections"], say)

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


def _shift(previous, song: dict, anchor: str | None, say) -> tuple[float, float] | None:
    """How far the bars of a song already in the library moved, and where its anchor was."""
    from . import shift as shifting
    if not isinstance(previous, dict) or not isinstance(previous.get("sections"), list):
        return None
    old = [s for s in previous["sections"] if isinstance(s, dict)]
    found = shifting.find_shift(old, song["sections"], anchor)
    if found is None and anchor is None and shifting.moved_unevenly(old, song["sections"]):
        say(f"    warning: the sections of '{song['title']}' moved by different numbers of beats; "
            "its takes, tones and automation stay where they were (pass --anchor SECTION to move "
            "them as far as that section moved)")
    return found


def _chosen(only: list[str] | None, spans, song_ids: list[str]) -> set[str] | None:
    """Ids of the songs asked for by name; None when every song of the project is to be imported.

    A name is its song's when both give the same slug, like a folder of stems and its song.
    """
    if not only:
        return None
    chosen = set()
    for name in only:
        song_id = core.slugify(name)
        if song_id not in song_ids:
            raise PrepError(f"the project has no song '{name}'; its songs are: "
                            + ", ".join(span.title for span in spans))
        chosen.add(song_id)
    return chosen


def _song_files(stems_dir: Path, folders: list[Path], spans, song_ids: list[str], has_songs: bool,
                chosen: set[str] | None = None) -> dict[str, tuple[float, list[Path]]]:
    """{song id: (its tempo, its stem files)} for a stems folder that holds one folder per song.

    With `chosen`, only the folders of those songs are looked into, and each has to be there:
    the stems of the other songs need not even be on this disk.
    """
    from . import audio
    if not has_songs:
        raise PrepError("a folder of stems per song needs the songs marked with { } in the project")
    titles = {song_id: span.title for song_id, span in zip(song_ids, spans)}
    by_name = {folder.name: folder for folder in folders}
    names = list(by_name)
    if chosen is not None:
        names = [name for name in names if core.slugify(name) in chosen]
        titles = {song_id: title for song_id, title in titles.items() if song_id in chosen}
    matched = core.match_song_folders(names, titles)
    for song_id, title in titles.items():
        if chosen is not None and song_id not in matched:
            raise PrepError(f"{stems_dir} has no folder of stems for '{title}'")
    song_files = {}
    for song_id, name in matched.items():
        files = audio.list_audio_files(by_name[name])
        if not files:
            raise PrepError(f"no audio files in {by_name[name]}")
        song_files[song_id] = (_read_tempo(by_name[name] / core.TEMPO_FILE), files)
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
