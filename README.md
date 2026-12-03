# Guitarrero

A live guitar rig for iPhone: plug an audio interface into the phone, bring a
guitar, and the phone does the rest of the set. It holds your setlists, follows
each song from start to finish, switches your tones where you told it to
switch, and launches the right song when the band's rig sends its note.

The same app runs on the Mac, where songs are prepared, and the two keep one
library of songs, setlists and tones in sync.

## What it does

- **Play** shows the current song as pads, one per bar or group of bars,
  coloured by section as GroupCtl paints them on the Launchpad. Tap a pad to
  play from it; while playing, a tap jumps there at the next bar line. A pad
  is as wide as it is long and names the tones heard in it, or Mute where
  the guitar is left silent. Tap Range, top right, and then the first and
  last pad of a stretch to pick it; the pads outside it dim. Hold Range, or
  tap Clear range over the pads, to let go of it. While a range is picked,
  Bitwig's colours sit top right over the pads, three rows of nine as GroupCtl
  lights them on the Launchpad: tap one to colour the range, cutting the
  sections at its ends (a piece cut off keeps its section's name). The + and -
  tiles under the pads, bottom right, add a pad's worth of bars to the end of
  the song, carrying on its last section, or take the last pad away; they stay
  put to be tapped over and over. Both are kept in the song's `user.json`, so
  re-importing the song leaves them, and both are undone like any edit.
  On the Mac, Shift-click a pad to pick the range from the last pad tapped
  to it, as in a file browser or a DAW.
  Option-click a pad to pick its whole section as the range.
  On the phone, tap Section, beside Range, and then a pad to do the same.
  Hold a tone to give it those bars; hold it again to leave them silent.
  Hold Fade in or Fade out to fade the guitar across the range, and hold it
  again to take the fade off; the fade is drawn on the pads. It works like a
  volume pedal after every tone, so it carries across tone changes and leaves
  every fader where you put it. Drag a pad up or down to turn the guitar up
  or down across it, read in dB as you go; dragging any pad of the range sets
  the whole range at once. Loop turns going round the range on and off, and
  a bar along the top of its pads shows it is on; none of the above needs
  it. Copy, beside Range, puts the range onto other bars: tap it, then
  press the pad the copy should start on. Where it would land is outlined
  and follows the finger, and it is copied only when the finger comes up
  (off the pads, nothing is). On the Mac, Cmd-drag a pad of the range to
  carry the range by it. The copy takes the tones, the automation, the
  fades and the reference take, crossfaded at its ends, in place of what
  the bars had; loops with takes there are committed first. On a phone the
  zoom buttons step aside while a range is picked, and < and > and the modes
  sit on the title's line, below the rest, so none of them is left out. The zoom goes from 32 bars a pad
  down inside the bar, to half bars, beats and on to a sixteenth of a bar;
  once the rows no longer fit they scroll, by the bar on their right, and
  follow the playhead. The space bar plays
  and stops.
- **Undo and save.** Edits to a song (tones given to bars, fades, levels,
  faders, automation, recordings, copies, takes chosen or committed) are kept
  in memory, song by song, until saved with Save, beside the kill switch on
  every screen, or Cmd-S; another song can be opened meanwhile and the edits
  are there on coming back. U or Cmd-Z undoes, Ctrl-R or Cmd-Shift-Z redoes,
  each song with its own steps. Quitting with edits not saved asks first.
  Alt-Enter (or Ctrl-Cmd-F) toggles full screen.
- **Curves.** Tap Curves, beside Copy, to draw the range's automation across
  the whole width of the pads: four or eight bars at a time, on a grid of
  beats down to sixteenths (or none), finer the more room there is. A chip
  picks the lane: any control of any of the song's tones (+ lists them, the
  tones playing in the range first and each tone's mod strip control at the
  top), or the guitar's volume, where the fades and pad levels are drawn too.
  Draw sweeps values across the cells the finger goes through, Line draws a
  straight line (Shift keeps it level), and Points moves points one by one,
  adds one with a tap, takes one away with a double tap, and moves the segment
  between two up or down whole. A double tap elsewhere puts that cell back as it
  was. Shape ramps a lane up or down across the range, holds it, puts it back
  as it came in, or clears it. The lane goes back to what it did before at the
  end of whatever was drawn; the tone's own setting is the dashed line, and
  switches and note lengths step rather than glide. The reference take is drawn
  faintly behind, the tones playing along the foot, and the stretches where the
  lane's tone is not playing are dimmed (it still moves, and its tails ring).
  Stopped, the control follows the finger to be heard; each gesture is one undo
  step and is heard at once. < and > step the range through the song phrase by
  phrase while drawing, and pads with a control drawn to move are marked with a
  small wave. In the tone builder, hold a control and choose *Draw in this
  song* to open its lane.
