# Settings and recording

Code: `src/UI/SettingsWindow.cpp`, `src/UI/Session.cpp` (recording), `src/Audio/Engine.cpp`
(devices, capture, monitoring, the click), `src/Model/Settings.cpp`.

Modeled on Logic Pro's Settings › Audio and Settings › Recording, its Record menu, and the
Record Enable and Input Monitoring buttons of its track headers and channel strips
(Logic Pro User Guide: *Audio Devices settings*, *General Audio settings*, *Recording settings*,
*Recording project settings*, *Make tracks ready for recording*, *Use input monitoring*,
*Record sound from a microphone*, *Use the metronome*).

## The Project Settings window

File › Project Settings… (⌥P), like Logic's: what's saved with the project, as opposed to the
Settings window's. A toolbar picks the pane; its title is the pane shown.

```
            (⏻) General   (speaker) Audio

        Tempo: [⌄ 120.0 ⌃] bpm          Sample Rate: [48 kHz     ⌃⌄]
Time Signature: [4 ⌃⌄] / [4 ⌃⌄]
 Key Signature: [A ⌃⌄] [minor ⌃⌄]   Playback Volume: ----o---- [-4.5] dB
   Project End: [⌄ 129 ⌃] bar
```

- **Tempo** and **Time Signature**: the LCD's, here with steppers and menus (Shift-click: tenths
  of a bpm; double-click: 120).
- **Key Signature**: the tonic and major or minor. The LCD shows it under the time signature
  ("Amin"). An undo step, saved in the project file (`"key": "A minor"`).
- **Project End**: the bar where playback stops (not while recording, nor with the cycle on) and
  where looped regions with nothing after them stop repeating. 129 (128 bars) by default, never
  before the end of the last region. Shift-click: ten bars; double-click: the default.
- **Sample Rate** (Audio): 44.1 to 192 kHz. Changing it converts the project in one undo step:
  positions, lengths, fades, automation and the cycle keep their time, the audio is resampled,
  and the instruments and plug-ins are loaded again at the new rate (with their settings).
- **Playback Volume** (Audio): the Stereo Out's fader, from -∞ to +6 dB.

## The Settings window

