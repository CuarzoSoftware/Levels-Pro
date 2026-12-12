# Tracks area

Code: `src/UI/TracksArea.cpp`.

## Bar (30 pt)

Show/Hide Automation and **Catch** on the left (both blue while on), `Snap`, then Logic's tool
menus: the **Left-click tool** and the **Control-click tool** (the one used while ⌃ is held), each a
button with the tool's icon and an arrow. A third, the **Right-click tool**, shows when Settings ›
General › Right Mouse Button is *Is Assignable to a Tool* (see [Right mouse button](#right-mouse-button)). Resting the pointer on one for a second shows a pale yellow help tag (Logic's, Marco's `MHelpTag`)
with the slot and its tool, and the tool's key: "Left-click Tool: Pointer Tool  T". Any move hides it;
it never takes the pointer or the keyboard. The zoom buttons are on the right.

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
  every track); double-clicking it brings the track back to the default 64 pt (every selected
  track, when it is one of them). Regions and their waveforms fill the lane. Heights are saved with
  the project.
- The selected header is lighter (`#737373`). Shift-click selects the range from the selected track to
  the one clicked; ⌃-click adds a track to the selection or takes it out (Track Stacks are made of the selected tracks). Over the headers, a toolbar with
  **+** (new track).
- **Groove track** strip (11 pt, at the header's left edge, Logic's): a star on the groove track;
  with one, the other instrument tracks show a **Match** checkbox (their MIDI regions play with
  its timing). Without one, a star shows under the pointer: a click makes that track the groove
  track. One per project.

## Track stacks (Logic's)

Selected tracks become the **subtracks** of a new **main track** (Track › Create Track Stack ⌃⇧D,
or directly: Folder ⌃⇧H, Summing ⌃⇧G). Tracks that weren't next to each other are gathered under
the first. Stacks don't nest.

- **Folder stack**: the main track ("Folder 1") has no regions and no audio; its fader, mute and
  solo act on its subtracks like a VCA (their own settings stay). Its strip has no slots.
- **Summing stack**: the main track ("Sum 1") is an aux playing a free bus; the subtracks' outputs
  go to that bus, so its inserts, sends and fader process them together.
- The main track's header has a **disclosure arrow** (Option-click: every stack's) that shows or
  hides the subtracks; the subtracks are indented, with a line in the stack's color. Its icon is
  three stacked layers. Its lane shows an **overview** of the subtracks' regions, one band each.
- A track (or several selected ones, dragged together) dragged between subtracks joins the stack; one dragged out of it leaves (a summing
  stack's subtrack back to Stereo Out). A new track made while a subtrack (or an open main track)
  is selected goes into the stack. Moving a main track moves its stack; deleting it deletes it.
- **Flatten Stack** removes the main track; the subtracks stay (a summing stack's go back to where
  the main track went).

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

## Take folders

An audio region holding takes recorded over each other (see
[Take folders](recording.md#take-folders)): a disclosure triangle and the Take Folder menu's
button in its name strip; open, its take lanes below the track's lane (each three quarters of the
track's height, at least 34 pt), where the Pointer and the Pencil comp: drag across a take to play
that part of it, click a part to switch it to that take, drag a part's edge to move it.

## Tools (T)

Like Logic's: T opens the Tool menu at the pointer (its letters pick a tool; T twice goes back to
the Pointer). Each tool has its own cursor. The Pointer covers what the others do when it can.

| Tool | Key | Does |
| --- | --- | --- |
| Pointer | T | Selects, moves, trims, loops; in a marquee, splits at its edges and selects the pieces |
| Pencil | P | Draws a one-bar MIDI region; draws automation points |
| Eraser | E | Deletes the region clicked (or the selection); automation points |
| Text | ⇧T | Renames the region in place |
| Scissors | I | Splits where it's let go (a line and a help tag follow it); ⌥ splits into equal parts |
| Join | J | Joins the selected regions (audio from different sources is mixed into a new file) |
| Solo | S | Plays only that region while held |
| Mute | M | Mutes or unmutes it (a muted region is gray, its name after a dot) |
| Zoom | Y | A rectangle zooms in; a click zooms back |
| Fade | A | Drags a fade in or out, or a crossfade over two regions; a drag on a fade bends it; ⌥-click removes it |
| Gain | | Drags the region's gain (a yellow line and the dB); ⌥-click resets it |
| Automation Select | U | Selects automation points without adding any |
| Automation Curve | W | Bends a segment; ⌥-click makes it a step |
| Marquee | R | Selects a range of time on tracks: ⌫ deletes it, ⌃T splits at its edges, Mute mutes it |

### Right mouse button

Settings › General › Right Mouse Button, as Logic's (in the Tracks area; elsewhere a right-click
always opens the shortcut menu):

| Setting | A right-click… |
| --- | --- |
| Opens Shortcut Menu (the default) | opens the menu of the region, or of the empty lane, under the pointer |
| Is Assignable to a Tool | does what a left-click does, with the Right-click tool (the Pencil at first) |
| Opens Tool Menu | opens the Tool menu at the pointer: the tool chosen becomes the Left-click tool |
| Opens Tool and Shortcut Menu | opens the Tool menu with the shortcut menu below it |

Drags show a **help tag** (Logic's black box) with what they do: Move Region, Copy Region, Resize,
Loop, Marquee, Fade, Gain… and the position or length.

A 1 pt light line (`#DADADA`) down the workspace, with a small pentagon head on the ruler's lower
half.

**Catch** (Logic's, the bar's button or `): while it's on, the view follows the playhead, turning
the page when the playhead reaches its right edge; moved out of view (Go to Beginning, a click in
the Piano Roll's ruler), the view goes to it. Scrolling along the timeline by hand while playing
turns it off; starting playback or moving the playhead turns it on again (Settings › General ›
Catch, both on by default). The Piano Roll has its own Catch.

## Zoom and scroll

- Horizontal zoom from 1 to 4000 pt per second: the buttons, ⌃← and ⌃→, Ctrl + scrolling
  sideways, Alt + a mouse wheel, or a two finger pinch on the touchpad (all around the pointer).
- Ctrl + scrolling up or down makes every track taller or shorter (from 48 to 400 pt), each in
  proportion to its height, the track under the pointer staying where it is. Not an undo step,
  like dragging a track's resize handle.
- Scroll: both axes with a touchpad; a wheel scrolls vertically, or horizontally with Shift.
- Scrolling is **kinetic**: after the fingers lift, the view keeps going and slows down (the same
  curve as Kay's `AKScroll`); wheel steps glide to where they lead. It stops at the ends of the
  view (no rubber band), and when the timeline is pressed, zoomed, or moved by the playhead.
