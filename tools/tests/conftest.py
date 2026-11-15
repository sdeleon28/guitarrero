import json
import sys
from pathlib import Path

import pytest

TOOLS = Path(__file__).resolve().parents[1]
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))

RATE = 44100


def tone(seconds: float, frequency: float = 220.0, rate: int = RATE, amplitude: float = 0.5):
    import numpy as np
    t = np.arange(int(round(seconds * rate))) / rate
    return (amplitude * np.sin(2 * np.pi * frequency * t)).astype("float32")


def write_audio(path: Path, data, rate: int = RATE, subtype: str = "PCM_16") -> Path:
    import soundfile as sf
    path.parent.mkdir(parents=True, exist_ok=True)
    sf.write(str(path), data, rate, subtype=subtype)
    return path


def dominant_frequency(data, rate: int) -> float:
    import numpy as np
    mono = data.mean(axis=1) if data.ndim == 2 else data
    spectrum = np.abs(np.fft.rfft(mono))
    return float(np.argmax(spectrum) * rate / len(mono))


def read_json(path: Path):
    return json.loads(Path(path).read_text(encoding="utf-8"))


@pytest.fixture
def library(tmp_path):
    return tmp_path / "library"
