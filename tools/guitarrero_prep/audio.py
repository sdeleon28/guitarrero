"""Audio file IO: soundfile where it can, ffmpeg for everything else and for resampling."""

from __future__ import annotations

import math
import shutil
import subprocess
from dataclasses import dataclass
from pathlib import Path

import numpy as np
import soundfile as sf

from .core import PrepError, is_audio_filename

MAX_CHANNELS = 2


@dataclass
class Source:
    """An input audio file, plus the file soundfile actually reads it from."""
    path: Path          # what the user gave us
    read_path: Path     # same, or a converted WAV in the work directory
    samplerate: int
    channels: int
    frames: int
    subtype: str        # FLAC subtype to write: PCM_16 or PCM_24

    @property
    def duration(self) -> float:
        return self.frames / self.samplerate


def list_audio_files(directory: Path) -> list[Path]:
    directory = Path(directory)
    if not directory.is_dir():
        raise PrepError(f"not a folder: {directory}")
    return sorted((p for p in directory.iterdir() if p.is_file() and is_audio_filename(p.name)),
                  key=lambda p: p.name.lower())


def list_folders(directory: Path) -> list[Path]:
    return sorted((p for p in Path(directory).iterdir() if p.is_dir() and not p.name.startswith(".")),
                  key=lambda p: p.name.lower())


def _ffmpeg_to_wav(source: Path, target: Path, samplerate: int | None = None) -> None:
    if shutil.which("ffmpeg") is None:
        raise PrepError(f"ffmpeg is needed to read or resample {source.name} but is not on PATH "
                        "(brew install ffmpeg)")
    command = ["ffmpeg", "-v", "error", "-y", "-i", str(source), "-vn"]
    if samplerate:
        command += ["-ar", str(samplerate)]
    command += ["-c:a", "pcm_s24le", "-rf64", "auto", str(target)]
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode != 0:
        raise PrepError(f"ffmpeg could not decode {source}: {result.stderr.strip() or 'unknown error'}")


def _describe(path: Path, read_path: Path, subtype: str | None = None) -> Source:
    info = sf.info(str(read_path))
    if subtype is None:
        subtype = "PCM_16" if info.subtype in ("PCM_16", "PCM_S8", "PCM_U8") else "PCM_24"
    return Source(path, read_path, info.samplerate, info.channels, info.frames, subtype)


def open_source(path: Path, workdir: Path) -> Source:
    """Describe an audio file, converting it to WAV in `workdir` if soundfile cannot read it."""
    path = Path(path)
    if not path.is_file():
        raise PrepError(f"audio file not found: {path}")
    try:
        return _describe(path, path)
    except (sf.LibsndfileError, RuntimeError):
        converted = _work_file(workdir, path, "decoded")
        _ffmpeg_to_wav(path, converted)
        return _describe(path, converted, "PCM_24")


def resample_source(source: Source, samplerate: int, workdir: Path) -> Source:
    converted = _work_file(workdir, source.path, f"{samplerate}")
    _ffmpeg_to_wav(source.read_path, converted, samplerate)
    return _describe(source.path, converted, source.subtype)


def _work_file(workdir: Path, path: Path, tag: str) -> Path:
    workdir = Path(workdir)
    n = 0
    while True:
        candidate = workdir / f"{path.stem}.{tag}.{n}.wav"
        if not candidate.exists():
            return candidate
        n += 1


def open_sources(paths, workdir: Path, say=print) -> list[Source]:
    """Open stems and bring them to one sample rate (the highest), saying so when it resamples."""
    sources = [open_source(p, workdir) for p in paths]
    rates = {s.samplerate for s in sources}
    if len(rates) > 1:
        target = max(rates)
        for index, source in enumerate(sources):
            if source.samplerate != target:
                say(f"  resampling {source.path.name} from {source.samplerate} Hz to {target} Hz "
                    "to match the other stems")
                sources[index] = resample_source(source, target, workdir)
    return sources


def read_frames(source: Source, start: int, count: int) -> np.ndarray:
    """`count` frames from `start` as float32 (frames, channels), zero-padded past the end."""
    channels = min(source.channels, MAX_CHANNELS)
    out = np.zeros((count, channels), dtype=np.float32)
    if count > 0 and 0 <= start < source.frames:
        with sf.SoundFile(str(source.read_path)) as handle:
            handle.seek(start)
            data = handle.read(count, dtype="float32", always_2d=True)
        out[: len(data)] = data[:, :channels]
    return out


def peak_dbfs(data: np.ndarray) -> float:
    peak = float(np.max(np.abs(data))) if data.size else 0.0
    return 20.0 * math.log10(peak) if peak > 0 else -math.inf


def to_mono(data: np.ndarray) -> np.ndarray:
    return data.mean(axis=1) if data.ndim == 2 else data


def write_flac(path: Path, data: np.ndarray, samplerate: int, subtype: str = "PCM_24") -> None:
    sf.write(str(path), data, samplerate, format="FLAC", subtype=subtype)
