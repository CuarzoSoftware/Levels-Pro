# Tracks area

Code: `src/UI/TracksArea.cpp`.

## Bar (30 pt)

`Snap` on the left (blue while on) and the zoom buttons on the right.

## Track headers (300 pt wide, 64 pt tall by default)

```
┌────┬──────┬───────────────────────────────────┐
│    │      │ Audio 1                           │
│ 1  │ icon │ [M][S]  (───────●───)   (pan)     │
└────┴──────┴───────────────────────────────────┘
```

- Number (11 pt, secondary text), then the icon: a dark rounded square with a waveform in the
  track's color.
- Name (13 pt). A double click, or Shift-Return, edits it in place.
- **M** and **S**: 20×18 buttons joined together. Mute lights teal (`#268692`), Solo yellow
  (`#B78D2B`). While any track is soloed, the others are silent.
- **Volume slider**: a dark pill with a round knob; the track's level meter runs inside the pill,
  green, behind the knob. A double click (or Alt-click) returns it to 0 dB.
- **Pan knob** (24 pt): a ring with a green arc from the center to its position. Dragged up and
  down; a double click centers it.
- **Height**: dragging a header's bottom edge resizes that track, from 48 to 400 pt (with Shift,
  every track). Regions and their waveforms fill the lane. Heights are saved with the project.
- The selected header is lighter (`#737373`). Over the headers, a toolbar with **+** (new track).

## Ruler (38 pt)

- **Upper half** (18 pt, `#545454`): bar numbers at the left of each bar line. It's also the
  **cycle area**: a strip with rounded ends from the left to the right locator, yellow while cycle
  is on, gray while off.
- **Lower half** (20 pt, `#333333`): tick marks for bars, beats and divisions, shorter and dimmer
  at each level. The playhead's head lives here.
- How many bars are numbered depends on the zoom: every bar, every 2, 4, 8…, so labels never touch.

## Workspace

- Background `#2E2E2E`; the selected track's lane is slightly lighter.
- Vertical grid lines at bars, beats and divisions (`#454545`, `#3F3F3F`, `#393939`); the finer
  ones disappear as the zoom goes out.
- A 1 pt line between lanes.

## Regions

```
┌─────────────────────────────┐
│ name                        │  18 pt name strip
│▁▂▅▇▅▃▂▁▁▂▃▅▇▇▅▃▂▁▁▁▂▃▅▃▂▁▁▁│  waveform
└─────────────────────────────┘
```

- A rounded rectangle (radius 4) in the track's color (second palette row), outlined in near black.
- The name on top, 10.5 pt, white.
- The waveform in the pale tint of the color, as min/max columns, one per pixel. Stereo files show
  both channels summed in one waveform (Logic shows two; that's for later).
- **Selected**: the name strip turns pale, with the name in a dark shade of the color.
- **Looped** (L): the region repeats until the next region of its track, or the project's end
  (the bar after the last region, and never before bar 129, as Logic's default project length).
  Its repetitions are drawn darker, without a name, and can't be edited by themselves: they
  follow the region when it's moved or trimmed.
- **Looping by hand**: over the right edge of a region's name strip the cursor becomes the Loop
  pointer (a circular arrow); dragging from there sets how far the region repeats. Below the name
  strip the same edge trims. The end of the repetitions can be dragged the same way, at the same
  height; back at the region's end, it stops looping. The Loop pointer is an image set with
  `MApp::setCursorImage()` (the standard cursor shapes have none); with a Marco that lacks it,
  the `alias` shape is used instead.
- Regions never overlap on a track: one dropped over another cuts away what it covers, as Logic
  does with its default drag mode (*No Overlap*).

## Playhead

A 1 pt light line (`#DADADA`) down the workspace, with a small pentagon head on the ruler's lower
half. While playing it scrolls the view by pages when it reaches the right edge.

## Zoom and scroll

- Horizontal zoom from 1 to 4000 pt per second: the buttons, ⌘← and ⌘→, Ctrl + scroll, or a two
  finger pinch on the touchpad (both around the pointer).
- Scroll: both axes with a touchpad; a wheel scrolls vertically, or horizontally with Shift.
- Scrolling is **kinetic**: after the fingers lift, the view keeps going and slows down (the same
  curve as Kay's `AKScroll`); wheel steps glide to where they lead. It stops at the ends of the
  view (no rubber band), and when the timeline is pressed, zoomed, or moved by the playhead.
