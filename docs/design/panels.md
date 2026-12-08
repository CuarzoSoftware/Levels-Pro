# Panels

The four buttons on the left of the control bar open Logic's panels around the Tracks area. The
Inspector starts shown, the others hidden; the View menu has them too, with their keys.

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
| Splitter over the Mixer | the Mixer's height | 430 – window | 470 |

## Library (Y)

Logic's Library lists the sounds (patches) for the selected track: instruments for a software
instrument track, samples and channel strip settings for an audio track. Levels Pro's lists the
built-in sounds for a software instrument track: the "Library / All Sounds" header, the track's
icon and name, a search field and a two-column browser, categories on the left and their sounds on
the right. The track's sound is highlighted in blue; clicking another one loads it (and renames
the track after it, if it was named after its sound). Typing in the search field lists the sounds
of every category that match. For an audio track the browser says there's nothing for it.

## Inspector (I)

The selected channel's strip next to where it goes (Stereo Out, or the aux playing the bus it
outputs to), as in the Mixer: everything on them works. They share the Inspector's width. Like
Logic's, pressing the level knob of one of the track's sends (in the Inspector or the Mixer) shows
the aux that send feeds at the right instead; selecting another channel goes back to the output's
strip. A double click on a strip's name renames the channel.

The channel shown is the one selected in the Tracks area or the Mixer: clicking in the
Inspector's strips (the destination's included) never changes it.

## Quick Help (?)

A 132 pt section on top of the Inspector's column (the column shows Quick Help alone when the
Inspector is hidden). It names what's under the pointer and says what it does, with its key if it
has one. Views register their texts in `QuickHelp` (`src/UI/QuickHelp.h`): a fixed text per node,
or a function that looks at where the pointer is (the ruler, regions, inserts, LCD fields).

## Toolbar (⌥⌘T)

A row of text buttons under the control bar for frequent commands: Import, New Track · Split,
Repeat, Loop · Set Cycle, Snap · Zoom Out, Zoom In · Bounce. Buttons dim while their command can't
run; Snap stays lit while snapping is on. Logic lets users customize this row; Levels Pro doesn't.
