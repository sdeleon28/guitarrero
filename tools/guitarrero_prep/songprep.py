"""`stems` and `split`: one song from a folder of stems, or from a mix separated by demucs."""

from __future__ import annotations

import json
import tempfile
from pathlib import Path

from . import core, library
from .core import MissingDependency, PrepError


def run_stems(stems_dir: Path, library_dir: Path, title: str, say=print, **options) -> str:
    from . import audio
    files = audio.list_audio_files(stems_dir)
    if not files:
        raise PrepError(f"no audio files in {stems_dir}")
    with tempfile.TemporaryDirectory(prefix="guitarrero-prep-") as workdir:
        return prepare_song(files, library_dir, title, Path(workdir), say=say, **options)


def run_split(audio_file: Path, library_dir: Path, title: str, say=print, **options) -> str:
    from . import separate
    audio_file = Path(audio_file)
    if not audio_file.is_file():
        raise PrepError(f"audio file not found: {audio_file}")
    with tempfile.TemporaryDirectory(prefix="guitarrero-prep-") as workdir:
        stems = separate.separate(audio_file, Path(workdir) / "demucs", say)
        return prepare_song(stems, library_dir, title, Path(workdir), say=say,
                            analysis_file=audio_file, **options)


def prepare_song(stem_files, library_dir: Path, title: str, workdir: Path, *, say=print,
                 bpm: float | None = None, offset: float | None = None,
                 sections_file: Path | None = None, time_signature=(4, 4),
                 analysis_file: Path | None = None) -> str:
    """Write one song from stem files that all start at the same instant. Returns its id.

    Tempo, first beat and structure are autodetected (from `analysis_file`, or
    from the stems mixed together) when not given.
    """
    from . import audio

    if bpm is not None and not bpm > 0:
        raise PrepError("--bpm must be positive")
    sections_data = _load_sections(sections_file)

    sources = audio.open_sources(stem_files, workdir, say)
    samplerate = sources[0].samplerate
    frames = max(s.frames for s in sources)
    if any(s.frames != frames for s in sources):
        say(f"  stems differ in length; padding to {frames / samplerate:.2f} s")

    stems, used_files = [], set()
    for source in sources:
        data = audio.read_frames(source, 0, frames)
        if audio.peak_dbfs(data) < core.SILENCE_DBFS:
            say(f"  skipping {source.path.name} (silent)")
            continue
        name = core.stem_display_name(source.path.stem)
        stems.append(library.StemAudio(name, core.infer_role(source.path.name),
                                       core.unique_slug(name, used_files, "stem") + ".flac",
                                       data, samplerate, source.subtype))

    mono = None  # mixed down only if something has to be detected

    def analysis_signal():
        nonlocal mono
        if mono is None:
            mono = _analysis_signal(stems, analysis_file, samplerate, workdir)
        return mono

    if bpm is None:
        from . import autodetect
        bpm, first_beat = autodetect.detect_tempo(*analysis_signal())
        say(f"  detected {bpm:g} bpm, first beat at {first_beat:.3f} s")
        if offset is None:
            offset = first_beat
    offset = offset or 0.0
    length_beats = max(0.0, core.seconds_to_beats(frames / samplerate - offset, bpm))

    if sections_data is not None:
        sections = core.sections_from_file(sections_data, title, length_beats)
    else:
        sections = core.build_sections(title, [], length_beats)
        try:
            from . import autodetect
            signal, rate = analysis_signal()
            sections = autodetect.detect_structure(signal, rate, bpm, offset,
                                                   core.beats_per_bar(time_signature), length_beats)
            say(f"  detected {len(sections)} sections: {' '.join(s['name'] for s in sections)}")
        except (MissingDependency, ImportError) as error:
            say(f"  no --sections given and structure detection is unavailable ({error}); "
                "writing a single section")

    song_id = core.slugify(title) or "song"
    song = core.build_song(song_id, title, bpm, time_signature, length_beats, sections,
                           [stem.entry() for stem in stems], offset)
    changed = library.write_song(library_dir, song, stems)
    say(f"{song_id}: {bpm:g} bpm, {length_beats:g} beats, {len(sections)} sections, {len(stems)} stems"
        + ("" if changed else " (unchanged)"))
    return song_id


def _load_sections(path: Path | None):
    if path is None:
        return None
    try:
        with open(path, encoding="utf-8") as handle:
            return json.load(handle)
    except OSError as error:
        raise PrepError(f"cannot read {path}: {error.strerror}") from None
    except ValueError as error:
        raise PrepError(f"{path} is not valid JSON: {error}") from None


def _analysis_signal(stems, analysis_file, samplerate: int, workdir: Path):
    """(mono signal, sample rate) to detect tempo and structure from."""
    from . import audio
    if analysis_file is not None:
        source = audio.open_source(analysis_file, workdir)
        return audio.to_mono(audio.read_frames(source, 0, source.frames)), source.samplerate
    mixes = [s for s in stems if s.role == "mix"]
    chosen = mixes or stems  # a full mix among the stems already is the sum of the rest
    if not chosen:
        raise PrepError("every stem is silent; nothing to detect tempo or structure from")
    return sum(audio.to_mono(s.data) for s in chosen), samplerate
