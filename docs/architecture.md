# Architecture

```
src/
  Core/Json           minimal JSON reader and writer (project files)
  Audio/AudioFile     WAVE and AIFF readers and writers, resampler, ffmpeg fallback
  Audio/Source        an audio file in memory, immutable, with its waveform overview
  Audio/Midi          notes in ticks (960 a quarter), note names (C3 is 60)
  Audio/MidiFile      Standard MIDI File reader, General MIDI programs to built-in sounds
  Audio/Instrument    instruments: the interface, the built-in patches, CLAP instruments
  Audio/Automation    automation points and lanes, the modes, a lane's value at a frame
  Audio/Synth, Drums  the built-in instruments
  Audio/Engine        Mixer (the DSP) and Engine (PipeWire output and input, transport, recording, click, Varispeed)
  Audio/Flex          Flex Time and Flex Pitch: transients, pitch tracking, warps, the algorithms
  Audio/Bounce        offline render with the same Mixer
  Model/Project       the document: tracks, regions, plug-in slots, tempo, undo, file
  Model/Takes         take folders: comps, Quick Swipe Comping, flatten, merge, export, unpack
  Model/Flex          the Project's Flex: modes, markers, quantize markers, notes, MIDI from pitch
  Model/FlexCache     a worker thread finding transients and pitch and rendering flexed audio
  Model/Settings      the app's settings (devices, buffer, monitoring, recording, automation), as JSON
  Plugins/ClapHost    CLAP plug-ins: finding them, loading them, running them
third_party/clap      CLAP's headers (MIT)
  UI/                 the interface (Marco + Kay), see design/
tests/core.cpp        headless checks of everything but the UI
```

`levels-core` (Core, Audio, Model) has no UI dependency and is what the tests link.

## Threads

