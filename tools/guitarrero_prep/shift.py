"""Moving what the app keeps of a song when a re-import adds or takes away bars at its start.

The reference take, the takes of loops still to be chosen between and everything `user.json`
places on beats (tone switches, automation, the volume pedal, a structure laid out in the app)
were recorded against the song as it was. When the song comes back with bars added in front,
all of it moves to where the same section now starts, and the new bars are silent.
"""

from __future__ import annotations

import os
from pathlib import Path

from . import core
from .core import PrepError

TAKES = "takes"
REFERENCE_TAKE = "guitar.flac"
TAKES_FILE = "takes.json"


def _named(sections: list[dict]) -> dict[tuple[str, int], float]:
    """{(name, how many before it had that name): beat}, leaving out the first section, which is
    named after the song and always at beat 0."""
    seen: dict[str, int] = {}
    named = {}
    for section in sections[1:]:
        name = section.get("name")
        if not isinstance(name, str):
            continue
        named[(name, seen.get(name, 0))] = float(section.get("beat", 0.0))
        seen[name] = seen.get(name, 0) + 1
    return named


def find_shift(old_sections: list[dict], new_sections: list[dict],
               anchor: str | None = None) -> tuple[float, float] | None:
    """(beats the song moved by, where the old song's anchor section started), or None when it
    did not move or it cannot be told how.

    With `anchor`, that section (the first of the name) says how far the song moved. Without it
    the song moved when every section it had before is still there, all moved by the same
    number of beats; a section added at the start, like a new intro, is then not one of them.
    """
    old, new = _named(old_sections), _named(new_sections)
    if anchor is not None:
        key = (anchor, 0)
        if key not in old or key not in new:
            missing = "the song as it was" if key not in old else "the song as imported now"
            raise PrepError(f"no section '{anchor}' in {missing}")
        delta = new[key] - old[key]
        return (delta, old[key]) if delta != 0 else None
    common = [key for key in old if key in new]
    if not common:
        return None
    deltas = {new[key] - old[key] for key in common}
    if len(deltas) != 1:
        return None
    delta = deltas.pop()
    return (delta, min(old[key] for key in common)) if delta != 0 else None


def moved_unevenly(old_sections: list[dict], new_sections: list[dict]) -> bool:
    """Whether the sections the song had before moved by different numbers of beats."""
    old, new = _named(old_sections), _named(new_sections)
    return len({new[key] - old[key] for key in old if key in new}) > 1


def _beat(value: float) -> float:
    return core.round_beat(max(0.0, value))


def shift_points(points: list, delta: float) -> list:
    """`[beat, value]` points moved by `delta`. A point on beat 0 says how the song starts, so
    it also holds across bars added in front; bars taken away leave the value they reached."""
    valid = [p for p in points if isinstance(p, list) and len(p) >= 2
             and isinstance(p[0], (int, float)) and isinstance(p[1], (int, float))]
    moved = [[p[0] + delta, *p[1:]] for p in valid]
    if delta > 0:
        if valid and valid[0][0] <= 0:
            moved.insert(0, [0.0, *valid[0][1:]])
    else:
        before = [p for p in moved if p[0] < 0]
        moved = [p for p in moved if p[0] >= 0]
        if before and (not moved or moved[0][0] > 0):
            last = before[-1]
            value = last[1]
            if moved:
                nxt = moved[0]
                value = last[1] + (nxt[1] - last[1]) * (0 - last[0]) / (nxt[0] - last[0])
            moved.insert(0, [0.0, value, *last[2:]])
    return [[_beat(p[0]), *p[1:]] for p in moved]


def shift_switches(switches: list, delta: float) -> list:
    """Tone switches moved by `delta`; the tone the song starts with starts it still."""
    valid = sorted((s for s in switches if isinstance(s, dict) and isinstance(s.get("beat"), (int, float))),
                   key=lambda s: s["beat"])
    moved = [{**s, "beat": s["beat"] + (delta if s["beat"] > 0 or delta < 0 else 0.0)} for s in valid]
    if delta < 0:
        before = [s for s in moved if s["beat"] < 0]
        moved = [s for s in moved if s["beat"] >= 0]
        if before and (not moved or moved[0]["beat"] > 0):
            moved.insert(0, {**before[-1], "beat": 0.0})
    return [{**s, "beat": _beat(s["beat"])} for s in moved]


