# Title bar and control bar

Code: `src/UI/MainWindow.cpp` (title bar), `src/UI/ControlBar.cpp`.

## Title bar (28 pt)

Same gray as the control bar, so both read as one surface. The window buttons on the left and the
title centered: `<project> - Tracks`, followed by `— Edited` while there are unsaved changes and by
what's being done in the background (`(Importing drums.wav…)`). The whole bar moves the window.

## Control bar (52 pt)

```
[ ▯ ◫ ? ▭ ][ mixer ]  [ ◀◀  ▶▶  ■  ▶  ●  ⟳ ] [ LCD ] [ ψ 1234⌄ ⧍⌄ ]       [ master volume ]
  left                        centered                                right
```

Buttons sit on **plates**: rounded rectangles (radius 7, 30 pt tall, `#4A4A4C`) that group related
buttons, split by hairlines. Glyphs are `#D0D0D0`.

- **View buttons** (left, one plate), as Logic's: Library, Inspector, Quick Help and Toolbar.
  Each one is lighter while its panel is shown. See [panels.md](panels.md).
- **Mixer** (left): shows and hides the Mixer. Lighter (`PlateActive`) while it's shown.
- **Transport** (one plate): Rewind, Forward, Stop, Play, Record, Cycle.
  - Play turns green (`#1E8A2F`, white glyph) while playing.
  - Record: a red circle (`#E0392F`) on a dark red plate (`#9A2A24`) while recording, blinking
    during the count-in. See [recording.md](recording.md).
  - Stop: once stops, again returns to the beginning (or to the cycle's start).
  - Rewind and Forward move by one bar.
  - Cycle turns yellow (`#BA9C44`) while on.
- **Tuner**, **Count-in** (`1234`) and **Metronome** (right of the LCD, one plate). Count-in and
  Metronome are violet (`#7D5BDD`) with a white glyph while on, like Logic's, and each has a ⌄ at
  its right: a press there (or a right-click anywhere on it) opens its menu.
  - Count-in's: None, 1 to 6 Bars, Recording Settings….
  - Metronome's (Logic's): Simple Mode, Click While Recording, Only During Count-in, Click While
    Playing (dimmed in Simple Mode), Metronome Settings… (Project Settings › Metronome, which also
    has the click's volume). The count-in always clicks.
- **Tuner** (a tuning fork, lit while open; also Window › Tuner): Logic's Tuner utility window.
  It listens to the selected audio track's input (the input device opens while it's shown), and
  shows the nearest note (C3 is middle C, as everywhere in the app), how far from it in cents on an
  arc (in tune at 12 o'clock; flat left, sharp right), green within 2 cents, orange within 15,
  red past that, and the frequency. Below: **Mute** (the input isn't heard while tuning; the
  same as recording it silent), what it listens to, and **Reference Tuning** (A = 440 Hz, dragged
  or scrolled from 410 to 470 in tenths; double-click: 440). Pitch: YIN on the input decimated to
  about 24 kHz, 20 times a second; what was heard stays 0.45 s. Code: `src/UI/Tuner.cpp`.
- **Master volume** (right): a slider for the output level with the output's meter inside it.
- **Note Pad** (right end, its own plate): shows and hides the Note Pad. See [panels.md](panels.md#note-pad-p).

## LCD

A dark blue-gray display (`#24262E`, radius 6) in Logic's *Beats & Project* mode:

```
 001  1  1  001 │ 120.0  │ 4/4
 BAR BEAT DIV TICK│ AUTO ⌄ │ Cmaj
```

- **Position**: bar, beat, division (sixteenths) and tick (240 per division, 960 per quarter).
  Leading zeros are dim (`#454955`). It follows the playhead.
- **Project tempo mode** (Smart Tempo, Logic's), under the tempo: a pop-up of KEEP (dim), ADAPT
  and AUTO. See [tracks-area.md](tracks-area.md#smart-tempo).
- Position, tempo, time signature and key show what's in effect at the playhead (they change with
  the global tracks' changes, see [tracks-area.md](tracks-area.md#global-tracks)); editing them
  edits the change in effect.
- **Tempo**: drag up or down (Shift: tenths), scroll, or double click to go back to 120.
  From 20 to 400 bpm. MIDI regions and audio with Flex & Follow keep their bars and beats (they
  move and resize with it); other audio keeps its time, the grid moves under it.
- **Time signature**: a click cycles through 4/4, 3/4, 2/4, 5/4, 6/8, 7/8, 12/8.
- **Key**: under the time signature, like Logic's ("Cmaj"), instead of a caption. Set in
  File › Project Settings (⌥P).
- Captions are 7 pt upper case in `#566778`.
