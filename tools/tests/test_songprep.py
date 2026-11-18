"""`stems` and `split`, and the librosa autodetection behind them."""

import importlib.util
import json

import pytest

np = pytest.importorskip("numpy")
sf = pytest.importorskip("soundfile")

from conftest import RATE, read_json, tone, write_audio  # noqa: E402
from guitarrero_prep import core, separate, songprep  # noqa: E402
from guitarrero_prep.cli import main  # noqa: E402

HAVE_LIBROSA = importlib.util.find_spec("librosa") is not None
HAVE_DEMUCS = importlib.util.find_spec("demucs") is not None
needs_librosa = pytest.mark.skipif(not HAVE_LIBROSA, reason="librosa not installed")


@pytest.fixture
def stems_dir(tmp_path):
    folder = tmp_path / "stems"
    write_audio(folder / "drums.wav", tone(8, 220))
    write_audio(folder / "Bass.wav", tone(6, 110))          # shorter: padded
    write_audio(folder / "click.wav", tone(8, 1000))
    write_audio(folder / "empty.wav", np.zeros(8 * RATE, dtype="float32"))
    return folder


def test_stems_with_bpm_and_sections(tmp_path, library, stems_dir, capsys):
    sections = tmp_path / "sections.json"
    sections.write_text(json.dumps([{"name": "Intro", "beat": 0, "color": "#d92e24"},
                                    {"name": "Tema", "beat": 8}]))
    assert main(["stems", str(stems_dir), "--title", "Tema Nuevo", "--bpm", "120",
                 "--sections", str(sections), "--time-signature", "3/4",
                 "--library", str(library)]) == 0
    folder = library / "songs" / "tema-nuevo"
    assert read_json(folder / "song.json") == {
        "format": 1, "id": "tema-nuevo", "title": "Tema Nuevo", "bpm": 120.0,
        "timeSignature": [3, 4], "lengthBeats": 16.0, "audioOffsetSeconds": 0.0,
        "sections": [{"name": "Intro", "beat": 0.0, "color": "#d92e24"},
                     {"name": "Tema", "beat": 8.0, "color": core.PALETTE[1]}],
        "stems": [{"name": "Bass", "role": "bass", "file": "bass.flac", "color": "#2f6fe6"},
                  {"name": "Click", "role": "click", "file": "click.flac", "color": "#f0d000"},
                  {"name": "Drums", "role": "drums", "file": "drums.flac", "color": "#3aa655"}],
    }
    assert sorted(p.name for p in folder.iterdir()) == ["bass.flac", "click.flac", "drums.flac", "song.json"]
    for name in ("bass.flac", "click.flac", "drums.flac"):
        info = sf.info(str(folder / name))
        assert (info.samplerate, info.frames) == (RATE, 8 * RATE)
    out = capsys.readouterr().out
    assert "padding" in out and "skipping empty.wav" in out


def test_stems_offset_shortens_the_song(tmp_path, library, stems_dir):
    sections = tmp_path / "sections.json"
    sections.write_text("[]")
    assert main(["stems", str(stems_dir), "--title", "T", "--bpm", "120", "--offset", "1.5",
                 "--sections", str(sections), "--library", str(library)]) == 0
    song = read_json(library / "songs" / "t" / "song.json")
    assert song["audioOffsetSeconds"] == 1.5 and song["lengthBeats"] == 13.0
    assert song["sections"] == [{"name": "T", "beat": 0.0, "color": core.PALETTE[0]}]


def test_stems_without_librosa_explains_what_to_install(library, stems_dir, monkeypatch, capsys):
    import sys
    monkeypatch.setitem(sys.modules, "librosa", None)  # makes `import librosa` fail
    assert main(["stems", str(stems_dir), "--title", "T", "--library", str(library)]) == 1
    assert "pip install librosa" in capsys.readouterr().err
    assert not library.exists()
    # With the tempo given, only structure is missing: one section and a note.
    assert main(["stems", str(stems_dir), "--title", "T", "--bpm", "120", "--library", str(library)]) == 0
    assert "pip install librosa" in capsys.readouterr().out
    assert [s["name"] for s in read_json(library / "songs" / "t" / "song.json")["sections"]] == ["T"]


def test_split_without_demucs_explains_what_to_install(tmp_path, library, monkeypatch, capsys):
    monkeypatch.setattr(separate.importlib.util, "find_spec", lambda name: None)
    mix = write_audio(tmp_path / "mix.wav", tone(2))
    assert main(["split", str(mix), "--title", "T", "--bpm", "120", "--library", str(library)]) == 1
    assert "pip install demucs" in capsys.readouterr().err
    assert not library.exists()