def shift_user(user: dict, delta: float, old_anchor: float, new_sections: list[dict]) -> dict:
    """`user.json` with everything placed on beats moved by `delta`. A structure laid out in the
    app takes the new song's sections in front of the anchor and keeps its own from there."""
    user = dict(user)
    if isinstance(user.get("switches"), list):
        user["switches"] = shift_switches(user["switches"], delta)
    if isinstance(user.get("volume"), list):
        user["volume"] = shift_points(user["volume"], delta)
    if isinstance(user.get("automation"), list):
        user["automation"] = [{**lane, "points": shift_points(lane["points"], delta)}
                              if isinstance(lane, dict) and isinstance(lane.get("points"), list) else lane
                              for lane in user["automation"]]
    structure = user.get("structure")
    if isinstance(structure, dict):
        structure = dict(structure)
        sections = structure.get("sections")
        if isinstance(sections, list):
            new_anchor = old_anchor + delta
            kept = [{**s, "beat": _beat(s["beat"] + delta)} for s in sections
                    if isinstance(s, dict) and isinstance(s.get("beat"), (int, float)) and s["beat"] >= old_anchor]
            structure["sections"] = [dict(s) for s in new_sections if s["beat"] < new_anchor] + kept
        if isinstance(structure.get("lengthBeats"), (int, float)):
            structure["lengthBeats"] = _beat(structure["lengthBeats"] + delta)
        user["structure"] = structure
    return user


def shift_takes(data: dict, delta: float) -> tuple[dict, list[str]]:
    """`takes.json` with its loops moved by `delta` (the takes' own audio starts on their loop's
    first beat, so it stays as it is), and the files of loops cut off at the start."""
    data = dict(data)
    groups, dropped = [], []
    for group in data.get("groups") or []:
        if not isinstance(group, dict):
            continue
        try:
            start, end = float(group["start"]) + delta, float(group["end"]) + delta
        except (KeyError, TypeError, ValueError):
            groups.append(group)
            continue
        if start < 0:
            dropped += [t for t in group.get("takes") or [] if isinstance(t, str)]
            continue
        comp = [[_beat(c[0] + delta), _beat(c[1] + delta), *c[2:]]
                for c in group.get("comp") or []
                if isinstance(c, list) and len(c) >= 2
                and isinstance(c[0], (int, float)) and isinstance(c[1], (int, float))]
        groups.append({**group, "start": _beat(start), "end": _beat(end), "comp": comp})
    data["groups"] = groups
    return data, dropped


def shift_audio(path: Path, seconds: float) -> None:
    """Put `seconds` of silence in front of a recording, or cut as much from its start."""
    import numpy as np
    import soundfile as sf

    info = sf.info(str(path))
    data, rate = sf.read(str(path), dtype="int32", always_2d=True)
    frames = int(round(abs(seconds) * rate))
    if seconds > 0:
        data = np.concatenate([np.zeros((frames, data.shape[1]), dtype=data.dtype), data])
    else:
        data = data[frames:]
    temp = path.with_name(f".{path.name}.tmp")
    try:
        sf.write(str(temp), data, rate, format=info.format, subtype=info.subtype)
        os.replace(temp, path)
    finally:
        if temp.exists():
            temp.unlink()


def shift_song(folder: Path, delta: float, old_anchor: float, bpm: float,
               new_sections: list[dict], say=print) -> None:
    """Move the takes and `user.json` of the song in `folder` by `delta` beats."""
    from .library import read_json, write_json_atomic

    folder = Path(folder)
    user_path = folder / "user.json"
    user = read_json(user_path)
    if isinstance(user, dict):
        write_json_atomic(user_path, shift_user(user, delta, old_anchor, new_sections))
    reference = folder / TAKES / REFERENCE_TAKE
    if reference.is_file():
        shift_audio(reference, core.beats_to_seconds(delta, bpm))
    takes_path = folder / TAKES / TAKES_FILE
    takes = read_json(takes_path)
    if isinstance(takes, dict):
        takes, dropped = shift_takes(takes, delta)
        for name in dropped:
            if os.path.basename(name) == name and (folder / TAKES / name).is_file():
                (folder / TAKES / name).unlink()
        if dropped:
            say(f"    dropped {len(dropped)} takes of loops that started in the bars taken away")
        if takes["groups"]:
            write_json_atomic(takes_path, takes)
        else:
            takes_path.unlink()
    moved = "later" if delta > 0 else "earlier"
    say(f"    moved its takes, tones and automation {abs(delta):g} beats {moved}"
        + (", silence in front" if delta > 0 else ""))