Opened with ⌃, (File › Settings…), the bar's app menu (Levels Pro › Settings…), or
Record › Audio Settings…, Recording Settings… and MIDI Settings…. Its title is the pane shown. A
toolbar picks the pane (General, below; MIDI, its inputs: see [midi.md](midi.md#midi-keyboards);
Automation: see [automation.md](automation.md)):

```
     ( 🔊 Audio )  ( ● Recording )  ( ⦿ MIDI )
             [ Devices | General ]
      Output Device: [System Default (UMC404HD…) ⌃⌄]
       Input Device: [System Default (UMC404HD…) ⌃⌄]
    I/O Buffer Size: [256 ⌃⌄] Samples
  Resulting Latency: 10.7 ms Roundtrip (5.3 ms Output)
    Recording Delay: ───●─── [0]⇅ Samples
 ─────────────────────────────────────────────────
                                         (Apply)
```

Labels are right aligned with a colon, controls start at a common column, popups are Logic's
(the arrows on a blue square). Settings are kept in `~/.config/levels-pro/settings.json`.

### General

- **Editing › Right Mouse Button**: what a right-click does in the Tracks area (see
  [tracks-area.md](tracks-area.md#right-mouse-button)). A line under it says what the choice does.
- **Catch**: *When playback starts* and *When the playhead is moved* turn the Catch of the Tracks
  area and of the Piano Roll on (both on by default).

### Audio › Devices

- **Output Device**, **Input Device**: PipeWire's sinks and sources by their description, after
  *System Default* (whatever the desktop uses, named in parentheses). A device saved but not
  connected stays listed as *(not connected)*; PipeWire then plays through the default.
- **I/O Buffer Size**: 32 to 1024 samples. It's the latency Levels Pro asks PipeWire for
  (`node.latency`); the graph runs at the smallest any client asks. As Logic advises: small while
  recording, large while mixing many plug-ins. Since every app playing through the same device
  gets that buffer too (and a small one can make a laptop's sound card drop out, for all of them),
  Levels Pro asks for it only while it's being used: one of its windows active, playing,
  recording, an input monitored, or a MIDI keyboard played in the last minute. After 3 seconds
  without any (switching to another app), it asks for 1024 frames (PipeWire's default) or the
  buffer size if larger, on the fly (`Engine::setLowLatency()`); coming back asks for the small
  one again at once.
- **Resulting Latency**: what PipeWire reports for the running streams (output, plus input when
  it's open), or an estimate (a buffer being played and one being made, each way) for settings
  not applied yet.
- **Recording Delay**: −2000 to 2000 samples, a slider centered on 0 (double click: 0), its value
  and a stepper. Recordings are moved earlier by it (later if negative), for latency PipeWire
  doesn't know about.
- **Apply** (blue while there are changes, Return): the engine restarts with them.

### Audio › General

- **Software monitoring** (on): tracks with Input Monitoring (I) on are heard through their
  channel strip, plug-ins included. Off, no input is heard through Levels Pro (the audio
  interface's own direct monitoring is used instead).
- **Input monitoring only for the selected track (as in GarageBand)**: of the tracks with I on,
  only the selected one is heard.

Arming a track (R) never makes its input heard: only I does.

### Recording

- **File Type**: AIFF or WAVE. **Bit Depth**: 16-bit, 24-bit (default), 32-bit Float.
- **Audio Recording Path**: the project's *Audio Files* folder (not changeable).
- **When Beginning: Count-in** and its length, 1 to 6 bars (in Logic, a project setting).
- **Overlapping Audio Recordings — Cycle On or Off**: *Create Take Folders* (default) or
  *Replace* (Logic's Record › Overlapping Audio Recordings). See [Take folders](#take-folders).
- **Overlapping MIDI Recordings — Cycle On or Off**: *Merge* (default), *Create Tracks*, *Create
  Tracks and Mute* or *Replace* (also Record › Overlapping MIDI Recordings). See *Overlapping
  MIDI recordings* under Recording, below.

## Record Enable (R) and Input Monitoring (I)

Audio tracks with an input (not *No Input*) and software instrument tracks show R and I after M
and S, in the track header and above M and S in the channel strip, as Logic does (hidden with No
Input; the strips keep the row so they line up).

| R | Looks |
| --- | --- |
| Off | Gray |
| Armed | Blinks red (400 ms) |
| Recording | Solid red |
| Selected track, none armed | Gray with a red letter: Record records it |

Option-click on R arms only that track. I is orange (`#DC7A22`) while on; it's the only thing
that makes an audio track's input heard (see Audio › General). On an instrument track, MIDI
keyboards always play the selected track (as in Logic); I makes them play it when it isn't
selected too, so several can be played (and layered) at once. Arming it doesn't: as with audio
tracks, R only records. With "Input monitoring only for the selected track", I counts only on the
selected track. Neither is an undo
step (like the mixer); both are saved with the project. Track › Record Enable Track and
Input Monitoring toggle them on the selected track.

## Recording

- **Record**: R, the red circle in the control bar (after Play), or Record › Record. From stopped
  it plays from the playhead after the count-in (if on), or from the cycle's start with the cycle
  on (Play does too); while playing it starts right away.
  Record records the armed tracks or, with none armed, the selected audio or instrument track.
  With neither, an alert says how to choose one. While recording, the Record button is lit (it
  blinks during the count-in), the playhead is red and each track gets a red *Recording* region
  that grows with its waveform, or with the notes played as dashes on instrument tracks.
- **Stop** (Space, Stop, or moving the playhead) ends it: each take becomes a file in the
  project's *Audio Files* folder named like Logic's, `<Track>#01.wav`, `<Track>#02.wav`…, and a
  region at the recording's start (selected). Recorded over audio regions, it makes a take
  folder (see below); with *Replace*, or over nothing, what it covers is cut away. All of them
  together are one undo step, *Record*.
- **MIDI**: an instrument track records what MIDI keyboards play (from any input checked in
  Settings › MIDI), whether or not it's the track they play. Stopping makes a MIDI region named
  like the track from the start of the bar recording began in to the end of the bar it stopped
  in, as Logic does; with no notes played, none. The sustain pedal is recorded into the notes'
  lengths (a note let go while it's down lasts until it's released), since instruments get no
  controllers yet. Notes are moved earlier by the output latency, to where they were heard.
- **Overlapping MIDI recordings** (Logic's [Record › Overlapping MIDI Recordings](https://support.apple.com/guide/logicpro/lgcp2a428fed/mac),
  and its Replace mode): what a MIDI recording over MIDI regions already on its track does.
  - *Merge* (default): its notes join theirs in one region from the first one's start to the
    last one's end, playing as the first region it was recorded over does (its quantize,
    transpose…). Record the bass, then the chords in a second pass: one region with both.
  - *Create Tracks*: it goes on a new track below (a copy of the track: its instrument and
    plug-ins, no regions), the regions it was recorded over stay as they are.
  - *Create Tracks and Mute*: the same, and the regions it was recorded over are muted.
  - *Replace*: what it covers is cut away (as before).

  Over nothing (or audio), it's a region of its own. Logic's *Create Take Folders* and *Merge
  only in Cycle Record* aren't there: take folders are audio only, and cycle passes are always
  merged.
- **Latency compensation**: the take is moved by the output latency (from rendering to the
  speakers) plus the input latency (from the input to the engine) plus Recording Delay, so it
  lines up with what was heard while playing along.
- **Projects not saved yet** record into `~/.local/share/levels-pro/Recordings/<date>/`; saving
  moves those files into the project's *Audio Files* folder.
- **Cycle recording**: with the cycle on, recording goes round it like playing does (from
  stopped it starts at the cycle's start). Audio is recorded into one file; stopping cuts it
  into the passes, each a take of a take folder over the cycle (Take 1, Take 2…, the last one
  playing). A last pass shorter than a beat is dropped. While recording, the red region shows the
  pass going on and, until it covers it, the one before (*Last Pass*). MIDI passes are merged into one region over the cycle (Logic's *Merge*), notes
  held across its end ending there.
- Notes played during the count-in aren't recorded.

## Take folders

Logic's take folders ([recording takes](https://help.apple.com/logicpro/mac/10.2.1/en.lproj/lgcpb19806af.html),
[comping](https://help.apple.com/logicpro/mac/10.2.1/en.lproj/lgcpb193382e.html)): an audio region
holding the takes recorded over the same part of a track, and what plays of them.

- **Made by recording**: over audio regions (they become its first takes) or in cycle mode (each
  pass a take). One folder covers them all, the union of what was there and what was recorded.
  The newest take plays where it was recorded; outside it, what played before goes on playing:
  the comp that was playing is kept (with the new take swiped into it) or, if what played was a
  single take, a new comp (*Comp A*…) is made.
- **Closed**, it looks like a region whose name strip starts with a disclosure triangle and shows
  what plays (*Vocals: Take 3*, *Vocals: Comp A*), and ends with the Take Folder menu's button. The
  body shows the comp's waveform, a line where one take's section meets the next.
- **Open** (the triangle, a double click; Option-click opens or closes every selected folder),
  its take lanes appear below the track's lane, the newest take on top, each with its name. What
  the comp plays of a take is in the region's color, the rest gray. The track's header grows to
  match, blank beside the take lanes. A track with several open folders has as many lanes as the
  one with most takes.
- **Quick Swipe Comping** (the Pointer or the Pencil, on a take lane):
  - Dragging across a take makes that range play from it, the other takes no longer there. With
    no comp playing, the first change makes one, *Comp A* (then *Comp B*…), from what played.
  - Clicking a take where it isn't playing switches that whole section of the comp (or the gap)
    to it.
  - Clicking a take's name strip puts the whole take in the comp; Shift-click takes it out.
  - Shift-click inside a section: it's left out (silence there).
  - Dragging an edge of a section moves it; the section next to it follows (no gap). With Shift
    it doesn't: shortening leaves silence.
  - The pointer is the I-beam over a take (Apple's docs don't name it), the resize pointer
    within 4 px of a section's edge, and the arrow over the name strip.
  - Everything snaps to the grid (not with Ctrl). Each gesture is one undo step,
    *Quick Swipe Comping*.
- **Playback**: each section plays its take, with a 20 ms equal-power crossfade where two meet
  (Logic's default). The folder's gain, mute, fades, color and delay apply to all of it. Take
  folders don't loop or reverse, and Join refuses them (flatten first). Scissors split them with
  every take in them, and they move and resize like regions.
- **Take Folder menu** (its button, or a right-click on a take lane): the takes (newest first) and
  comps to choose what plays; Create New Comp, Duplicate Comp, Rename Take/Comp…, Delete
  Take/Comp, Delete All Other Comps; Flatten (the regions it plays, crossfaded); Flatten and Merge
  (one region of a new file in *Audio Files*); Export/Move Active Take/Comp to New Track (a track
  below with what it plays; moved, it leaves the folder); Unpack to New Tracks (the track keeps
  what played, flattened, and each take goes to a new track below, newest first); Open/Close.
- **Saved** with the project: its takes, comps, what plays and whether it's open.
- Not yet: Quick Swipe Comping off (editing takes as regions), take regions dragged between
  lanes, MIDI take folders, Unpack to Track Alternatives, and the key commands to choose the
  next or previous take.

## Metronome and count-in

To the right of the LCD, on a plate: **Count-in** (`1234`, ⇧K) and **Metronome** (K), blue
while on. The click is synthesized: a short sine tick, higher on each bar's first beat,
straight to outputs 1-2 (not through Stereo Out's fader). The metronome clicks while playing and
recording; the count-in clicks for 1 to 6 bars (Record › Count-in Length) with the playhead held,
then recording starts.

## How it works

- The engine opens the input device only while a track is armed, monitored or recording
  (`Engine::setCapture()`): a second PipeWire stream. It isn't put in the output's `node.group`:
  that makes the input device drive the output device, which then follows it with rate
  adaptation and sounds garbled on some interfaces. Each device keeps its own clock; the capture
  callback copies the input into a lock free ring and the output's process reads it a buffer
  behind (never falling behind more than a few buffers when the clocks drift).
- A monitored track adds its input (a channel, or a pair for stereo tracks) to what it plays,
  before its inserts. A snapshot with monitored tracks keeps the mixer running while stopped.
- While recording, the audio thread copies each armed track's input into its `RecordBuffer`
  (another lock free ring) with the timeline position of the first frame; the main thread takes
  it every interface frame (16 ms), keeps an overview for the live waveform, and at the end writes
  the file.
- MIDI: the audio thread, which plays the notes from the MIDI input, also copies each note and
  pedal message into a ring (`RecordedMidi`: track, timeline frame of the buffer, message) for
  every track with `MixTrack::midiRecord`, once the count-in is over. The main thread pairs them
  into notes (`Session::AddMidi()`) for the live region and, at the end, into the region's notes
  in ticks (`finishMidiTakes()`). Their timing is that of the buffer they were played in.
