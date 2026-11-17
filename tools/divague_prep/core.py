"""Pure logic: no file IO, no audio libraries. See docs/library-format.md."""

from __future__ import annotations

import re
import unicodedata
from dataclasses import dataclass, field

FORMAT = 1

ROLES = ("drums", "bass", "vocals", "guitar", "keys", "click", "other", "mix")

PALETTE = (
    "#d92e24", "#5761c6", "#3aa655", "#e6a019", "#9b4fc4",
    "#1fa3a3", "#d9578c", "#c46f2b", "#4c8fd9", "#7a8b99",
)

AUDIO_EXTENSIONS = frozenset(
    ".wav .wave .flac .aif .aiff .aifc .caf .mp3 .m4a .aac .ogg .oga .opus .wv .w64".split()
)

# Peak below this within a song's range means the stem is not written.
SILENCE_DBFS = -70.0

# The file in a song's folder of stems that says its tempo.
TEMPO_FILE = "tempo.txt"

ID_RE = re.compile(r"[a-z0-9-]+")
_COLOR_RE = re.compile(r"#[0-9a-fA-F]{6}")
_BEAT_DECIMALS = 6


class PrepError(Exception):
    """A problem to report to the user without a traceback."""


class MissingDependency(PrepError):
    def __init__(self, package: str, needed_for: str):
        super().__init__(
            f"{needed_for} needs the Python package '{package}', which is not installed. "
            f"Install it with: pip install {package}"
        )
        self.package = package


# ---------------------------------------------------------------- slugs

def slugify(text: str) -> str:
    """'Canción Nº 1' -> 'cancion-n-1'. May return '' when nothing survives."""
    # NFD, not NFKD: compatibility folding would turn 'º' into 'o'.
    decomposed = unicodedata.normalize("NFD", text)
    stripped = "".join(c for c in decomposed if not unicodedata.combining(c))
    return re.sub(r"[^a-z0-9]+", "-", stripped.lower()).strip("-")


def unique_slug(text: str, used: set[str], fallback: str = "song") -> str:
    """Slug of text, suffixed -2, -3… if already in `used`. Adds the result to `used`."""
    base = slugify(text) or fallback
    candidate, n = base, 1
    while candidate in used:
        n += 1
        candidate = f"{base}-{n}"
    used.add(candidate)
    return candidate


def is_valid_id(text: str) -> bool:
    return bool(ID_RE.fullmatch(text))


# ---------------------------------------------------------------- beats and time

def beats_to_seconds(beats: float, bpm: float) -> float:
    return beats * 60.0 / bpm


def seconds_to_beats(seconds: float, bpm: float) -> float:
    return seconds * bpm / 60.0


def beats_to_frames(beats: float, bpm: float, samplerate: int) -> int:
    return int(round(beats_to_seconds(beats, bpm) * samplerate))


def frame_range(start_beat: float, end_beat: float, bpm: float, samplerate: int) -> tuple[int, int]:
    """(first frame, frame count) of a beat range in audio that starts at beat 0."""
    start = beats_to_frames(start_beat, bpm, samplerate)
    return start, max(0, beats_to_frames(end_beat, bpm, samplerate) - start)


def parse_tempo(text: str) -> float | None:
    """The tempo a tempo.txt holds ('85', '92.5', '92,5 bpm'), or None if it holds none."""
    match = re.fullmatch(r"\s*(\d+(?:[.,]\d+)?)\s*(?:bpm)?\s*", text, re.IGNORECASE)
    bpm = float(match[1].replace(",", ".")) if match else 0.0
    return bpm if bpm > 0 else None


def title_program_change(title: str) -> int | None:
    """The program change that launches a song, which is the number its title starts with:
    1 for '01-TA-INCENDIAO', 9 for '09 Destello'. None for a title that starts with no number,
    or with one that is not a program change (1 to 127)."""
    match = re.match(r"\s*(\d+)(?![0-9A-Za-z]|[.,]\d)", title)
    program = int(match[1]) if match else 0
    return program if 1 <= program <= 127 else None


def beats_per_bar(time_signature) -> float:
    """Bar length in quarter notes."""
    numerator, denominator = time_signature
    return numerator * 4.0 / denominator


def parse_time_signature(text: str) -> list[int]:
    match = re.fullmatch(r"\s*(\d+)\s*/\s*(\d+)\s*", text)
    if not match or int(match[1]) < 1 or int(match[2]) < 1:
        raise PrepError(f"invalid time signature '{text}' (expected e.g. 4/4)")
    return [int(match[1]), int(match[2])]


