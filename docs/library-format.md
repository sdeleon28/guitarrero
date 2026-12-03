# Guitarrero library format

A *library* is a folder holding everything Guitarrero knows about: songs,
setlists and tones. The Mac and the phone each have one and keep them
identical by syncing, so anything can be edited on either device.

    <library>/
      songs/<song-id>/song.json     the imported song: tempo, structure, stems (written by the prep tool)
      songs/<song-id>/<stem>.flac   audio referenced by song.json
      songs/<song-id>/user.json     what the app adds to a song: tones, automation, mix, launching note
      songs/<song-id>/takes/guitar.flac   the reference take: the dry guitar recorded against the song (24-bit mono, frame 0 on beat 0)
      songs/<song-id>/takes/takes.json    takes recorded round loops, still to be chosen between
      songs/<song-id>/takes/<group>-<n>.flac   one of those takes (24-bit mono, frame 0 on its loop's first beat)
      setlists/<setlist-id>.json    an ordered list of songs
      tones/<tone-id>.json          the tone library
      boards/<board-id>.json        pedalboards: sets of four tones that go together
      bitwig/<project>.json         marker exports written by GroupCtl (Mac only, not synced)
      .guitarrero/                  this device's private state (sync base, hash cache, trash; not synced)

Ids are lowercase slugs (`[a-z0-9-]+`). The Mac library is `~/Music/Guitarrero`,
shared by the Guitarrero Mac app, the prep tool and GroupCtl; on the phone it is
the app's Documents folder.

Every JSON document has `"format": 1`. Readers ignore keys they do not know and
writers preserve them, so newer versions can add fields without breaking older
libraries.

## song.json

```json
{
  "format": 1,
  "id": "come-out-and-play",
  "title": "Come Out And Play",
  "bpm": 158.0,
  "timeSignature": [4, 4],
  "lengthBeats": 512.0,
  "audioOffsetSeconds": 0.0,
  "programChange": 3,
  "sections": [
    { "name": "Intro",    "beat": 0.0,  "color": "#d92e24" },
    { "name": "Estrib 1", "beat": 64.0, "color": "#5761c6" }
  ],
  "stems": [
    { "name": "Drums",  "role": "drums",  "file": "drums.flac" },
    { "name": "Guitar", "role": "guitar", "file": "guitar.flac", "color": "#e0352b" }
  ]
}
```

- Beats are quarter notes counted from the start of the song. Tempo and time
  signature are constant for the whole song.
- `sections` are sorted by `beat`; the first is at beat 0 and each lasts until
  the next one (the last until `lengthBeats`). A song without structure has a
  single section named after the song.
- `audioOffsetSeconds` is the position inside the audio files where beat 0
  falls (0 for Bitwig exports; non-zero when tempo was detected from a mix).
  All stems of a song share length, sample rate and offset.
- `programChange` (optional, 1..127) is the number of the MIDI note that
  launches the song, as it was imported (the name is kept from when songs were
  launched by program change). The prep tool gives one to a song of a Bitwig project whose
  title starts with a number, which is that number: `01-TA-INCENDIAO` is
  launched by note 1 and `09-DESTELLO` by 9. It launches the song
  unless the player gave it another in the app, which keeps its choice in
  `user.json`.
- `role` is one of `drums`, `bass`, `vocals`, `guitar`, `keys`, `click`,
  `other`, `mix`. Live guitar mode mutes everything; practice mode mutes
  nothing by default. `stems` may be empty (structure only).
- A stem's `color` (optional) is the colour of its fader in the mixer. The prep
  tool gives one to a stem whose name contains, in any case, one of these, the
  first that matches winning: `bass` blue `#2f6fe6`, `vox` cyan `#00e0d6`,
  `click` yellow `#f0d000`, `keys` light blue `#7ab8ff`, `glaze` magenta
  `#e63cc8`, `maqueta` white `#f2f2f2`, `fx` dark cyan `#008a96`, `gtr` or
  `guitar` red `#e0352b`, `drums`, `drms` or `bat` (bata, batería) green
  `#3aa655`. A stem without one is drawn in the mixer's neutral
  grey. The colour can be changed in the app, which keeps its choice in
  `user.json`.
- Audio is FLAC (16 or 24 bit) or WAV, mono or stereo, any sample rate.
- Unknown keys must be ignored by readers.

## setlists/<id>.json

```json
{ "format": 1, "id": "niceto-2026-11", "name": "Niceto", "songs": ["come-out-and-play", "self-esteem"],
  "levels": { "guitars": 0.9, "backing": 0.7 } }
```

- `levels` are the group faders of the mixer, the same for every song of the
  set: `guitars` is the level of the tones together (what goes to the front of
  house; in live mode the master), `backing` that of the stems together. Both
  are linear gains, 1.0 when left out. With no setlist chosen the app keeps
  levels of its own, on the device.

## songs/<id>/user.json

Written by the app. Re-importing a song keeps its tones and automation; the
prep tool only moves what is placed on beats, along with the takes, when the
song comes back with bars added or taken away at its start (every section it
had moved by the same number of beats, or as far as the one named with
`--anchor`). The reference take then gets that much silence in front (or loses
as much from its start), a switch or point on beat 0 stays there too, and a
`structure` takes the new sections in front of the first one that moved.

```json
{
  "format": 1,
  "programChange": 3,
  "slots": [
    { "tone": "rhythm-5150", "fader": 0.8 },
    { "tone": "lead", "fader": 1.0, "color": "#f0d000" }
  ],
  "guitars": { "color": "#e0352b" },
  "switches": [ { "beat": 0.0, "slot": 0 }, { "beat": 64.0, "slot": 1 } ],
  "automation": [
    { "slot": 1, "param": "delay.mix", "points": [ [64.0, 0.0], [72.0, 0.4] ] }
  ],
  "volume": [ [0.0, 0.0], [16.0, 1.0] ],
  "stems": { "drums.flac": { "gain": 0.8, "mute": false, "color": "#2f6fe6" } },
  "structure": {
    "lengthBeats": 136.0,
    "sections": [ { "name": "Intro", "beat": 0.0, "color": "#009c44" },
                  { "name": "Intro", "beat": 16.0, "color": "#d82e22" } ]
  }
}
```

- `programChange` (1..127) is the note that launches the song. Without it the
  song answers to the one its `song.json` gives it, and without that to its
  position in the active setlist (first song = 1). Note 0 launches nothing.
- `slots` are the song's tones, at most four, each naming a tone from the
  library. `fader` is the slot's mix level and is not automatable.
- `guitars` and `backing` are the groups of the mixer. Their levels belong
  to the setlist (see above); here they only keep the colour of their faders.
  A `fader` in them comes from an earlier version, when each song had its own
  group levels, and is ignored.
- `switches` say which slot is live from a beat onwards. Before the first
  switch slot 0 is live. Slot `-1` is none: from there the guitar is silent,
  while what the tone before it left ringing rings out. A version that does
  not know it skips the switch, so the tone before it carries on.
- `automation` holds one lane per slot and control. `param` is the control's
  key in that slot's tone (`delay.mix`, or `delay.on` for a block's switch).
  Values are 0..1, interpolated linearly between points (a switch, or a
  control that is one of a few choices such as a note length, steps). A
  lane overrides the tone's own value from its first point onwards. A lane
  whose block the tone no longer has is kept but not played. Lanes written
  before chains existed (`delayMix`) are converted when read.