- **Tones.** A song has up to four tones, lettered A to D. One guitar input
  feeds all of them. Drag a tone onto another letter to move it there (the
  two swap if both are taken), or Cmd-drag to put a copy of it there, a tone
  of its own to change apart from the original. Drag it up off the letters
  to take it out of the song: the bars it played go silent, and the tone
  stays in the library. Switching is click free and the old tone's delay and
  reverb ring out under the new one. The Tones screen lists the song's tones
  first, A to D, and then the rest of the library.
- **Tone builder.** A tone is a chain of blocks: gate, a transpose that
  moves the guitar by whole semitones, from an octave down to an octave up,
  chords included, a few milliseconds late (Mix below full brings the guitar
  back under it, as an octave or harmony pedal), compressor, a softener
  that takes the pick's attack off each note, a wah that can be parked, moved
  from the mod strip or left to follow the playing, a resonant filter (low,
  band or high pass), boost, amp, cabinet, ten-band graphic EQ, stereo chorus,
  phaser, stutter, delay, reverb, volume, pan, in any order and any number. Times are note lengths, picked from 1/32 to 1/2 and
  counted at the tempo of the song (90 bpm with no song), so the delay's
  repeats and the stutter's chops land on the beat in every song. The builder
  shows the whole chain from above; drag a block to move it, drag one up from
  the palette to add it, drag it off the chain to remove it, tap it to get its
  controls.
- **LFO.** An LFO block moves up to four controls of any other blocks back
  and forth: a filter's cutoff, a phaser's position, the volume for a
  tremolo, the pan for the guitar to cross from side to side, or anything else.
  As in Serum, the range a control is moved over belongs to the control: a
  lane along the foot of its bar, set where its effect is seen and read in its
  own units while dragged (*Cutoff 300 Hz → 2.4 kHz*). Drag either end, or
  from the control's menu swing it both ways around the setting or turn it
  round. The range goes with the setting, so automation and the mod strip
  still move the control. The LFO names the controls it moves, each a tap
  away, and acts on all their ranges at once: Size stretches or squeezes how
  far along them it goes (up to twice), Offset slides it along them, and
  Depth says how much of it is heard.
  Sine, triangle, square, ramps, random and drift shapes, a cycle tied to a
  note length (from 2 bars to 1/32, the same way at the same bar every time)
  or free in Hz, and phase. Hold any control and choose *Move with an
  LFO*, or open the LFO and tap *Move a control*. On each moved control a
  line shows where the LFO has it, and an open block's display follows.
- **Live displays.** An open block shows what it is doing to the guitar as it
  is played, in two views a tap apart. Levels: what goes in and what comes out
  scrolling past, how far the block is moving the level, and the threshold of
  a gate or a compressor. Spectrum: how loud the guitar is at each pitch
  going in and coming out, with the curve of the EQ or of the wah, whose peak
  is seen moving as it is played, drawn over it. Filters open on the
  spectrum, everything else on the levels.
