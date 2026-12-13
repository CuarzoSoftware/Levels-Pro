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

## Creating tracks (⌃⌥N)

The Create New Track dialog, after Logic's: two cards, **Software Instrument** (a keyboard) and
**Audio** (a waveform), the chosen one outlined in blue. Under them, the details of the choice:

- Software Instrument: the **Instrument** popup (the built-in sounds by category, then the CLAP
  instruments found), and **Open Library**, which shows the Library so the sound can be changed.
- Audio: **Mono** or **Stereo**.
- **Number of tracks**, with − and +.

Return creates, Esc cancels. ⌃⌥S makes a software instrument track at once, ⌃⌥A an audio track.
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
regions if none is selected). Its bar has two tabs, **Piano Roll** and **Smart Tempo** (the Smart
Tempo Editor, see [tracks-area.md](tracks-area.md#smart-tempo)); with Link on, selecting only
audio regions shows Smart Tempo, selecting a MIDI region the Piano Roll.

Two buttons at the left of its bar, as Logic's:

- **Link** (yellow while on, Logic's Content Link): the Piano Roll follows the selection. Off, it
  keeps showing its regions whatever is selected in the Tracks area (View › Link too).
- **Catch**: it follows the playhead, turning the page at its right edge, like the Tracks area's
  (see [tracks-area.md](tracks-area.md)); ` turns it on and off while the Piano Roll has the focus.
- **Flex** (only while the track matches the groove track): Show Flex Pitch/Time (⌃F), see below.

### Groove view

On a track matching the groove track (see [tracks-area.md](tracks-area.md)), the notes are shown
where they play: at the groove's hits. The notes as recorded are kept (the original MIDI): where
a note plays elsewhere, an outline shows where it was recorded. Editing depends on **Flex**:

- **Flex on**: moving or resizing a note changes where the groove plays it; its own timing (the
  original) stays. Kept per note as ticks from where the groove puts it, so it follows the groove.
- **Flex off**: a note moved or resized moves its own timing by as much, and the groove places it
  again (at the hit nearest its new place), with its edits there kept.

New and pasted notes go where they're put (with Flex off, their own timing is: the groove places
them). **Reset to Groove Timing** (the context menu) drops the edits made with Flex on (of the
selected notes, or all of them). Unticking Match Groove Track plays the originals.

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
| Grid | Double click, or ⌃-click (Ctrl) | A new note, with the last length and velocity used; dragging sets its length |
| Grid, note | Right click | Context menu: cut, copy, paste, delete, select all, quantize, reset to groove timing, transpose |
| Ruler | Click | Moves the playhead |
| Anything | Hold Ctrl while dragging | No snapping |

| Key | Command |
| --- | --- |
| E | Show or hide the Piano Roll |
| Q | Quantize the selected notes (all of them if none is selected) |
| ⌥↑ / ⌥↓ | Transpose the selected notes a semitone |
| ⌥⇧↑ / ⌥⇧↓ | Transpose them an octave |
| ⌃A, ⌃X ⌃C ⌃V, ⌫ | Select all, cut, copy, paste at the playhead, delete: the notes when the Piano Roll has the focus |

Notes moved past the end of their region make it longer, up to the end of that bar.

## Musical Typing (⌃K)

Logic's Musical Typing window (Window › Show Musical Typing): the computer's keyboard as a piano,
or an on screen piano keyboard to click. Two buttons at its top left switch between them
(**Keyboard**, a piano; **Musical Typing**, a key). Over both, the range played on a whole piano:
drag the blue rectangle to move it, or click the overview elsewhere to move it there.

What's played goes through the engine as a MIDI keyboard's would (`Session::sendMidi()`): it
plays the selected software instrument track and those with Input Monitoring on, and it's
recorded on the armed tracks (or the selected one) while recording. The keys held light up.

**Musical Typing**, with Logic's layout:

| Keys | What they do |
| --- | --- |
| A W S E D F T G Y H U J K O L P ; ' | The notes, white keys on the middle row and black keys above |
| Z / X | Octave down / up (also the arrows beside the overview) |
| C / V | Velocity down / up (in 12 steps; 98 at first) |
| 1 / 2 | Pitch bend down / up, while held |
| 3 … 8 | Modulation: 3 off, 4 to 8 a fifth of the wheel more each (8: all of it) |
| Tab | Sustain, while it's held (like a pedal) |

The keys drawn can be clicked too (the pitch bend ones bend while the click lasts). While the
window is shown, the keys it plays never run shortcuts (K isn't the metronome, S isn't solo…),
whichever window has the keyboard: the main window passes them to it first, and the window itself
takes the keyboard whenever it's shown or clicked. Other keys (Space, R, Return…) and keys with ⌃
(Ctrl) or ⌥ run the app's commands as usual, from either window. When either window loses the
keyboard or Musical Typing is hidden, what it was holding is let go (notes, sustain, the wheels),
since the key releases would go elsewhere.

**Keyboard**: a piano of as many octaves as fit the window (from a C to a C), with C keys named.
Click a key to play it: lower on a key plays it louder, higher softer, as in Logic. Dragging
across the keys plays each one reached (a glissando). The triangles at its sides move it an
octave. The computer's keys keep playing Musical Typing's notes.

**Pitch bend and modulation** reach the instruments as the wheels of a MIDI keyboard do (pitch
bend, CC 1), from Musical Typing or a keyboard: the built-in synth bends ±2 semitones, and the
modulation wheel adds vibrato (up to half a semitone more than its Vibrato setting). CLAP
instruments get them as MIDI. They aren't recorded (regions hold notes only).

## MIDI keyboards

Any MIDI keyboard or controller plays the selected software instrument track, as in Logic: there's
nothing to set up. Instrument tracks with Input Monitoring (I) on are played too, selected or not;
armed ones (R) record what's played (see [recording.md](recording.md#recording)). Every MIDI source PipeWire knows (USB devices through its MIDI bridge,
Bluetooth MIDI, other apps) is connected to Levels Pro's MIDI input, those plugged in later too,
and their messages are merged. Notes are played on the next audio buffer; a note off goes to the
instrument its note on went to, even if another track was selected meanwhile. The sustain pedal
(CC 64) holds the notes released while it's down, and All Notes Off (CC 123, 120) stops them. The
keys held light up on Musical Typing's and the Piano Roll's keyboards. Velocity is the keyboard's;
the pitch bend and modulation wheels work as Musical Typing's do (see above); other controllers
aren't used yet.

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
