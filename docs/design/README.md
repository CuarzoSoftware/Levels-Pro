# Levels Pro: design

Levels Pro follows the visual design of Logic Pro for Mac (version 11, dark). These documents are
the specification the code is written against: every color and size in `src/UI/Theme.h` comes from
here.

![Levels Pro](levels-pro.png)

| Document | What it covers |
| --- | --- |
| [colors.md](colors.md) | Palette, typography, the 24 track colors |
| [control-bar.md](control-bar.md) | Title bar, control bar, transport, LCD, master volume |
| [tracks-area.md](tracks-area.md) | Track headers, ruler, grid, regions, playhead, cycle |
| [mixer.md](mixer.md) | Channel strips: pan, fader, meter, mute and solo |
| [plugins.md](plugins.md) | CLAP effects: insert slots, the picker, the parameter window |
| [recording.md](recording.md) | Settings (Audio devices, buffer, monitoring; Recording), Record Enable, Input Monitoring, recording, metronome, count-in |
| [midi.md](midi.md) | Instrument tracks, the New Track dialog, the Piano Roll, Musical Typing, MIDI files |
| [drummer.md](drummer.md) | Drummer tracks and regions, the Drummer Editor, multi-output kits |
| [automation.md](automation.md) | Automation lanes, curves and points, the modes, recording it |
| [interaction.md](interaction.md) | Pointer gestures, key commands, menus |
| [../architecture.md](../architecture.md) | Code layout, the audio engine, the project file |

## Window layout

```
┌──────────────────────────────────────────────────────────────────────┐
│ ● ● ●                     Song - Tracks                              │ title bar      28
├──────────────────────────────────────────────────────────────────────┤
│ [mixer]   [◀◀ ▶▶ ■ ▶ ● ⟳] [ 001 1 1 001 | 120.0 | 4/4 ] [1234 ⧍] ─●─ │ control bar    52
├──────────────────────────────────────────────────────────────────────┤
│ [Snap]                                                  Zoom [−] [+] │ Tracks bar     30
├───────────────────────┬──────────────────────────────────────────────┤
│ [+]                   │ 1     3     5     7     9     11             │ ruler          38
├───────────────────────┼──────────────────────────────────────────────┤
│ 1 ▒ Audio 1           │ ┌region────────┐                             │ track lanes    64 each
│ [M][S][R][I] ──●─ (o) │ └~~~~~~~~~~~~~~┘                             │
├───────────────────────┴──────────────────────────────────────────────┤
│ ═══════════════════════ splitter (drag) ════════════════════════════ │                 7
│ Mixer                                                                │ Mixer bar      30
│ ┌────┬────┬────┐                                             ┌─────┐ │
│ │ ch │ ch │ ch │  …                                          │ Out │ │ strips 70 wide
│ └────┴────┴────┘                                             └─────┘ │
└──────────────────────────────────────────────────────────────────────┘
  headers: 300 wide                                    sizes in points
```

Logic puts everything in one window: the control bar on top, the Tracks area as the main view and
the Mixer as a pane that opens below it (key X). Levels Pro keeps that structure, and has the
panels the control bar's view buttons open: the Toolbar under the control bar and the Library and
the Inspector (with Quick Help on top) on the left of the Tracks area and the Mixer
([panels.md](panels.md)). Of the editors there's the Piano Roll (key E), which shares the Mixer's
pane: X and E swap between them ([midi.md](midi.md)).

## Principles

- **Dark, neutral grays.** The interface is a ramp of grays with no hue; color is kept for what
  carries meaning: the track colors, the green of Play and the meters, the yellow of Cycle and Solo,
  the teal of Mute, the red of recording, the orange of input monitoring, the blue of what's
  selected.
- **Depth by lightness.** Controls are lighter than the surface they sit on, wells (LCD, meters,
  value boxes, slider grooves) are darker. No borders except 1 pt dividers between panes.
- **Selection lightens.** A selected track header or channel strip is the same gray, lighter. A
  selected region shows its name on a pale strip.
- **Small type.** 11 to 13 pt for nearly everything; the LCD is the only place with big digits.

## What is in scope

Projects (new, open, save), audio tracks with volume, pan, mute and solo, regions that can be
imported, moved, trimmed, split, copied, repeated and looped, the cycle range, the Tracks area and
the Mixer, sends and auxes, CLAP effects as inserts, software instrument tracks (built-in sounds or
CLAP instruments) with MIDI regions, the Piano Roll, Musical Typing, MIDI file import, audio
recording (with the audio settings, monitoring, metronome and count-in), and bouncing to a WAVE
file. MIDI recording, automation, fades and the other Logic editors are not there yet.

## References

The measurements were taken from Apple's own screenshots (the app is not available on Linux), at
their 2× scale, so sizes are in points and colors are as they appear in those images:

- Logic Pro User Guide for Mac (11.2): <https://support.apple.com/guide/logicpro/welcome/mac>,
  in particular the pages about the main window, the control bar and its LCD, track headers,
  the ruler and cycle area, regions, the Mixer and channel strip controls, and track colors.
- Logic Pro product page: <https://www.apple.com/logic-pro/>
- Apple Newsroom, May 2024 (Logic Pro 11 announcement, full window screenshots).

Values measured from a screenshot are exact for that image only: compression and the window's
vibrancy shift them by a few units. The control bar's gray (`#3A3A3C`) is the least certain one,
since Apple's images show it over different desktop backgrounds.