- **Presets.** Ready-made tones for metalcore, punk, grunge, clean, reggae
  and modulation (a filter sweep, a surf tremolo, a sample-and-hold robot
  filter, a slow phaser, a drifting pad), each a starting point to change or
  copy.
- **Pedalboards.** A board is four tones that go together, with their levels.
  Build one in a song, save it, recall it in another; the app comes with a
  board for each style.
- **Mod strip.** Every tone names one control for the strip at the side of the
  Play screen, which is played like a mod wheel; a MIDI expression pedal moves
  the same control. The tone builder sets which control it is and how far it
  travels.
- **In the DAW too.** The same tone builder is a VST3 and AU plugin, *Guitarrero
  Tone*, reading and writing the same library. A project keeps its own copy of
  the tone it uses, so old mixes recall exactly; the plugin says when the
  library's version has moved on and updates on request. Sixteen macro knobs
  can each be tied to any control for the host to automate.
- **Practice, playback and live.** Practice plays the song's backing stems
  under your guitar. Playback plays them under your reference take instead,
  through the song's tones, so you can work on the sounds while the guitar
  plays itself. Live sends out the guitar and nothing else.
- **Mixer.** The backing and the song's tones, each a group: a fader for each
  stem and a mute, a fader for each tone, and one fader that moves the whole
  group. The two group faders belong to the setlist, so a tone sounds as loud
  in every song of the set: the guitars' is what goes to the front of house
  (in live mode, the master), the backing's sets the song against it. A stem's fader takes its
  colour from its name when the song is imported (bass blue, vox cyan, click
  yellow and so on); tap a fader's name to give it another.
- **Reference take.** In Playback, press Rec and then Play (or a pad) to
  record your dry guitar against the song, over what was there; stopping, or
  pressing Rec again, saves it. Recording counts in for two bars: the backing
  before the point you start from plays, and at the top of the song a click
  counts the beats. With a range picked and the loop off, the recording
  punches in at the range and out at its end, crossfading into the take on
  either side, and Play starts two bars before the range. Rec pressed while
  the song plays punches in at once (or at the range). While recording you
  hear yourself where the guitar is being written and the take everywhere
  else. The take's waveform is drawn across the pads, and grows on them as
  you record; the pads being written are ringed in red. Playback plays the
  take through the song's tones in place of the live input.
- **Takes round a loop.** With the loop on, a recording goes round the range
  into a take per pass, drawn on the loop's pads as it comes. The passes
  that went all the way round are kept, the newest playing; recording round
  the same loop again adds to them. Each pad of the loop shows the take it
  plays (T3, or T1+3 where it changes partway). Hold a pad of the loop and
  its takes drop down from it as lanes, each with its playing across the
  pad: tap a lane to play that take across the pad, or its number to play
  it across the whole loop. It is heard at once, even while the song plays,
  crossfaded where one take gives way to the next. Commit (in the lanes, or
  beside the fades while the range has takes in it) settles a loop as it
  sounds and deletes the takes it does not play; so does recording over it
  any other way.
- **Bounce.** Bounce, at the top of the mixer, renders the song to a 24-bit
  WAV file as Playback plays it: the full mix, the take through the tones
  over the backing, or the guitar alone through its tones. Every fader,
  mute, tone change, automation and fade is in it, and the tones ring out
  after the end. It runs in the background, showing how far along it is
  (tap it to stop), and writes to `bounces/` in the library, which is not
  synced; on the Mac the file is shown in the Finder.
