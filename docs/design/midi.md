# MIDI: instrument tracks, the Piano Roll, Musical Typing, MIDI keyboards

Software instrument tracks play MIDI regions through an instrument: one of the built-in sounds
(a small synth and a drum kit with a set of patches) or a CLAP instrument. Their notes are edited
in the Piano Roll, and played live with Musical Typing or a MIDI keyboard.

References (Logic Pro User Guide for Mac):

- Piano Roll overview: <https://support.apple.com/guide/logicpro/overview-lgcpa9111b0d/mac>
- Edit note velocity: <https://support.apple.com/guide/logicpro/edit-note-velocity-lgcpa8fee137/mac>
- Software instrument tracks: <https://support.apple.com/guide/logicpro/software-instrument-tracks-lgcpa5b8c023/mac>
- Create tracks: <https://support.apple.com/en-ca/guide/logicpro/lgcpecdf6468/mac>
- Musical Typing: <https://support.apple.com/guide/logicpro/use-musical-typing-lgcp3bcb92d1/mac>
- Main window, Tracks area and the editors: <https://support.apple.com/guide/logicpro/main-window-tracks-and-various-editors-lgcpe8314fe2/mac>
- Quantize: <https://support.apple.com/en-bh/guide/logicpro/lgcpa904cb3a/mac>

## Musical time

Notes are kept in ticks, 960 to a quarter note (`Ppq`), from the start of their region's content.
A MIDI region's content starts at `position − offset` (frames). Unlike an audio region, its offset
can be negative: a MIDI region can be trimmed past its first and last notes, both ways. Notes
follow the tempo: they're converted to frames when played. As in Logic, middle C (MIDI 60) is
**C3**.

## Creating tracks (⌥⌘N)

The Create New Track dialog, after Logic's: two cards, **Software Instrument** (a keyboard) and
**Audio** (a waveform), the chosen one outlined in blue. Under them, the details of the choice:

- Software Instrument: the **Instrument** popup (the built-in sounds by category, then the CLAP
  instruments found), and **Open Library**, which shows the Library so the sound can be changed.
- Audio: **Mono** or **Stereo**.
- **Number of tracks**, with − and +.

Return creates, Esc cancels. ⌥⌘S makes a software instrument track at once, ⌥⌘A an audio track.
The track is named after its sound (like Logic) and its icon is a keyboard, or a drum for a kit.

## Instruments

The Mixer's **Input** slot of an instrument track is its instrument, drawn like an insert slot
(green when it plays, red when its plug-in is missing). Clicking its name opens the instrument's
window (the parameter list of [plugins.md](plugins.md)); its arrow or a right click opens the menu:
Open, the built-in sounds by category, the CLAP instruments, No Instrument. The Library (Y) lists
the same sounds for the selected instrument track: a click loads one.

## In the Tracks area

- A MIDI region shows its notes as short dashes, scaled to the pitches it has (at least an
  octave), in the track's color.
- Double click on an empty part of an instrument track's lane: a one bar MIDI region there (also
  **Create MIDI Region** in the lane's context menu).
- Double click on a MIDI region (or **Open in Piano Roll**): opens it in the Piano Roll.

## Piano Roll (E)

Logic opens its editors in the same pane as the Mixer, under the Tracks area: X and E swap
between them. The Piano Roll shows the selected MIDI regions of the selected track (all its MIDI
regions if none is selected).

```
┌ Piano Roll ─────────────────────────────────── C3  1 2 1 1 ┐ bar            30
├ inspector ─┬ keys ┬ ruler (bars, the regions' strip) ──────┤               40
│ Time       │  C4  │ ▒▒▒▒▒▒▒▒▒                              │
│ Quantize   │      │      ▒▒▒▒                              │ rows 14 each
│ [1/16] [Q] │  C3  │ ▒▒                                     │
│ Strength   │      │                                         │
│ Swing      │      │                                         │
│ Velocity   │      │                                         │
└── 182 ─────┴─ 64 ─┴─────────────────────────────────────────┘
```

