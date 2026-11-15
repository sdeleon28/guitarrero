"""`bitwig`: turn a Bitwig markers export (and optionally bounced stems) into songs and a setlist."""

from __future__ import annotations

import json
import tempfile
from pathlib import Path

from . import core, library
from .core import PrepError


def run(markers_path: Path, library_dir: Path, stems_dir: Path | None = None,
        setlist_name: str | None = None, replace_setlist: bool = False, say=print) -> dict:
    """Returns {'songs': [song ids in timeline order], 'setlist': id or None}."""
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
    say(f"{project.name}: {project.bpm:g} bpm, "
        + (f"{len(spans)} songs" if has_songs else "no { } songs, treating the project as one song"))

    with tempfile.TemporaryDirectory(prefix="divague-prep-") as workdir:
        sources = []
        if stems_dir is not None:
            from . import audio  # numpy/soundfile only when there is audio to cut
            files = audio.list_audio_files(stems_dir)
            if not files:
                raise PrepError(f"no audio files in {stems_dir}")
            sources = audio.open_sources(files, Path(workdir), say)

        used_ids: set[str] = set()
        song_ids = []
        for span in spans:
            song_id = core.unique_slug(span.title, used_ids)
            length_beats, stems = _cut(span, project.bpm, sources, say)
            if stems_dir is None:
                # Markers only: update the structure, keep the audio of an earlier import.
                stems, entries = None, library.existing_stems(library_dir, song_id)
            else:
                entries = [stem.entry() for stem in stems]
            song = core.build_song(song_id, span.title, project.bpm, project.time_signature,
                                   length_beats, core.span_sections(span, length_beats), entries)
            changed = library.write_song(library_dir, song, stems)
            song_ids.append(song_id)
            say(f"  {song_id}: {length_beats:g} beats, {len(song['sections'])} sections, "
                f"{len(entries)} stems" + (" kept" if stems is None and entries else "")
                + ("" if changed else " (unchanged)"))

    setlist_id = None
    if has_songs:
        name = setlist_name or project.name
        setlist_id = core.slugify(name) or "setlist"
        outcome = library.write_setlist(library_dir, core.build_setlist(setlist_id, name, song_ids),
                                        replace_setlist)
        if outcome == "kept":
            say(f"  setlist {setlist_id} already exists; left untouched "
                "(pass --replace-setlist to overwrite it)")
        else:
            say(f"  setlist {setlist_id}: {len(song_ids)} songs"
                + ("" if outcome == "written" else " (unchanged)"))
    return {"songs": song_ids, "setlist": setlist_id}


def _cut(span: core.SongSpan, bpm: float, sources, say) -> tuple[float, list[library.StemAudio]]:
    """Length in beats of a song and its non-silent stems cut from the project bounces."""
    if not sources:
        end_beat = span.end_beat if span.end_beat is not None else span.last_marker_beat()
        return end_beat - span.start_beat, []

    from . import audio
    samplerate = sources[0].samplerate  # open_sources made them all the same
    if span.end_beat is not None:
        start, count = core.frame_range(span.start_beat, span.end_beat, bpm, samplerate)
        length_beats = span.end_beat - span.start_beat
    else:
        start = core.beats_to_frames(span.start_beat, bpm, samplerate)
        count = max(0, max(s.frames for s in sources) - start)
        length_beats = core.seconds_to_beats(count / samplerate, bpm)

    stems, used_files = [], set()
    for source in sources:
        data = audio.read_frames(source, start, count)
        if audio.peak_dbfs(data) < core.SILENCE_DBFS:
            say(f"    skipping {source.path.name} (silent in '{span.title}')")
            continue
        name = core.stem_display_name(source.path.stem)
        stems.append(library.StemAudio(name, core.infer_role(source.path.name),
                                       core.unique_slug(name, used_files, "stem") + ".flac",
                                       data, samplerate, source.subtype))
    return length_beats, stems
