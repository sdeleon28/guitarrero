"""Command line of guitarrero-prep. Each command imports its implementation lazily."""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

from . import core
from .library import DEFAULT_LIBRARY


def build_parser() -> argparse.ArgumentParser:
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--library", metavar="DIR", default=DEFAULT_LIBRARY, type=Path,
                        help=f"library folder (default: {DEFAULT_LIBRARY})")

    song = argparse.ArgumentParser(add_help=False)
    song.add_argument("--title", metavar="T", required=True, help="song title (its id is derived from it)")
    song.add_argument("--bpm", metavar="N", type=float,
                      help="tempo; detected with librosa when omitted")
    song.add_argument("--offset", metavar="SECONDS", type=float,
                      help="where beat 0 falls in the audio (default: 0 with --bpm, "
                           "the first detected beat without)")
    song.add_argument("--sections", metavar="FILE", type=Path,
                      help='JSON list of sections like song.json: [{"name", "beat", "color"}]; '
                           "detected with librosa when omitted")
    song.add_argument("--time-signature", metavar="N/D", default="4/4", help="default: 4/4")

    parser = argparse.ArgumentParser(
        prog="guitarrero-prep",
        description="Prepare songs on the Mac for the Guitarrero guitar app.")
    commands = parser.add_subparsers(dest="command", metavar="COMMAND", required=True)

    bitwig = commands.add_parser(
        "bitwig", parents=[common], help="songs and a setlist from a Bitwig markers export",
        description="Read a Bitwig markers export written by GroupCtl. Markers named '{ Title' and "
                    "'}' delimit songs and the markers between them are sections; a project with no "
                    "{ } pair is a single song titled after the project. A song whose title starts "
                    "with a number, such as '01-TA-INCENDIAO', is launched by the note of "
                    "that number.")
    bitwig.add_argument("markers", metavar="MARKERS_JSON", type=Path)
    bitwig.add_argument("--stems", metavar="DIR", type=Path,
                        help="folder holding one folder of stems per song, each named after its "
                             "song, bounced from the song's { marker and holding a tempo.txt with "
                             "the song's tempo; or, for a project with a single tempo, stems "
                             "bounced from the start of the timeline, which are cut to every song")
    bitwig.add_argument("--song", metavar="NAME", action="append", dest="songs",
                        help="import this song alone, by its title or the name of its folder of "
                             "stems, leaving the other songs as they are and their folders of stems "
                             "unread, so only this song's stems have to be on the disk; give it "
                             "again for each further song")
    bitwig.add_argument("--anchor", metavar="SECTION",
                        help="for a song already in the library that gained or lost bars at its "
                             "start: move its takes, tones and automation as far as this section "
                             "moved (by default they move when every section moved alike)")
    bitwig.add_argument("--setlist", metavar="NAME", help="setlist name (default: the project name)")
    bitwig.add_argument("--replace-setlist", action="store_true",
                        help="overwrite the setlist if it already exists (by default an existing "
                             "setlist is left untouched, since it can be edited in the app)")

    commands.add_parser("stems", parents=[common, song], help="one song from a folder of stems",
                        description="Make one song from a folder of stems that all start together."
                        ).add_argument("dir", metavar="DIR", type=Path)

    commands.add_parser("split", parents=[common, song],
                        help="one song from a full mix, separated into stems with demucs",
                        description="Separate a full mix into drums, bass, vocals and other with "
                                    "demucs (htdemucs), then continue like 'stems'."
                        ).add_argument("audio", metavar="AUDIO_FILE", type=Path)

    midi = commands.add_parser(
        "midi", help="clips that launch the songs from the master session",
        description="For every folder of stems in PROJECT_DIR whose name starts with a number, "
                    "write PROJECT_DIR/midi/<folder>.mid: one bar holding a short note of that "
                    "number, which launches the song in the app when placed where it starts in "
                    "the master session.")
    midi.add_argument("project", metavar="PROJECT_DIR", type=Path)
    midi.add_argument("--channel", metavar="N", type=int, default=16, help="MIDI channel (default: 16)")

    commands.add_parser("list", parents=[common], help="print the songs and setlists in the library",
                        description="Print the songs and setlists in the library.")
    return parser


def main(argv=None) -> int:
    args = build_parser().parse_args(argv)
    library_dir = args.library.expanduser() if hasattr(args, "library") else None
    try:
        if args.command == "bitwig":
            from . import bitwig
            bitwig.run(args.markers, library_dir, args.stems, args.setlist, args.replace_setlist,
                       only=args.songs, anchor=args.anchor)
        elif args.command in ("stems", "split"):
            from . import songprep
            options = dict(bpm=args.bpm, offset=args.offset, sections_file=args.sections,
                           time_signature=core.parse_time_signature(args.time_signature))
            if args.command == "stems":
                songprep.run_stems(args.dir, library_dir, args.title, **options)
            else:
                songprep.run_split(args.audio, library_dir, args.title, **options)
        elif args.command == "midi":
            from . import midi
            midi.run(args.project, args.channel)
        elif args.command == "list":
            from . import library
            print(library.describe(library_dir))
    except core.PrepError as error:
        print(f"guitarrero-prep: {error}", file=sys.stderr)
        return 1
    except ImportError as error:  # numpy / soundfile themselves
        print(f"guitarrero-prep: missing Python package '{error.name}'. Install the requirements with: "
              f"pip install -r {Path(__file__).with_name('requirements.txt')}", file=sys.stderr)
        return 1
    return 0