def round_beat(value: float) -> float:
    return round(float(value), _BEAT_DECIMALS)


# ---------------------------------------------------------------- stems

_ROLE_KEYWORDS = (
    ("drums", ("drum", "drm", "kit")),
    ("bass", ("bass",)),
    ("vocals", ("vox", "vocal")),
    ("guitar", ("gtr", "guitar")),
    ("keys", ("keys", "keyboard", "piano", "synth")),
    ("click", ("click", "metronome")),
    ("mix", ("mix", "master")),
)


# The colour a stem's fader gets in the mixer, by what its name contains, whatever its case.
# The first that matches wins. The app's mixer offers the same colours (app/Source/ui/MixScreen.cpp).
STEM_COLOURS = (
    ("bass", "#2f6fe6"),        # blue
    ("vox", "#00e0d6"),         # cyan
    ("click", "#f0d000"),       # yellow
    ("keys", "#7ab8ff"),        # light blue
    ("glaze", "#e63cc8"),       # magenta
    ("maqueta", "#f2f2f2"),     # white
    ("fx", "#008a96"),          # dark cyan
    ("gtr", "#e0352b"),         # red
    ("guitar", "#e0352b"),
    ("drums", "#3aa655"),       # green
    ("drms", "#3aa655"),
    ("bat", "#3aa655"),         # bata, batería
)


def stem_colour(name: str) -> str | None:
    """The colour for a stem called `name`, or None when its name says nothing."""
    lowered = name.lower()
    return next((colour for word, colour in STEM_COLOURS if word in lowered), None)


def _words(name: str) -> list[str]:
    spaced = re.sub(r"(?<=[a-z])(?=[A-Z])", " ", name)  # LeadVox -> Lead Vox
    return [w for w in re.split(r"[^a-z]+", spaced.lower()) if w]


def infer_role(filename: str) -> str:
    """Role from a stem's file name; a word starting with a keyword matches."""
    words = _words(filename.rsplit(".", 1)[0] if "." in filename else filename)
    for role, keywords in _ROLE_KEYWORDS:
        if any(word.startswith(keyword) for word in words for keyword in keywords):
            return role
    return "other"


def stem_display_name(file_stem: str) -> str:
    name = re.sub(r"[_\s]+", " ", file_stem).strip()
    if name and name == name.lower():
        name = name.title()
    return name or "Stem"


def is_audio_filename(name: str) -> bool:
    return not name.startswith(".") and "." in name and "." + name.rsplit(".", 1)[1].lower() in AUDIO_EXTENSIONS


# ---------------------------------------------------------------- markers

@dataclass(frozen=True)
class Marker:
    beat: float
    name: str
    color: str | None = None


@dataclass
class SongSpan:
    """A song on the project timeline. end_beat None means 'to the end of the audio'."""
    title: str
    start_beat: float
    end_beat: float | None
    color: str | None = None
    markers: list[Marker] = field(default_factory=list)

    def last_marker_beat(self) -> float:
        return max([self.start_beat] + [m.beat for m in self.markers])


@dataclass
class Project:
    name: str
    bpm: float
    time_signature: list[int]
    markers: list[Marker]


def parse_export(data, fallback_name: str = "Untitled") -> Project:
    """Validate a Bitwig markers export (already decoded from JSON)."""
    if not isinstance(data, dict):
        raise PrepError("markers export must be a JSON object")
    try:
        bpm = float(data.get("bpm"))
    except (TypeError, ValueError):
        bpm = 0.0
    if not bpm > 0:
        raise PrepError("markers export has no valid 'bpm'")
    signature = data.get("timeSignature", [4, 4])
    if not (isinstance(signature, list) and len(signature) == 2
            and all(isinstance(n, int) and n > 0 for n in signature)):
        raise PrepError("markers export has an invalid 'timeSignature'")
    markers = []
    for raw in data.get("markers") or []:
        try:
            markers.append(Marker(float(raw["beat"]), str(raw.get("name", "")), raw.get("color")))
        except (TypeError, KeyError, ValueError, AttributeError):
            raise PrepError(f"markers export has an invalid marker: {raw!r}") from None
    name = str(data.get("project") or "").strip() or fallback_name
    return Project(name, bpm, list(signature), markers)


def _is_brace(marker: Marker) -> bool:
    return marker.name.lstrip()[:1] in ("{", "}")