- **Notes** are colored by velocity as in Logic: violet (soft) through blue, cyan, green,
  yellow and orange to red (loud), with a line inside each showing the velocity. Selected notes
  are lighter. Rows of black keys are darker than those of white keys; the C rows are labeled.
- **Keys**: a piano keyboard (drum kits name their keys instead). Clicking a key plays it.
- **Local inspector**: Time Quantize (a value and **Q**), Strength, Swing, and the Velocity of
  the selected notes (a drag changes them all, keeping their differences).
- **Help tag**: while a note is moved or resized, a tag names the operation and shows the
  position and the pitch or the length.

| Where | Gesture | Result |
| --- | --- | --- |
| Note | Click; Shift-click | Selects it; adds or removes it |
| Note | Drag | Moves the selected notes in time and pitch (they're heard) |
| Note | ⌥-drag | Copies them |
| Note edges | Drag | Changes the start or the length |
| Grid | Drag on empty space | Rubber band selection |
| Grid | Double click, or ⌘-click (Ctrl) | A new note, with the last length and velocity used; dragging sets its length |
| Grid, note | Right click | Context menu: cut, copy, paste, delete, select all, quantize, transpose |
| Ruler | Click | Moves the playhead |
| Anything | Hold Ctrl while dragging | No snapping |

| Key | Command |
| --- | --- |
| E | Show or hide the Piano Roll |
| Q | Quantize the selected notes (all of them if none is selected) |
| ⌥↑ / ⌥↓ | Transpose the selected notes a semitone |
| ⇧⌥↑ / ⇧⌥↓ | Transpose them an octave |
| ⌘A, ⌘X ⌘C ⌘V, ⌫ | Select all, cut, copy, paste at the playhead, delete: the notes when the Piano Roll has the focus |

Notes moved past the end of their region make it longer, up to the end of that bar.

## Musical Typing (⌘K)

A window that plays the selected instrument track from the computer keyboard, with Logic's
layout:

| Keys | What they do |
| --- | --- |
| A W S E D F T G Y H U J K O L P ; ' | The notes, white keys on the middle row and black keys above |
| Z / X | Octave down / up |
| C / V | Velocity down / up (in 12 steps; 98 at first) |
| Tab | Sustain, while it's held |

It shows the keyboard, the range it plays and the octave and velocity; pressed keys light up, and
keys can also be clicked. Keys with ⌘ (Ctrl) or ⌥ go to the app's commands as usual.

## MIDI keyboards

Any MIDI keyboard or controller plays the selected software instrument track, as in Logic: there's
nothing to set up. Instrument tracks with Input Monitoring (I) on are played too, selected or not;
armed ones (R) record what's played (see [recording.md](recording.md#recording)). Every MIDI source PipeWire knows (USB devices through its MIDI bridge,
Bluetooth MIDI, other apps) is connected to Levels Pro's MIDI input, those plugged in later too,
and their messages are merged. Notes are played on the next audio buffer; a note off goes to the
instrument its note on went to, even if another track was selected meanwhile. The sustain pedal
(CC 64) holds the notes released while it's down, and All Notes Off (CC 123, 120) stops them. The
keys held light up on Musical Typing's and the Piano Roll's keyboards. Velocity is the keyboard's;
other controllers (pitch bend, modulation) aren't used yet.

**Settings › MIDI** (also **Record › MIDI Settings…**) lists the inputs, each with a checkbox, like
Logic's MIDI › Inputs: unchecked ones aren't listened to. Unchecked inputs stay listed while
unplugged, so they can be checked again; the choice is kept by name in the settings.

## MIDI files

**File › Import MIDI File…** (or dropping `.mid` files on the window, or passing them on the
command line) reads Standard MIDI Files, formats 0 and 1. Each of its tracks with notes becomes a
software instrument track named like it, with a region at the playhead (where it was dropped) that
lasts to the end of the bar of its last note. Its sound is the built-in one closest to its General
MIDI program; notes on channel 10 get the drum kit. A project with no regions takes the file's
first tempo and time signature, as Logic does. The import is one undo step.