- `volume` is the guitar's volume pedal, after every tone and before the
  guitars' group fader, whichever tone is live: `[beat, position]` points,
  0 silent and 1 full (the gain is the position squared), interpolated
  linearly, two on one beat making a jump. Before the first point the guitar
  is at full. Left out, it is at full throughout. It is followed only while
  the song plays.
- `stems` holds the practice mix, keyed by stem file.
- `structure`, when there is one, is the song as the player laid it out on the
  Play screen, in place of the length and sections of its `song.json`: bars
  added or taken away at the end, stretches coloured. Sections are as in
  `song.json`; the colours offered are Bitwig's 27, so GroupCtl can light any
  of them on the Launchpad. A section cut in two by a colour goes on under its
  name. Left out, or without sections or a length, the song is as imported.
- `color`, on a slot, on `guitars`, on `backing` or on a stem, is the colour
  the player gave that fader in the mixer. Left out, a stem's fader is the
  colour its `song.json` gives it and the tones' faders are red.

## songs/<id>/takes/takes.json

Recording with the loop on puts each pass round the loop into a take of its
own. The takes of one loop are a *group*; its *comp* says which take plays
where across the loop, and the reference take (`guitar.flac`) has the comp
rendered into it, so playing a song never needs this file. Committing a group
deletes its takes and its entry; with no groups left the file goes too.