def group_markers(markers: list[Marker], project_name: str) -> tuple[list[SongSpan], bool]:
    """Group markers into songs with the `{ }` convention.

    Returns (songs in timeline order, whether they came from `{ }` pairs). A
    project with no complete pair yields one open-ended song starting at beat 0
    that holds every non-brace marker and is titled after the project.
    """
    ordered = sorted(markers, key=lambda m: m.beat)  # stable: ties keep file order
    spans: list[SongSpan] = []
    current: SongSpan | None = None
    for marker in ordered:
        name = marker.name.strip()
        if name.startswith("{"):
            current = SongSpan(name[1:].strip(), marker.beat, None, marker.color)
        elif name.startswith("}"):
            if current is not None and marker.beat > current.start_beat:
                current.end_beat = marker.beat
                spans.append(current)
            current = None
        elif current is not None:
            current.markers.append(marker)
    if not spans:
        plain = [m for m in ordered if not _is_brace(m)]
        return [SongSpan(project_name, 0.0, None, None, plain)], False
    for number, span in enumerate(spans, 1):
        if not span.title:
            span.title = f"{project_name} {number}"
    return spans, True


def match_song_folders(folder_names: list[str], titles: dict[str, str]) -> dict[str, str]:
    """Which folder holds the stems of which song: {song id: folder name}.

    `titles` maps song id to title. A folder belongs to the song whose id is
    the slug of the folder's name, so case, accents and punctuation are free.
    A folder that is no song's, or two folders for one song, is an error.
    """
    matched: dict[str, str] = {}
    for name in folder_names:
        song_id = slugify(name)
        if song_id not in titles:
            raise PrepError(f"the stems folder '{name}' matches no song; name each folder after "
                            f"its song: {', '.join(titles.values())}")
        if song_id in matched:
            raise PrepError(f"the stems folders '{matched[song_id]}' and '{name}' are both "
                            f"for '{titles[song_id]}'")
        matched[song_id] = name
    return matched


# ---------------------------------------------------------------- song.json

def _valid_color(color) -> str | None:
    return color.lower() if isinstance(color, str) and _COLOR_RE.fullmatch(color) else None


def build_sections(title: str, entries, length_beats: float | None = None,
                   first_color: str | None = None) -> list[dict]:
    """Sections of a song from (beat, name, color) entries relative to its start.

    There is always a section at beat 0: named after the song unless an entry
    sits exactly there. Entries before 0 or at/after the end are dropped; when
    several share a beat the last one wins. Missing colours come from PALETTE.
    """
    by_beat: dict[float, tuple[str, str | None]] = {0.0: (title, first_color)}
    for beat, name, color in entries:
        beat = round_beat(beat)
        if beat < 0 or (length_beats is not None and length_beats > 0 and beat >= length_beats):
            continue
        by_beat[beat] = (str(name).strip() or title, color)
    sections = []
    for index, beat in enumerate(sorted(by_beat)):
        name, color = by_beat[beat]
        sections.append({"name": name, "beat": beat,
                         "color": _valid_color(color) or PALETTE[index % len(PALETTE)]})
    return sections


def span_sections(span: SongSpan, length_beats: float | None) -> list[dict]:
    entries = [(m.beat - span.start_beat, m.name, m.color) for m in span.markers]
    return build_sections(span.title, entries, length_beats, span.color)


def sections_from_file(data, title: str, length_beats: float | None) -> list[dict]:
    """Sections given by the user: a list like song.json `sections`, or an object holding one."""
    if isinstance(data, dict):
        data = data.get("sections")
    if not isinstance(data, list):
        raise PrepError("sections file must be a JSON list of {name, beat, color}")
    entries = []
    for raw in data:
        try:
            entries.append((float(raw["beat"]), raw.get("name", ""), raw.get("color")))
        except (TypeError, KeyError, ValueError, AttributeError):
            raise PrepError(f"invalid section: {raw!r}") from None
    return build_sections(title, entries, length_beats)


def build_song(song_id: str, title: str, bpm: float, time_signature, length_beats: float,
               sections: list[dict], stems: list[dict], audio_offset_seconds: float = 0.0,
               program_change: int | None = None) -> dict:
    song = {
        "format": FORMAT,
        "id": song_id,
        "title": title,
        "bpm": float(bpm),
        "timeSignature": [int(time_signature[0]), int(time_signature[1])],
        "lengthBeats": round_beat(max(0.0, length_beats)),
        "audioOffsetSeconds": round(float(audio_offset_seconds), 6),
    }
    if program_change is not None:
        song["programChange"] = int(program_change)
    song.update(sections=sections, stems=stems)
    return song


def build_setlist(setlist_id: str, name: str, song_ids: list[str]) -> dict:
    return {"format": FORMAT, "id": setlist_id, "name": name, "songs": list(song_ids)}
