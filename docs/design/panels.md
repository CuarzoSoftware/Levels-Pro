# Panels

The four buttons on the left of the control bar open Logic's panels around the Tracks area, and
the Note Pad's button, at its right end, the Note Pad on the window's right. The Inspector starts
shown, the others hidden; the View menu has them too, with their keys.

```
┌──────────────────────────────────────────────────────────────────────┐
│ [▯ ◫ ? ▭] [mixer]    [◀◀ ▶▶ ■ ▶ ⟳] [ LCD ]                    ──●──  │ control bar    52
├──────────────────────────────────────────────────────────────────────┤
│ [Import] [New Track]  [Split] [Repeat] [Loop]  [Set Cycle] [Snap] …  │ toolbar        34
├────────────┬──────────────┬──────────────────────────────────────────┤
│ Library    │ QUICK HELP   │ Tracks area                              │
│            │ title, text  │                                          │ 132
│  [icon]    ├──────────────┤                                          │
│  Audio 1   │ Track: name  │                                          │
│ [search]   │ ┌────┬─────┐ │                                          │
│            │ │trk │ Out │ │                                          │
│            │ └────┴─────┘ │──────────── splitter ────────────────────│
│            │              │ Mixer                                    │
└────────────┴──────────────┴──────────────────────────────────────────┘
   270           2 × 84 + 1
```

## Sizes

The panels' edges can be dragged (an invisible 6 pt strip over each, with a resize cursor);
double-clicking one returns the panel to its usual size. Sizes aren't saved yet.

| Edge | Resizes | Range (pt) | Usual |
| --- | --- | --- | --- |
| Library's right edge | its width | 200 – 520 | 270 |
| Inspector's right edge | its width; the two strips share it | 169 – 301 | 169 |
| Quick Help's bottom edge | its height | 70 – 400 | 132 |
| Note Pad's left edge | its width | 200 – 520 | 260 |
| Splitter over the Mixer | the Mixer's height | 430 – window | 470 |

## Library (Y)

Logic's Library lists the sounds (patches) for the selected track: instruments for a software
instrument track, samples and channel strip settings for an audio track. Levels Pro's lists the
built-in sounds for a software instrument track: the "Library / All Sounds" header, the track's
icon and name, a search field and a two-column browser, categories on the left and their sounds on
the right. The track's sound is highlighted in blue; clicking another one loads it (and renames
the track after it, if it was named after its sound). Typing in the search field lists the sounds
of every category that match.

Like Logic's, it also lists:

- **Drummer**: the drummers by genre (a yellow mark). Clicking one makes the track a Drummer track
  (see [drummer.md](drummer.md)); dragging one onto the Tracks area makes the track it's let go on
  one, or a new track below the last.
- **User Patches**: the patches saved with **Save…** at the bottom (the track's instrument and
  inserts); **Delete** deletes the one clicked last. Audio tracks list only these.
- With a Drummer region selected ("Library / Drummer Presets"): the drummers on the left, and the
  presets of the one chosen on the right, the built-in ones and then the user's. Clicking one loads
  it on the selected Drummer regions (keeping their locked fills and swing); Save… saves the
  region's settings as a preset.

## Inspector (I)

The selected channel's strip next to where it goes (Stereo Out, or the aux playing the bus it
outputs to), as in the Mixer: everything on them works. They share the Inspector's width. Like
Logic's, pressing the level knob of one of the track's sends (in the Inspector or the Mixer) shows
the aux that send feeds at the right instead; selecting another channel goes back to the output's
strip. A double click on a strip's name renames the channel.

The channel shown is the one selected in the Tracks area or the Mixer: clicking in the
Inspector's strips (the destination's included) never changes it.

### Region inspector

On top of the Inspector, like Logic's: "Region: name" (or "N regions selected"); a click on the
title folds it. With several regions selected a change goes for all of them: drags move each one's
value by as much, values that differ show `*`, ⌥⇧ sets them all to the same value. Double click: back
to the default.

- **MIDI**: Mute, Loop, Quantize (straight, triplet and mixed grids), Q-Swing, Transpose, Velocity;
  under More: Q-Strength, Q-Range, Q-Flam, Dynamics, Gate Time, Delay. They change how the region
  plays, not its notes.
- **Audio**: Mute, Loop, Gain, Reverse, Fade In and its Curve, Fade Out, its Type (Out, X, EqP,
  X S: the last three crossfade with the next region) and Curve, its **Tempo** (Smart Tempo's:
  drag to correct it, double click to go back to what was found; "—" without a steady beat,
  "…" while it's found) and, on a track with Flex, **Flex & Follow** (Off, On, Bars, Beats); under
  More: Delay.
- Both: Color (the track's, or one of the palette), Position, Length, Lock (it can't be moved).

### Group Settings

Below it while the selected track is in a Mixer group (or one was opened from a Group slot): "Group
N: name". Checkboxes: Groups Active (all groups, ⇧G), On, the Name (click to edit), and what the group
links: Editing (Selection), Automation Mode, Volume, Mute, Pan, Solo, Record, Sends.

## Quick Help (?)

A 132 pt section on top of the Inspector's column (the column shows Quick Help alone when the
Inspector is hidden). It names what's under the pointer and says what it does, with its key if it
has one. Views register their texts in `QuickHelp` (`src/UI/QuickHelp.h`): a fixed text per node,
or a function that looks at where the pointer is (the ruler, regions, inserts, LCD fields).

## Toolbar (⌃⌥T)

A row of text buttons under the control bar for frequent commands: Import, New Track · Split,
Repeat, Loop · Set Cycle, Snap · Zoom Out, Zoom In · Bounce. Buttons dim while their command can't
run; Snap stays lit while snapping is on. Logic lets users customize this row; Levels Pro doesn't.

## Note Pad (⌃⌥P)

Logic's Note Pad, on the window's right: notes typed in place, saved with the project. Its bar has
two tabs: **Project** (one page for the whole project) and **Track** (a page for each track: the
selected one's). The project's or the track's name is above the text; an empty page says what it's
for. Return starts a new line; the page scrolls with the caret. Typing isn't an undo step (the text
field has its own undo while it's being edited), and undo leaves the notes as they are.