```json
{
  "format": 1,
  "nextGroup": 3,
  "groups": [
    {
      "id": "loop-2",
      "start": 32.0,
      "end": 48.0,
      "takes": ["loop-2-1.flac", "loop-2-2.flac", "loop-2-3.flac"],
      "comp": [[32.0, 40.0, 2], [40.0, 48.0, 0]]
    }
  ]
}
```

- `start`, `end` – the loop, in beats.
- `takes` – the takes' files beside this one, in the order they were recorded.
  A name that is not a plain `.flac` file name drops the group.
- `comp` – `[start, end, take]` stretches in beats, `take` counting from 0.
  It is read as a series of choices over the newest take, so a comp with gaps,
  overlaps or takes that are not there still comes out whole.
- `nextGroup` – numbers the next group, so a group's files never take the
  name of one that went before.

## tones/<id>.json

A tone is a chain of blocks, played from first to last.

```json
{
  "format": 2,
  "id": "rhythm-5150",
  "name": "Rhythm 5150",
  "chain": [
    { "id": "gate",  "type": "gate",  "on": true,  "params": { "threshold": 0.45 } },
    { "id": "boost", "type": "boost", "on": true,  "params": { "drive": 0.05, "tone": 0.55, "level": 0.45 } },
    { "id": "amp",   "type": "amp",   "choice": "modern-raw", "on": true, "params": { "gain": 0.6, "bass": 0.5 } },
    { "id": "cab",   "type": "cab",   "choice": "mesa-os-4x12", "on": true, "params": {} },
    { "id": "delay", "type": "delay", "on": false, "params": { "time": 0.625, "feedback": 0.3, "mix": 0.25 } }
  ]
}
```

- `style` (optional) is a label to browse by, such as `Metalcore` or `Clean`.
  `instrument` is `guitar` unless the tone says `bass`.
- `mod` (optional) names the one control that the mod strip and an expression
  pedal move, and how far: `{ "control": "delay.mix", "from": 0.05, "to": 0.5 }`.
  The bottom of the strip gives `from`, the top `to`; `from` may be the larger.
- `type` is a kind of block from the app's catalogue (`gate`, `transpose`,
  `comp`, `soften`, `wah`, `filter`, `boost`, `amp`, `cab`, `geq`, `chorus`,
  `phaser`, `stutter`, `lfo`, `delay`, `reverb`, `volume`, `pan`). `choice` picks
  the variant for kinds that have variants: which amp, which cabinet.
- `transpose`'s `shift` is one of 25 steps, -12 to +12 semitones; 0, in
  the middle, leaves the guitar as it is. `downtuner` and `uptuner`, an
  octave down and up with only a `mix`, came before it: they still play in
  the tones that have them, and are no longer offered.
- `geq` is the ten-band graphic EQ. The EQ before it, `eq` (low cut, mid, mid
  frequency, high cut), is no longer made: a block of that type is read as a
  `geq` under the same id, its faders set to the nearest curve, and is written
  that way the next time the tone is saved.
- An `lfo` leaves the sound alone and moves up to four other controls of the
  tone. `targets` lists the key of the control each of its routes moves, an
  empty string for a route not in use: `"targets": [ "filter.cutoff", "",
  "volume.level" ]`. Each route moves its control over a range of its own
  around where the control is set: from `start1` (to `start4`) at the bottom
  of the wave to `amount1` (to `amount4`) at the top, 0.5 being where it is
  set, 1 all the way up and 0 all the way down. A tone written before routes
  had a start has none, which reads as 0.5. The wave goes from the start of
  every range to its end; `size` (0.5 for the whole range, up to twice it)
  stretches or squeezes how far along the ranges it goes and `offset` (0.5
  for none) slides it along them. `depth` says how much of it all is heard,
  none leaving every control where it is set. Its cycle is a
  note length from 2 bars to 1/32 (`length`), counted from the start of the
  song so that it moves the same way at the same bar every time, or `Free` at
  a `rate` of 0.05 to 20 Hz. Its `shape` is sine, triangle, square, ramp up,
  ramp down, random (a new place each cycle) or drift (glides to one), unless
  `drawn` is 1: then the wave is the player's own, `point1` to `point16` (0..1)
  spread evenly over the cycle and joined by straight lines. A
  switch, or one of the LFO's own controls, cannot be a target. Another
  block's `targets` mean nothing and are not written.