- **Notes** launch songs: a note-on of note N, on channel 16 unless another
  is chosen in Settings, plays the Nth song of the setlist (or the song that
  was given that number, when it was imported or in the app); note 0 is
  ignored, and so are velocity, note-offs and program changes. A note is sent
  only when the master session's playhead crosses it, where a DAW sends the
  last program change again every time playback starts, and mixers take
  program changes as scene changes. With the
  band's click on a spare input, the app measures how late (or early) a
  note arrives against the click's own grid: move it by that much
  in the master session, or let the app start the song that far in.
  While a song a note launched counts in, its name covers the screen, white
  on black, pulsing with the count the band plays (1, 3, 1 2 3 4 with two bars
  of 4/4) and the count under it, fading to black until the band starts. The
  count-in is the song's preamble, the bars that open it as a section named
  after it, as GroupCtl names it; or the launch delay before beat 0.
- **Tuner**, which silences the guitar while it is open.
- **Kill switch.** The red button in the corner of every screen silences the
  guitar, and only the guitar: the backing keeps playing. The app starts muted
  and mutes itself whenever the audio route changes.
- **One library everywhere.** A small server on the Mac holds the library;
  the phone and any other copy of the app keep in step with it by themselves.
  A tone made at rehearsal is there in the studio, and the other way round.

## Getting songs in

Songs are prepared on the Mac and land in the library at `~/Music/Guitarrero`,
which the Mac app, the prep tool and GroupCtl share.

1. **From Bitwig.** GroupCtl writes the open project's markers, tempo and time
   signature to `~/Music/Guitarrero/bitwig/<project>.json` whenever they change.
   Bounce each song's stems, starting at its `{` marker, into a folder named
   after the song, and write the song's tempo in a `tempo.txt` beside them.
   With all those folders inside one folder:

       just prep bitwig ~/Music/Guitarrero/bitwig/MySet.json --stems ~/bounces/MySet

       ~/bounces/MySet/
         01-TA-INCENDIAO/   tempo.txt  drums.wav  bass.wav  vox.wav
         03-FLISSA/         tempo.txt  drums.wav  bass.wav  keys.wav

   A project using GroupCtl's `{ Song` ... `}` markers becomes one song per pair
   plus a setlist in project order; a project without them becomes a single
   song. Markers become sections and keep their colours. Each song has its own
   `tempo.txt`, holding just a number such as `92.5`, so the project may change
   tempo from one song to the next. A song whose title starts with a number
   is launched by the note of that number, `01-TA-INCENDIAO` by 1
   and `03-FLISSA` by 3, unless it is given another in the app. A song with no
   folder is skipped: bounce a few songs at a time and run the command again
   as more are ready. Leave `--stems` out to bring in the structure of every
   song alone, keeping the audio and tempo each already had.

   To bring in one song by itself, name it with `--song`:

       just prep bitwig ~/Music/Guitarrero/bitwig/MySet.json --stems ~/bounces/MySet --song 01-TA-INCENDIAO

   The folders of the other songs are not read, so only that song's stems have
   to be on the disk: the rest can stay in the cloud, or not be bounced yet.

   A song brought in again after bars were added at its start, such as a new
   intro before the one it had, keeps what was recorded and drawn on it where
   it was played: when every section it had moved by the same number of beats,
   its reference take gets that much silence in front and its tone switches,
   automation, volume and loops move with the sections. When they moved by
   different amounts, `--anchor intro` says which section to follow.

   A project with a single tempo can instead be bounced once, from the start
   of the timeline, with the stems directly in the folder: each is cut to
   every song.

   The clips that launch the songs from the band's master session come from
   the same folders:

       just prep midi ~/bounces/MySet

   writes `~/bounces/MySet/midi/<song folder>.mid` for every song folder whose
   name starts with a number: a bar holding one thirty-second note of that
   number on channel 16 (`--channel` for another), at the song's tempo. Drop
   each where its song starts in the master session. In REAPER, leave
   *Chase MIDI note-ons in project* off.
2. **From stems you already have:** `just prep stems <folder> --title "Song" --bpm 120`
3. **From a finished mix,** split into stems with demucs:
   `just prep split song.wav --title "Song"`

   Tempo and structure are detected when they are not given (needs `librosa`;
   splitting needs `demucs`).