def test_split_continues_like_stems(tmp_path, library, monkeypatch):
    """The demucs call itself is replaced; everything after it is real."""
    def fake_separate(audio_path, out_dir, say=print):
        for index, name in enumerate(["bass", "drums", "other", "vocals"]):
            write_audio(out_dir / "htdemucs" / audio_path.stem / f"{name}.wav", tone(4, 110 * (index + 1)))
        return sorted((out_dir / "htdemucs" / audio_path.stem).glob("*.wav"))

    monkeypatch.setattr(separate, "separate", fake_separate)
    mix = write_audio(tmp_path / "Full Mix.wav", tone(4))
    sections = tmp_path / "s.json"
    sections.write_text('[{"name": "All", "beat": 0}]')
    assert main(["split", str(mix), "--title", "Split Me", "--bpm", "90", "--sections", str(sections),
                 "--library", str(library)]) == 0
    song = read_json(library / "songs" / "split-me" / "song.json")
    assert [(s["role"], s["file"]) for s in song["stems"]] == [
        ("bass", "bass.flac"), ("drums", "drums.flac"), ("other", "other.flac"), ("vocals", "vocals.flac")]
    assert song["lengthBeats"] == 6.0


@pytest.mark.skipif(not HAVE_DEMUCS, reason="demucs not installed")
def test_split_with_real_demucs(tmp_path, library):
    mix = write_audio(tmp_path / "mix.wav", np.stack([tone(6, 110) + tone(6, 440)] * 2, axis=1))
    assert main(["split", str(mix), "--title", "Real", "--bpm", "120", "--library", str(library)]) == 0
    song = read_json(library / "songs" / "real" / "song.json")
    assert {s["role"] for s in song["stems"]} <= {"drums", "bass", "vocals", "other"}


# ---------------------------------------------------------------- autodetection

def test_label_segments_groups_similar_vectors():
    from guitarrero_prep import autodetect
    a, b = np.array([1.0, 0.0, 0.2]), np.array([0.0, 1.0, -0.3])
    assert autodetect.label_segments(np.stack([a, b, a * 3, b + 0.05, -a])) == [0, 1, 0, 1, 2]
    assert [autodetect.label_name(n) for n in (0, 1, 25, 26)] == ["A", "B", "Z", "A2"]


def click_song(bpm=120.0, bars=32, lead_in=0.25, rate=22050):
    """Clicks on every beat over a chord that changes every 8 bars (A B A B)."""
    beat = 60.0 / bpm
    total = int((lead_in + bars * 4 * beat) * rate)
    y = np.zeros(total, dtype="float32")
    t = np.arange(total) / rate
    click = np.hanning(200).astype("float32") * np.sin(2 * np.pi * 2000 * np.arange(200) / rate)
    for n in range(bars * 4):
        start = int((lead_in + n * beat) * rate)
        y[start:start + 200] += 0.8 * click[: total - start][:200]
    chords = {0: (220.0, 277.18, 329.63), 1: (174.61, 220.0, 261.63)}
    for block in range(bars // 8):
        a, b = int((lead_in + block * 32 * beat) * rate), int((lead_in + (block + 1) * 32 * beat) * rate)
        for frequency in chords[block % 2]:
            harmonics = 1 if block % 2 == 0 else 4  # B is brighter as well
            for h in range(1, harmonics + 1):
                y[a:b] += (0.1 / h) * np.sin(2 * np.pi * frequency * h * t[a:b]).astype("float32")
    return y, rate


@needs_librosa
def test_detect_tempo_and_first_beat():
    from guitarrero_prep import autodetect
    y, rate = click_song()
    bpm, first = autodetect.detect_tempo(y, rate)
    assert bpm == round(bpm, 2)
    assert bpm == pytest.approx(120, abs=1.0)
    period = 60.0 / bpm
    # The first beat is on the click grid (which starts at 0.25 s), within the tracker's resolution.
    distance = (first - 0.25) % period
    assert min(distance, period - distance) < 0.06


@needs_librosa
def test_detect_structure_is_bar_aligned_and_labelled():
    from guitarrero_prep import autodetect
    y, rate = click_song()
    sections = autodetect.detect_structure(y, rate, 120.0, 0.25, 4.0, 128.0)
    assert sections[0]["name"] == "A" and sections[0]["beat"] == 0.0
    beats = [s["beat"] for s in sections]
    assert beats == sorted(set(beats)) and all(b % 4 == 0 and b < 128 for b in beats)
    assert len(sections) >= 2 and {32.0, 64.0, 96.0} & set(beats)
    assert all(s["color"] in core.PALETTE for s in sections)
    by_name = {}
    for s in sections:
        assert by_name.setdefault(s["name"], s["color"]) == s["color"]  # one colour per name

    short = autodetect.detect_structure(y[: rate * 8], rate, 120.0, 0.25, 4.0, 15.5)
    assert short == [{"name": "A", "beat": 0.0, "color": core.PALETTE[0]}]


@needs_librosa
def test_stems_autodetects_tempo_and_structure(tmp_path, library):
    y, rate = click_song()
    write_audio(tmp_path / "stems" / "mix.wav", y, rate)
    assert main(["stems", str(tmp_path / "stems"), "--title", "Auto", "--library", str(library)]) == 0
    song = read_json(library / "songs" / "auto" / "song.json")
    assert song["bpm"] == pytest.approx(120, abs=1.0) and song["bpm"] == round(song["bpm"], 2)
    assert 0 <= song["audioOffsetSeconds"] < 1.0
    assert song["lengthBeats"] == pytest.approx(128, abs=3)
    assert song["sections"][0]["beat"] == 0.0 and song["sections"][0]["name"] == "A"
    assert song["stems"] == [{"name": "Mix", "role": "mix", "file": "mix.flac"}]