- **Main**: the interface and the `Project`. Everything in `Model/` and `UI/` is main thread only.
- **Audio** (PipeWire's real-time thread): `Engine`'s process callback and `Mixer`. It never locks,
  allocates or frees.
- **Worker**: one background thread for decoding files and bouncing (`UI/Worker.h`); its results
  come back to the main thread.
- **Flex**: `FlexCache`'s thread (see [Flex](#flex)).

## What was learned from Ardour

Ardour's source (`libs/ardour`, `libs/pbd`) was read as the reference for how a DAW handles audio.
No code was taken from it; these are its ideas as used here:

- **The audio thread reads immutable snapshots.** Ardour shares its routes and playlists with the
  process thread through RCU. Here the main thread builds a `MixSnapshot` (tracks, regions, shared
  pointers to sources) after every edit and hands it over with an atomic pointer swap. The audio
  thread takes it at the start of a cycle; the old one goes to a small lock-free list the main
  thread frees later, so memory is never freed in real time.
- **Controls are atomics, smoothed in the audio thread.** Gain, pan, mute and solo live in
  `ChannelParams` and are read every cycle; the applied gain follows the target with a one-pole
  filter (25 Hz), so moving a fader never clicks. Mute and solo are gain targets too.
- **Pan law**: −3 dB at the center for mono sources, with Ardour's quadratic approximation of the
  equal-power curve; stereo sources use a balance control.
- **Fader law**: Ardour's `gain_to_slider_position` shape (a power curve over dB), scaled so the
  top is +6 dB as in Logic.
- **Declick everywhere**: 64-sample fades at region edges, a short ramp when the transport starts,
  stops or jumps.
- **Loops are split cycles**: when the cycle's end falls inside a buffer, the buffer is rendered in
  two parts, so the loop is sample accurate.
- **Denormals** are flushed to zero (FTZ/DAZ) in the audio thread.
- **Meters** are peaks the audio thread leaves in atomics and the interface collects at its own
  rate, with the falloff done on the interface's side.
- **Files are converted when imported**, not while playing: sources are resampled once to the
  project's rate (windowed sinc, Kaiser) and kept in memory as float, with a min/max overview for
  drawing (Ardour's peak files).

What differs: audio is held in memory instead of streamed from disk (Ardour's disk reader and
butler thread), which is simple and fine for songs, not for hours of multitrack. There's no
latency compensation, since there's nothing with latency yet.

## Plug-ins (CLAP)

- **Finding them** loads every `.clap` file to ask what's inside, and a broken plug-in can crash
  while loading. So the app runs itself (`cz-levels-pro --scan-clap <file>`) once per file and reads
  the answer from a pipe: a file that crashes or hangs is only left out. Results are kept in
  `~/.cache/levels-pro/clap.json` until a file's size or date changes.
- **An instance** (`PluginInstance`) is created, activated and destroyed on the main thread and
  processed by whatever thread is rendering, as CLAP's threading rules ask. Parameter changes go
  from the interface to `process()` through a lock free queue and arrive as events at the start of
  the next block; the interface reads values back with `get_value` on the main thread.
- **In the mix**: a `MixSnapshot` carries shared pointers to the instances of each channel. They
  run in place on the track's buffer after its regions and before its fader; the output's run on
  the sum, before the master fader. Mono plug-ins get the sum of both sides. Extra input ports (side
  chains) are given silence. Anything not finite coming out is silenced.
- **Multi-output instruments** (AudioBox Drums (Multi-Output), like Logic's Drum Kit Designer):
  `PluginInstance::output(port, channel)` gives each output port past the main one after
  `process()`. The track's `portBuses` say which bus each goes to (`MixTrack::portBuses`), and
  `Mixer::channel()` adds them there after rendering the instrument; the aux tracks reading those
  buses are the kit's channels (`Project::makeDrummerTrack()` makes them, in a summing stack).
- **While stopped** the mixer keeps running the plug-ins on silence, so reverbs ring out and
  parameter changes still reach them.
- **Lifetime** follows the snapshots: an instance removed from the project lives until the audio
  thread has let go of every snapshot holding it (and the undo history of it), then it's destroyed
  on the main thread.
- **Bounce**: a plug-in can only be rendered by one thread. Before bouncing a project with
  plug-ins the engine is handed an empty snapshot and waited for (`Engine::waitForSwap()`); it
  gets the project back when the bounce is done.
- **State** is saved with `clap.state` as base64 in the project file. Plug-ins are loaded when the
  project is given to `Project::reset()` (main thread), not while its file is read (a worker). One
  that can't be loaded keeps its slot and its saved state.
- The host offers `thread-check`, `log`, `params`, `state`, `latency` and `audio-ports`, and no
  `gui` (see design/plugins.md).

## Audio files

WAVE (PCM 8 to 32 bit, float, extensible) and AIFF/AIFC are read natively. Anything else (FLAC,
MP3, Ogg, M4A…) is decoded by running `ffmpeg`, if it's installed. Output goes to PipeWire as
32 bit float at the project's rate (48 kHz), with as many channels as the output device; the
input device is opened only while a track is armed or monitored. Devices, buffer size and how
recording and monitoring work are in [design/recording.md](design/recording.md).

## MIDI

Notes live in their region, in ticks from the region's content start (`position − offset`, so
they follow the tempo). The mixer's snapshot has them in frames. Each audio block the `Mixer`
turns the notes of an instrument track's regions that fall in the block into note events at their
frame offsets (`collectNotes()`; looped regions repeat them), and the track's `Instrument` renders
them before the inserts. Stopping, locating, the cycle jumping back and edited notes release the
notes the regions were holding (`ReleaseNotes()`); a bounce silences the instruments before and
after it (`panic()`). Notes played live (the Piano Roll's keys and drags, Musical Typing) go
through `Session::playNote()`, which remembers which instrument each key went to, so its note-off
finds it even if the track or its instrument changed meanwhile.

MIDI keyboards come in through `MidiInput`: a PipeWire filter with one MIDI port, running its own
thread loop, that links every MIDI output port in the graph to it (watching the registry, so
devices plugged in later are linked too; `Settings::midiDisabled` names those left out). Its
process callback turns PipeWire's UMP (or legacy MIDI) into MIDI 1.0 messages in a lock free ring.
The audio thread reads the ring at the start of each buffer (`Engine::routeMidi()`) and plays the
notes on the instrument of the track `Engine::setMidiTrack()` names (the selected one, found by
`MixTrack::id` in the snapshot) and on those with `MixTrack::midiMonitor` (I on), so they don't
wait for the main thread. While recording it also copies them into a ring for the tracks with
`MixTrack::midiRecord`, which the session turns into the take's notes. It remembers which
instruments each key went to; before a new snapshot replaces the current one, keys held by an
instrument it no longer has get their note off (the instrument is still alive then). The sustain
pedal defers note offs. Musical Typing and its on screen keyboard play through the same path: `Engine::sendMidi()`
puts their messages in a second ring (main thread → audio thread) that `routeMidi()` reads after
the MIDI input's, so they play, sustain and record exactly like a keyboard. Pitch bend and CC 1
set `Instrument::setPitchBend()` / `setModulation()` (atomics the instruments read while
rendering; CLAP instruments get them as MIDI events when they change). The keys held are
published as a bitset that `Session::tick()` merges into
`liveKeys()`.

The Piano Roll edits notes in place: it calls `pushUndo()` first and `Project::commitNotes()`
after, which sorts them by start. While a drag lasts it commits without sorting, since it keeps
track of the notes it moves by their index.

## Project folder

A project is a folder, like Logic's (organized as a folder, with "Copy external audio files to
project folder" on):

```
Song/
  Song.levels       the project file
  Audio Files/      every audio file it uses: imported files are copied here when it's saved,
                    recordings are written here (Song#01.wav…)
  Bounces/          where Bounce suggests saving
```

Save As picks a name and makes the folder around it (`/Music/Song.levels` → `/Music/Song/Song.levels`).
A project saved as a loose `.levels` file by an older build moves into its own folder the next time
it's saved. Opening a folder opens the `.levels` file inside it.

Save As makes the folder from the name chosen (`Project::FileInFolder()`; choosing a file already
in a folder of its name saves it there). Opening a folder (from the command line or dropped on the
window) opens the `.levels` file in it. Recordings made before a project is saved go to
`~/.local/share/levels-pro/Recordings/<date>/` and are moved into Audio Files when it's saved.

## Project file (`.levels`)

JSON, written atomically (temporary file, then rename). Times are in frames at the project's rate.

```json
{
  "format": "levels-pro-project",
  "version": 1,
  "sampleRate": 48000,
  "tempo": 120,
  "signature": "4/4",
  "masterGainDb": 0,
  "cycle": { "enabled": false, "start": 0, "end": 384000 },
  "sources": [ { "id": 1, "file": "audio/drums.wav" } ],
  "tracks": [
    {
      "name": "Audio 1", "color": 0, "gainDb": 0, "pan": 0, "mute": false, "solo": false, "height": 64,
      "channels": "stereo", "input": { "kind": "device", "index": 0 }, "output": { "kind": "bus", "index": 0 },
      "sends": [ { "bus": 1, "levelDb": -6, "mode": "postPan" } ],
      "plugins": [ { "clap": "michaelwillis.dragonfly.room", "path": "/home/me/.clap/DragonflyRoomReverb.clap",
                     "name": "Dragonfly Room Reverb", "bypass": false, "state": "<base64>" } ],
      "regions": [ { "name": "drums", "source": 1, "position": 0, "offset": 0, "length": 384000, "gainDb": 0, "loop": true, "loopSpan": 768000 } ],
      "automation": { "mode": "read", "shown": { "kind": "volume" },
                      "subLanes": [ { "kind": "plugin", "index": 0, "param": 3 } ], "subLanesOpen": true,
                      "lanes": [ { "target": { "kind": "volume" }, "points": [ [0, 0.62], [96000, 0.75, 0.4] ] },
                                 { "target": { "kind": "send", "index": 0 }, "points": [ [0, 0.5] ] } ] }
    },
    {
      "name": "Electric Piano", "kind": "instrument", "…": "the rest as above",
      "instrument": { "type": "synth", "name": "Levels Synth", "patch": "Electric Piano" },
      "regions": [ { "name": "Electric Piano", "midi": true, "position": 0, "offset": 0, "length": 192000,
                     "notes": [ [0, 960, 60, 100], [960, 480, 64, 90] ] } ]
    }
  ],
  "auxes": [
    { "name": "Aux 1", "color": 1, "gainDb": 0, "pan": 0, "mute": false, "solo": false, "channels": "stereo",
      "input": { "kind": "bus", "index": 0 }, "output": { "kind": "master" } }
  ]
}
```

An instrument's `type` is `synth`, `drums` or `clap` (then with `clap` and `path`, like an insert,
and its state).

An aux's `kind` is `summing` for the main of a summing stack and `aux` for any other aux among the
tracks (a multi-output instrument's channels). A multi-output instrument track has `portBuses`
(the bus of each output past the main one). A Drummer track has `drummer` (the drummer's id); its
Drummer regions have `"drummer": { "preset": "Verse", "complexity": 0.4, "loudness": 0.5, … }`
instead of `notes`.

Automation points are `[frame, value, curve]` (the curve only when the segment to the next point
bends). Values are normalized as the lanes draw them: volume and sends as the fader's travel
(`DbToFader()`), pan from 0 (left) to 1 (right), mute 0 or 1, plug-in parameters from their minimum
(0) to their maximum (1). A target's `kind` is `volume`, `pan`, `mute`, `send` (`index`: of the
track's sends) or `plugin` (`index`: of its inserts, -1 for the instrument; `param`: the CLAP
parameter id). The root's `automationShown` says whether automation is shown (A). Notes are `[start, length, pitch, velocity]`, start and length in ticks.

Routes are `none`, `master` (Stereo Out), `device` (the interface's channel, from 0: the first of a
pair) or `bus` (from 0). Bus indexes and device channels are shown from 1.

The mixer (`Mixer::process()`) runs the tracks, then the auxes (sorted so each comes after the
auxes feeding it; a loop of buses is never fed back: what arrives late is lost), then Stereo Out to
outputs 1-2. Sends add the channel's audio to their bus before the fader, after it, or after the pan
(each with its own gliding gain). Channels routed to device outputs are added straight to those channels. The stream
has as many channels as the default output device (asked once at start).

A take folder is a region with `takes` instead of a `source`: each take
`{ "name": "Take 2", "source": 2, "start": 48000, "offset": 0, "length": 96000 }` (`start` from the
folder's content start: its position minus its offset), its `comps`
`[ { "name": "Comp A", "sections": [ [take, start, end], … ] } ]` (the take by its index, times like
the takes'), `activeComp` (-1: the active take plays), `activeTake` (an index) and `takesOpen`.
`Project::makeSnapshot()` gives the engine a region for each piece of the comp, with 20 ms
equal-power crossfades where two meet (`Project::compRegions()`), so the Mixer knows nothing of them.

Sources are referenced by path, relative to the project's folder (they're all in its Audio Files
once it's saved), so the folder can be moved or copied whole. A source that can't be found is
reported when opening and its regions are left out.

## Automation

`Track::automation` holds a lane per parameter (`AutoLane`: sorted points and a shared `AutoLive`).
`Project::makeSnapshot()` gives each channel of the audio thread's snapshot its lanes as `MixAuto`
(unless the track is Off), each with what it moves: the channel's gain, pan or mute, a send's gain,
or a plug-in parameter (its index, CLAP id and cookie).

On the audio thread, `Mixer::automate()` runs before each channel. It evaluates every lane at the
block's position, plus the channel's delay compensation so the automation lands where the audio
does. Plug-ins further down the chain get the latency of the plug-ins after them added. The
results set real-time overrides of the channel's controls (`rtAutoGain`, `rtAutoPan`,
`rtAutoMute`, the sends' `rtAutoGain`), which leave the user's values untouched, and send plug-in
parameters as CLAP param value events. When a snapshot has automation, blocks are cut into pieces
of `Mixer::AutoBlock` (128) frames, so ramps are smooth whatever the buffer size. While stopped,
`Mixer::idle()` applies the automation at the playhead.

`AutoLive` is shared between the two threads. The audio thread writes `value` (what the lane plays,
for the interface to show). The main thread writes `touched`, which makes the audio thread leave
that control alone while the user holds it or records it. Bounces copy the lanes with fresh
`AutoLive`s, so nothing the user is touching reaches them.

`Session` records automation (`touchControl()`, `Project::controlMoved`): a pass per control being
written, kept on the main thread and drawn live, written into the lane when it ends
(`Project::writeAutomation()`, one undo step). Plug-ins' own interfaces are heard through their
CLAP output events (gestures and parameter values), queued by the audio thread and read on each
tick (`ParamSource::takeEdits()`).

## Flex

Flexed audio isn't stretched on the audio thread: each flexed region is rendered offline into a
new `Source` and `Project::makeSnapshot()` gives the engine that instead (`Project::flexedRegion()`),
so the Mixer knows nothing of Flex, as with take folders.

- A region's **flex markers** (`Region::flexMarkers`) are `{ src, dst, anchor }`: frame `src` of its
  source plays at frame `dst` of its content. The first marker made adds anchors at the region's
  edges (a marker moved stretches only up to its neighbours). Its **quantize markers** aren't
  kept: `Project::quantizeMarkers()` computes them from its transients and its Quantize, Q-Swing,
  Q-Strength and Q-Range each time. Editing a marker bakes them into the region's own (Quantize
  Off). Together they are a `Warp` (piecewise linear; speed 1 past its points).
- **Flex Pitch** notes (`Region::pitchNotes`, `FlexNote`) are the notes found in the source, as
  edited; empty while unedited (then they're the detected ones). `soundingNotes()` adds the
  region's Pitch Correction toward its Scale Quantize.
- `FlexCache` (main thread API, one worker thread) finds a source's transients (spectral flux) and
  pitch track (YIN on a decimated mono sum, 10 ms hops, segmented into notes), and renders
  `FlexJob`s (`RenderFlex()`): a source, a mode and its parameters, a warp, the transients, the
  notes, and the part of the content needed (the region and a second around it). Analysis goes
  before renders; a new render for a region replaces the one waiting and cancels the one running.
  Until it's done the snapshot plays the last rendering of that region, or the recording as it
  was. When something is done, `Session::tick()` sends `Project::FlexAudio` (not an edit): the
  Tracks area redraws and the snapshot is published again. Renders are kept by their job's hash
  within a memory budget (768 MB, least recently used first). Bounces render what's missing first
  (`makeSnapshot(true)`).
- The algorithms copy what isn't changed and render only the changed spans (with a margin and
  crossfades at the joins): **Slicing** moves each slice whole (gaps filled by its own tail, Fill
  Gaps, Decay, Slice Length); **Rhythmic** loops each slice's end (Loop Length, Decay, Loop Offset);
  **Monophonic** is WSOLA locked to the transients (Percussive keeps the attacks unstretched);
  **Polyphonic** is a phase vocoder with identity phase locking and phase resets at transients
  (Complex counts weaker transients); **Speed** resamples (pitch moves with speed); **Tempophone** is
  granular (Grain Size, Crossfade); **Flex Pitch** is TD-PSOLA with each note's pitch, drift, vibrato,
  gain and formant (Formant Track, Formant Shift).

In the project file, a region's `flexMarkers` are `[src, dst]` (`[src, dst, 1]` for anchors),
`pitchNotes` arrays of 10 numbers (start, end, detected, pitch, fine, drift start, drift end,
vibrato, gain, formant), with `flex`, `pitchCorrection`, `scaleQuantize` and `scaleRoot`. A
track's `flex` is `{ "on": true, "mode": "monophonic", … its parameters }`; the root has
`flexShown` and `varispeed` (`{ "on": false, "percent": -10, "mode": "speedOnly" }`; also
`varispeed`, `varispeedMidi`).

**Varispeed** is the Engine's: while playing (not recording nor counting in), `Engine::process()`
renders the timeline through `processDirect()` into a FIFO at the Varispeed rate and resamples it
(Catmull-Rom) to the device's; Speed Only then shifts each channel's pitch back with a two-tap
delay-line shifter.

## Drummer

`Model/Drummer.h`: the drummers (`Drummers()`: name, genre, style, presets) and the generator.
A Drummer track is a software instrument track with `drummer` set; its Drummer regions
(`Region::drummer`) keep `DrummerParams` (the Drummer Editor's settings) instead of notes in the
project file. Their notes are generated (`GenerateDrummer()`, deterministic: a SplitMix64 seeded
by the region's `seed`, a salt and the bar) whenever their inputs change: `Project::changed()`
calls `syncDrummers()`, which hashes what a region's notes depend on (its params, length, offset,
the drummer, the tempo and time signature) into `drummerKey` and regenerates the regions whose
key changed. They're played like any MIDI region's; `Note::fill` marks fills for drawing.
Convert to MIDI keeps the notes and clears `drummer`.

`Project::makeDrummerTrack()` (one undo step) loads the kit (AudioBox Drums (Multi-Output), or the
built-in drum kit), names the track after the drummer, gives each extra output an aux track
(`sum` false: a plain aux, not a stack's main) reading a free bus, puts them all in a summing stack
("Drums") and adds an 8 bar Drummer region (or turns the track's MIDI regions into Drummer ones).

The Drummer Editor (`UI/DrummerEditor`) is a tab of the editor pane. A drag is one undo step: its
press calls `pushUndo()`, the moves `setDrummerParams(id, params, false)`.

## Presets

`Model/Presets.h`: settings saved by the user, as JSON files
(`{ "format": "levels-pro-preset", "version": 1, "kind": …, "name": … }`) written atomically, in
`$XDG_DATA_HOME/levels-pro` (`~/.local/share/levels-pro`; `LEVELS_PRO_PRESETS` overrides it):

```
Plug-In Settings/<plug-in id>/<name>.json   kind "plugin": its state (base64); "#default.json"
                                            is what new instances load (Save Setting as Default)
Drummer/<drummer id>/<name>.json            kind "drummer": a Drummer region's settings
Patches/<name>.json                         kind "patch": an instrument and its inserts, with states
```

Built-in instruments save their settings under `levels.synth` and `levels.drums`
(`Project::settingsIdOf()`); `pluginState()` and `loadPluginState()` read and load a slot's state.
`patchOf()` and `applyPatch()` (one undo step) make and load patches. `Presets::Delete()` only
deletes `.json` files inside the presets folder.

## Undo

`Project` keeps whole copies of its state (cheap: regions only point to their sources). Every edit
of tracks and regions is a step, and so is every edit of notes. Mixer values and the selection are
not. Changes made together (importing a MIDI file: tracks, regions, the tempo) are one step:
`pushUndo()` does nothing while `m_undoHeld` is set.