- `id` is unique within the tone. A second block of a kind gets a suffix
  (`delay-2`). Automation refers to blocks by this id, so it stays the same
  when a block is moved.
- `params` holds the block's controls by stable id, each 0..1; a control that
  is missing takes its default. `on` is the block's own switch. A control that
  is one of a few choices, such as a note length (the delay's `time`, the
  stutter's `rate`), has them evenly spaced over 0..1 and takes the nearest. A
  note length is counted at the tempo of the song being played, or 90 bpm when
  there is none.
- A control is addressed by key: `blockId.paramId` (`amp.gain`), or
  `blockId.on` for a block's switch.
- A block of an unknown `type`, an unknown `choice` or an unknown control is
  kept in the file but left out of the sound, so a tone made on a newer
  version still loads on an older one. This is also how splits will arrive: as
  a block type that holds further chains.

Tones written before chains existed (`"format": 1`, with `amp`, `cab` and one
flat `params` object) are read as the fixed chain they used to be: gate, comp,
boost, amp, cab, eq, stutter, delay, reverb, volume, each block's id being its
type. They are saved in the form above the next time they change.

## boards/<id>.json

```json
{
  "format": 1,
  "id": "metalcore-board",
  "name": "Metalcore",
  "instrument": "guitar",
  "slots": [
    { "tone": "metalcore-rhythm", "fader": 1.0 },
    { "tone": "metalcore-lead", "fader": 1.0 },
    { "tone": "metalcore-clean", "fader": 1.0 },
    { "tone": "metalcore-ambient", "fader": 1.0 }
  ]
}
```

A pedalboard is what a song's `slots` hold, saved under a name: up to four
tones of the library, by id, with their levels. Loading a board into a song
copies these into the song's `slots`; the two are independent afterwards. An
empty `tone` is an empty slot.

The preset tones and boards the app comes with are copied into a library once.
What a library has been given is noted in `.guitarrero/presets.json`, so a preset
the player changed or deleted is not put back.

## Bitwig markers export (GroupCtl → prep tool)

GroupCtl rewrites `~/Music/Guitarrero/bitwig/<project name>.json` whenever the
markers, tempo or time signature of the open project change:

```json
{
  "format": 1,
  "project": "Setlist Niceto",
  "bpm": 158.0,
  "timeSignature": [4, 4],
  "markers": [
    { "beat": 0.0,   "name": "{ Come Out And Play", "color": "#d92e24" },
    { "beat": 64.0,  "name": "Estrib 1",            "color": "#5761c6" },
    { "beat": 512.0, "name": "}",                   "color": "#808080" }
  ]
}
```

Markers follow GroupCtl's convention: a name starting with `{` opens a song
(the rest is its title), one starting with `}` closes it, anything between is
a section. A project with no complete `{ }` pair is one song spanning all of
its markers, titled after the project; its length runs to the end of the audio
(or to the last marker when there is no audio).

`bpm` is the tempo at the playhead when the export was written, which says
little about a project whose tempo changes from song to song. The prep tool
therefore reads the stems in one of two layouts:

    <stems>/<song>/<stem>.wav    one folder per song, bounced from its { marker
    <stems>/<song>/tempo.txt     that song's tempo
    <stems>/<stem>.wav           the whole timeline, bounced from its start

- With a folder per song, a folder belongs to the song whose id is the slug of
  the folder's name (`01 ta incendiao` and `01-TA-INCENDIAO` are the same
  song). Frame 0 of every stem is the song's `{` marker; the stems are kept
  whole, so they may ring out past the `}` marker. `tempo.txt` holds the song's
  tempo in beats per minute and nothing else (`85`, `92.5`; a decimal comma and
  a trailing `bpm` are accepted) and `bpm` is not used. The tempo has to be
  constant within the song. A song of the export that has no folder is
  skipped: nothing is written for it, what the library already holds of it
  stays as it is, and a setlist written by that run lists it only if the
  library has it.
- With bounces of the whole timeline, each is cut to every song at `bpm`,
  which only suits a project with a single tempo.

A song that is given no new audio keeps the audio of an earlier import and the
tempo that came with it.

The prep tool can be told to import some songs of the export alone
(`--song`, by title or folder name, compared as slugs). The others are then
treated as songs without a folder: nothing of theirs is read or written, not
even their folders of stems, which may be missing files or hold ones that are
not on the disk. A song asked for this way has to have its folder.

Whichever way its audio comes, a song whose title starts with a number from 1
to 127 gets that number as its `programChange`: `{ 01-TA-INCENDIAO` gives 1,
`{ 09 Destello` gives 9, `{ Bises` gives none.

## Sync

One machine runs `guitarrero-server` on its library; in practice the Mac where
songs are prepared. Every other copy of the app keeps its own library in step
with the server's, so anything made on one device turns up on the others. On
the server's own machine the app, the plugin and the prep tool simply use the
server's folder, and pick up changes from the folder itself.

Requests carry the pairing code the server prints in an `X-Guitarrero-Key` header.
A server on the internet takes an access key there instead (see *Over the
internet* below).

- `GET /index.json`

  ```json
  {
    "format": 1,
    "device": "Studio Mac",
    "library": "/Users/me/Music/Guitarrero",
    "files": [
      { "path": "songs/come-out-and-play/song.json", "size": 812, "modified": 1794700800000, "hash": "9f2c0a1b44d0e7c3" }
    ]
  }
  ```

  Lists every file under `songs/`, `setlists/`, `tones/` and `boards/`. `library` is the
  folder being served, by which a device recognises its own library. `modified` is
  milliseconds since the Unix epoch; `hash` is the FNV-1a 64-bit hash of the
  content as 16 hex digits.
- `GET /files/<path>` returns a file.
- `PUT /files/<path>` stores one; the `X-Guitarrero-Modified` header carries its
  modification time, which the host keeps.
- `DELETE /files/<path>` removes one (the server moves it to `.guitarrero/trash`).

A device syncs by itself every twenty seconds or so and a few seconds after
anything is saved on it, as long as no song is playing. When the app opens, and
when it comes back to the front on the phone, it first catches up with the
server before the player starts; that wait shows only if it takes a moment, and
can be skipped, the sync carrying on behind. It remembers the hash
of every file as of its last successful sync with the server (the *base*) and
compares three states per file:

| here      | server    | action                                   |
|-----------|-----------|------------------------------------------|
| unchanged | unchanged | nothing                                  |
| changed   | unchanged | upload                                   |
| unchanged | changed   | download                                 |
| deleted   | unchanged | delete on the server                     |
| unchanged | deleted   | delete here                              |
| deleted   | changed   | download (an edit outlives a delete)     |
| changed   | deleted   | upload                                   |
| changed   | changed   | same content: nothing; otherwise the more recently modified copy wins and the other is kept under `.guitarrero/conflicts` |

A file that is new on one side counts as changed there. After a sync both
libraries hold the same files.

A device's first sync with a server has no base. When both already hold
libraries and they differ, the app asks once how to start: *send this library*
(the server becomes a copy of the device: what only the server has is deleted
there and what differs is sent), *take the server's* (the other way round), or
*keep both* (the table above with no base: everything from both sides, the newer
edit winning where a file differs). Replaced copies are kept under
`.guitarrero/conflicts` on the device and removed files in the trash. The choice
is kept, as `syncStart-<host>` in the app's settings, until a first sync
completes; the base is only written then, so a first sync that is stopped part
way carries on as chosen. When one side is empty, or both match, nothing is
asked, and a side is never made a copy of an empty library.

No sync runs in live mode, not even one asked for: one under way stops, a
computer hosting the library answers `503`, and changes that already arrived
are loaded only after leaving live mode.

The transport is plain HTTP with a six-digit code, which suits a home network.

### Over the internet

The protocol is the same; what changes is the key and the transport.

- `guitarrero-server new-key` (the Go server, `server-go/`) makes an *access
  key* such as `kzdd7-dkeee-8r2mk-5536c-af4ee`: 25 characters from
  `abcdefghjkmnpqrstuvwxyz23456789`, about 124 bits, shown once. The server
  keeps only the SHA-256 of the key without its dashes and spaces, in lower
  case, as `accessKeyHash` in `.guitarrero/server.settings`, so a key may be
  typed in capitals or without dashes. While it has one, the server takes only
  that key, in the same `X-Guitarrero-Key` header, and refuses the pairing code.
  Running `new-key` again replaces the key; `forget-key` goes back to the code.
- The address starts with `https://` (`https://203.0.113.7`, port 443 unless
  given). The app then speaks to the server through the system's HTTP stack,
  which checks the server's certificate as a browser would; the server sits
  behind a proxy that holds that certificate. Plain addresses keep the home
  network's plain HTTP, and the app sends an access key only over `https://`.