Then run the tone server on the Mac (`just server`, or `just server-install`
to have it start at every login). It prints an address and a pairing code;
enter them once under Settings > Tone server on the phone. From then on the
phone syncs by itself whenever it can reach the Mac and no song is playing.

To reach the library from anywhere, run `server-go/` on a machine on the
internet behind an HTTPS proxy, make an access key with
`guitarrero-server new-key`, and enter `https://` and the machine's address,
with the key in place of the code.

The formats are described in [docs/library-format.md](docs/library-format.md).

## Building

Requires CMake, Ninja, Xcode and [just](https://github.com/casey/just).

    just setup        # fetch submodules
    just test         # unit tests of the core
    just test-app     # app-level tests: library files, sync over the network, the controller
    just prep-test    # tests of the song preparation tool
    just run          # macOS app
    just smoke        # run the real app on the audio device for a few seconds, silent
    just server       # run the tone server
    just server-go    # run the Go tone server, which speaks the same protocol
    just test-server-go   # its tests, including a comparison with the app's server
    just plugin-install   # build the plugin and put it where DAWs look
    just test-plugin  # tests of the plugin's processor
    just ios-run      # build Release, install and launch on the connected iPhone

Run `just` for the full list.

The Mac app needs no signing. The iPhone app is signed with your own Apple
development team: sign in to Xcode (Settings, Accounts) and set
`GUITARRERO_TEAM` to the team ID. A free personal team also needs a bundle
identifier of its own in `GUITARRERO_BUNDLE_ID`, and its installs stop opening
after seven days.

## Layout

- `core/` everything that can be tested without a framework: the blocks a
  tone is made of (`core/src/blocks`, one file each) and the chain that runs
  them, the tone rack, the transport, songs and their pad layout, automation,
  stem playback, the session that ties them together, launching
  songs by note, the tuner and the sync logic
- `tests/` unit tests in plain C++; `tests/app/` tests of the app layer
- `app/` JUCE application: audio and MIDI devices, the library on disk, the
  controller, the sync service, and the interface under `app/Source/ui`
- `plugin/` the tone builder as a VST3/AU plugin, made of the core, the app's
  library code and the app's tone builder interface
- `server/` the tone server, a headless program built from the app's library and sync code
- `server-go/` the same tone server on Go's standard HTTP server, for serving a
  library from a machine on the internet; it answers every request exactly as
  `server/` does, which `just test-server-go` checks against it
- `tools/guitarrero_prep/` the song preparation tool (Python)
- `assets/` amp captures, cabinet impulse responses, icon
- `docs/` the library and sync formats

### Adding an amp

Drop its `.nam` capture into `assets/models` and give it an entry in the
catalogue in `core/src/blocks/AmpBlock.cpp`. Tones refer to amps and cabinets
by the ids in that catalogue, so entries can be added or reordered freely; an
existing id must never be reused for something that sounds different.

### Adding an effect

Write its block in a new file under `core/src/blocks` (the existing ones are
short and show the pattern: a `Block` subclass, and a `BlockType` that names
it and lists its controls), declare it in `core/src/blocks/Blocks.h` and add
it to the catalogue in `core/src/Block.cpp`. The tone builder, saved tones,
automation and the plugin pick it up from there; nothing else needs to know.

## Credits

- Amp modelling: [Neural Amp Modeler Core](https://github.com/sdatkinson/NeuralAmpModelerCore) (MIT)
- Captures: community models from [pelennor2170/NAM_models](https://github.com/pelennor2170/NAM_models) (GPL-3.0)
  and the collection at [fnpngn/IR](https://github.com/fnpngn/IR)
- Cabinets: free impulse responses gathered in [fnpngn/IR](https://github.com/fnpngn/IR)
  (Mesa oversized 4x12, ML Sound Lab, Bogren Digital preview pack)

The captures and impulse responses belong to their authors and are bundled for
personal use only. Check their terms before distributing a build.
