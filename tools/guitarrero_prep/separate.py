"""Source separation with demucs, run as a subprocess so it is only needed by `split`."""

from __future__ import annotations

import importlib.util
import subprocess
import sys
from pathlib import Path

from .core import MissingDependency, PrepError

MODEL = "htdemucs"  # 4 stems: drums, bass, vocals, other


def separate(audio_path: Path, out_dir: Path, say=print) -> list[Path]:
    """Split a mix into stems; returns the WAV files demucs wrote under `out_dir`."""
    if importlib.util.find_spec("demucs") is None:
        raise MissingDependency("demucs", "Splitting a mix into stems")
    audio_path = Path(audio_path)
    say(f"Separating {audio_path.name} with demucs ({MODEL}); this can take a few minutes…")
    command = [sys.executable, "-m", "demucs", "-n", MODEL, "-o", str(out_dir), str(audio_path)]
    if subprocess.run(command).returncode != 0:
        raise PrepError("demucs failed (see its output above)")
    stems = sorted((Path(out_dir) / MODEL / audio_path.stem).glob("*.wav"))
    if not stems:
        raise PrepError(f"demucs produced no stems under {out_dir}")
    return stems
