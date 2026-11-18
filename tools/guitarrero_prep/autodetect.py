"""Tempo and structure autodetection with librosa.

Deliberately modest and isolated: everything that will need tuning lives here,
behind two functions that take a mono signal and return plain numbers / dicts.
librosa is imported lazily so the rest of the tool runs without it.
"""

from __future__ import annotations

import numpy as np

from .core import PALETTE, MissingDependency, PrepError, round_beat

ANALYSIS_RATE = 22050
HOP = 512
TEMPO_SEARCH = 0.06         # refine within ±6 % of the beat tracker's tempo…
TEMPO_STEP = 0.01           # …in steps of this many bpm
ONSET_LAG_FRAMES = 1        # the onset envelope peaks about one frame after the attack
FIRST_BEAT_LEVEL = 0.3      # first beat = first grid point this strong relative to the median one
PHASE_BINS = 48             # resolution of the beat-phase histogram used to score a tempo
BARS_PER_SECTION = 8        # target average section length, sets the number of segments
MIN_SECTIONS, MAX_SECTIONS = 2, 12
MIN_SECTION_BARS = 2        # boundaries closer than this to the previous one are dropped
MIN_BARS_FOR_STRUCTURE = 8  # shorter songs get a single section
SAME_LABEL_SIMILARITY = 0.8  # cosine similarity above which two segments share a letter


def _librosa():
    try:
        import librosa
    except ImportError:
        raise MissingDependency("librosa", "Tempo and structure autodetection "
                                "(used when --bpm or --sections is not given)") from None
    return librosa


def _prepare(y: np.ndarray, samplerate: int):
    librosa = _librosa()
    y = np.asarray(y, dtype=np.float32)
    if samplerate != ANALYSIS_RATE:
        y = librosa.resample(y, orig_sr=samplerate, target_sr=ANALYSIS_RATE)
    return librosa, y


def detect_tempo(y: np.ndarray, samplerate: int) -> tuple[float, float]:
    """(bpm rounded to 2 decimals, seconds of the first beat) of a mono signal.

    librosa's beat tracker gives a rough tempo, but its beats wander by a frame
    or two, so the constant tempo is then refined by finding the grid that best
    lines up with the onsets of the whole song. This finds a beat, not
    necessarily the downbeat of a bar.
    """
    librosa, y = _prepare(y, samplerate)
    envelope = librosa.onset.onset_strength(y=y, sr=ANALYSIS_RATE, hop_length=HOP)
    rough, beats = librosa.beat.beat_track(onset_envelope=envelope, sr=ANALYSIS_RATE,
                                           hop_length=HOP, units="time")
    rough = float(np.atleast_1d(rough)[0])
    if len(beats) < 4 or not rough > 0:
        raise PrepError("could not detect the tempo of this audio; pass --bpm")

    frame_seconds = HOP / ANALYSIS_RATE
    frames = np.arange(len(envelope))
    best_score, bpm, phase = -1.0, rough, 0.0
    for candidate in np.arange(rough * (1 - TEMPO_SEARCH), rough * (1 + TEMPO_SEARCH), TEMPO_STEP):
        period = 60.0 / candidate / frame_seconds  # in frames
        position = (frames % period) / period      # where in the beat each frame falls
        bins = np.minimum((position * PHASE_BINS).astype(int), PHASE_BINS - 1)
        folded = np.bincount(bins, weights=envelope, minlength=PHASE_BINS) \
            / np.maximum(np.bincount(bins, minlength=PHASE_BINS), 1)
        if folded.max() > best_score:
            best_score, bpm = float(folded.max()), float(candidate)
            phase = (int(folded.argmax()) + 0.5) / PHASE_BINS * period * frame_seconds

    bpm = round(bpm, 2)
    period = 60.0 / bpm
    phase = (phase - ONSET_LAG_FRAMES * frame_seconds) % period
    # The first grid point with a real onset on it: skips a silent lead-in.
    grid = np.arange(phase, len(envelope) * frame_seconds, period)
    at = np.clip(np.round(grid / frame_seconds).astype(int) + ONSET_LAG_FRAMES, 1, len(envelope) - 2)
    strength = np.maximum.reduce([envelope[at - 1], envelope[at], envelope[at + 1]])
    loud = np.flatnonzero(strength >= FIRST_BEAT_LEVEL * np.median(strength))
    first = float(grid[loud[0]]) if len(loud) else phase
    return bpm, round(max(0.0, first), 6)


def label_segments(vectors: np.ndarray, threshold: float = SAME_LABEL_SIMILARITY) -> list[int]:
    """Greedy labelling: a segment takes the label of the first earlier one it resembles."""
    labels: list[int] = []
    exemplars: list[np.ndarray] = []
    for vector in vectors:
        norm = np.linalg.norm(vector)
        unit = vector / norm if norm > 0 else vector
        for label, exemplar in enumerate(exemplars):
            if float(unit @ exemplar) >= threshold:
                labels.append(label)
                break
        else:
            labels.append(len(exemplars))
            exemplars.append(unit)
    return labels


def label_name(label: int) -> str:
    letter = chr(ord("A") + label % 26)
    return letter if label < 26 else f"{letter}{label // 26 + 1}"


def detect_structure(y: np.ndarray, samplerate: int, bpm: float, offset_seconds: float,
                     beats_per_bar: float, length_beats: float) -> list[dict]:
    """Bar-aligned sections named A, B, C… (similar ones share a name) as song.json sections."""
    librosa, y = _prepare(y, samplerate)
    bar_count = int(length_beats // beats_per_bar)
    single = [{"name": "A", "beat": 0.0, "color": PALETTE[0]}]
    if bar_count < MIN_BARS_FOR_STRUCTURE:
        return single

    chroma = librosa.feature.chroma_cqt(y=y, sr=ANALYSIS_RATE, hop_length=HOP)
    mfcc = librosa.feature.mfcc(y=y, sr=ANALYSIS_RATE, hop_length=HOP, n_mfcc=13)
    frames = min(chroma.shape[1], mfcc.shape[1])
    features = np.vstack([chroma[:, :frames], mfcc[:, :frames]])

    bar_seconds = beats_per_bar * 60.0 / bpm
    edges = librosa.time_to_frames(offset_seconds + np.arange(bar_count + 1) * bar_seconds,
                                   sr=ANALYSIS_RATE, hop_length=HOP)
    edges = np.clip(edges, 0, frames)
    bars = np.stack([features[:, a:b].mean(axis=1) if b > a else np.zeros(len(features))
                     for a, b in zip(edges[:-1], edges[1:])], axis=1)
    spread = bars.std(axis=1, keepdims=True)
    bars = (bars - bars.mean(axis=1, keepdims=True)) / np.where(spread > 1e-9, spread, 1.0)

    wanted = int(np.clip(round(bar_count / BARS_PER_SECTION), MIN_SECTIONS, MAX_SECTIONS))
    starts = [0]
    for bar in sorted(int(b) for b in librosa.segment.agglomerative(bars, min(wanted, bar_count))):
        if bar - starts[-1] >= MIN_SECTION_BARS and bar_count - bar >= MIN_SECTION_BARS:
            starts.append(bar)
    if len(starts) < 2:
        return single

    ends = starts[1:] + [bar_count]
    labels = label_segments(np.stack([bars[:, a:b].mean(axis=1) for a, b in zip(starts, ends)]))
    return [{"name": label_name(label), "beat": round_beat(bar * beats_per_bar),
             "color": PALETTE[label % len(PALETTE)]}
            for bar, label in zip(starts, labels)]
