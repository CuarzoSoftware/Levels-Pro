# Tracks area

Code: `src/UI/TracksArea.cpp`.

## Bar (30 pt)

Show/Hide Automation, **Show/Hide Flex** (⌃F) and **Catch** on the left (blue while on), `Snap`, then Logic's tool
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
  **+** (new track) and, at its right, the **Global Tracks** button (see [Global tracks](#global-tracks)).
- **Groove track** column (14 pt, at the header's left edge, Logic's, a shade darker while there's a
  groove track): a gold star on the groove track; with one, every other track shows a **Match
  Groove Track** checkbox. A software instrument track's MIDI regions then play with its timing (and
  show their notes where they play, as they show Quantize, Transpose and Gate Time); an
  audio track follows it through Flex (turned on with the checkbox if it's off): its transients
  move to the groove track's hits (its quantize markers, drawn in the Flex view). Without a groove
  track, a gray star shows under the pointer: a click makes that track the groove track. One per
  project. An audio groove track's hits are its transients (as Flex finds them), so MIDI tracks
  can follow a recorded drum loop (at the project's tempo: one of another tempo drifts off the
  grid, so set it to Flex & Follow, see Smart Tempo). Also in the Track menu and the header's
  shortcut menu: **Groove Track** (the selected track) and **Match Groove Track**. The Piano Roll
  shows a matching track's notes where they play (see [midi.md](midi.md#groove-view)).
- **Flex** shown (⌃F): an audio track's **Track Flex** button after M S R I, and its **Flex pop-up**
  beside its name (see [Flex](#flex)).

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
| Flex | X | Drags flex markers without the Flex view (turns the track's Flex on; see [Flex](#flex)) |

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

## Flex

Logic's Flex Time and Flex Pitch (code: `src/UI/TracksFlex.cpp`; the DSP in `src/Audio/Flex.cpp`).
**Show Flex Pitch/Time** (⌃F, Logic's ⌘F, or the bar's button) adds to each audio track's header
the **Track Flex** button (after M S R I, blue while on) and, beside its name, the **Flex pop-up**: Off, Flex Pitch,
Automatic (picks Monophonic, Slicing or Polyphonic by listening), Slicing, Rhythmic, Monophonic,
Polyphonic, Speed (FX), Tempophone (FX). Shift-click: every audio track. The Inspector's **Flex**
section has the mode's parameters; the Region inspector has the region's **Flex** checkbox and,
flexed, its Quantize, Q-Swing, Q-Strength and Q-Range (audio quantized like MIDI: its transients
move to the grid).

### Smart Tempo

Logic's (code: `src/Model/SmartTempo.cpp`, detection in `src/Audio/Flex.cpp`). Imported audio's
tempo is found while it's read (60 … 200 BPM, to a hundredth, and its first downbeat; a loop too
short for that: the tempo from its length, as whole bars). Regions of other audio get it in the
background. Without a steady beat (speech, a pad) it has none.

- **Project tempo mode** (the LCD, under the tempo, and Project Settings › Smart Tempo): **Keep**,
  the project keeps its tempo; **Adapt**, an imported file gives the project its tempo, and
  moves to have its first downbeat on a bar (its start trimmed if that would put it before bar
  1); **Automatic** (the default), Adapt while nothing else is in the project, else Keep.
- **Set imported audio to Flex & Follow** (Project Settings › Smart Tempo): with Keep, imported
  audio gets Flex & Follow On.
- **Flex & Follow** (the Region inspector, on a track with Flex; set on, it turns the track's
  Flex on): the region is stretched from its own tempo to the project's, and moves and resizes
  with tempo changes, like MIDI. **On**: as a whole. **Bars**: each of its downbeats (the hit
  nearest it) on the project's bars; **Beats**: each of its beats on the project's beats. Both
  put its first beat on the project's nearest beat. It's what makes a loop of another tempo
  keep time, and what a groove track should be when it isn't at the project's tempo.
- **Tempo** (the Region shortcut menu and Edit › Tempo): **Apply Region Tempo to Project Tempo**
  (the project takes it, the region's downbeat on the nearest bar), **Apply Project Tempo to
  Region** (the region's tempo set to the project's), **Show Smart Tempo Editor**.
- **Smart Tempo Editor** (a tab of the editor pane, next to Piano Roll; selecting only audio
  regions shows it, a MIDI region the Piano Roll): the selected audio region's whole file, the
  part it plays lighter, with the beats at its tempo over the waveform: downbeats orange with
  their bar numbers in the ruler, the others gray (zoomed out, only the downbeats). Its local
  inspector shows the tempo (with ×2 and ÷2), the tempo Smart Tempo found, the downbeat and Flex &
  Follow, and **Reset** (back to what was found) and **Apply** (to the project's tempo).
  - The **downbeat's flag** (bar 1) dragged moves the bars along the audio: *Set Downbeat*. Unless
    the project keeps its tempo (Keep) or the region follows it (Flex & Follow places its bars
    itself), the region moves to have the new downbeat on the nearest bar, as Logic's does.
  - **Another beat** dragged stretches the beats from the downbeat: the region's tempo changes
    (with Flex & Follow, the region resizes and plays at the new reading).
  - **Right click**: Set Downbeat Here (on the beat under the pointer, or where it is), Double and
    Halve Tempo, Reset to Detected Tempo, Apply Region Tempo to Project Tempo.

  Edits are kept in the project (the region's tempo and downbeat) and never change the file; each
  is an undo step. Scrolling moves along the file, ⌃ scroll zooms.

A flexed region's waveform is drawn as it plays (as rendered; while it renders, the recording
through the warp, a column at a time). In Flex Time, on its waveform:

- **Transient markers**: faded gray lines where each attack plays.
- **Flex markers**: white lines with an orange handle on top. **Quantize markers** (its Quantize's):
  white, without a handle.
- A click on the waveform's **upper half** makes a marker there (on a transient within 8 pt); on its
  **lower half**, three: there and on the transients before and after it. Ghost lines show where
  while the pointer moves. Then dragging moves it: the audio between it and its neighbours (or the
  region's edges) stretches and squeezes, shaded **orange** where it's expanded and **green** where
  it's compressed. Past a neighbour, the neighbour jumps to the next transient (the previous one,
  leftward). ⌥-drag moves a marker without moving the audio. Markers snap to the grid with Snap.
  Dragging a quantize marker makes the region's quantize markers its own (its Quantize goes Off).
- Double-click or the Eraser deletes a marker. Its shortcut menu: Delete Flex Marker, Set to
  Neutral Position, Delete All Flex Markers, Delete Manually Created Flex Markers, Slice at
  Transient Markers (also in Edit › Flex, and in the region's menu while it's flexed).

In **Flex Pitch**, the waveform fades and the notes found in it are drawn as bars at their pitch
(those moved off their sung pitch keep a faint line there), with the pitch curve through them.
Click selects a note (Shift adds); dragging it up or down moves it by semitones; double-click puts it
on the nearest semitone. A selected note shows six **hotspots**, dragged up or down: upper left
Pitch Drift at its start, upper middle Vibrato, upper right Pitch Drift at its end, lower left Gain
(−30 … +30 dB), lower middle Fine Pitch (cents), lower right Formant Shift. Edit › Flex: Quantize
Pitch, Set to Original Pitch, **Create MIDI Track from Flex Pitch Data** (a software instrument
track below, a MIDI region per audio region). The Region inspector's **Pitch Correction**, **Scale
Quantize** and **Key** pull every note toward the scale.

## Global tracks

Logic's global tracks: lanes over the tracks for things that belong to the whole project, not to
one track. Code: `src/UI/GlobalTracks.cpp`, model in `src/Model/Global.cpp` and `TimeMap.cpp`.

- **Show/Hide Global Tracks** (⌥G, the button at the right of the headers' **+**, or Track ›
  Global Tracks). Right-clicking the button or a global header opens the lanes menu: each lane
  shown or hidden on its own (Arrangement, Marker, Signature, Tempo). What's shown is saved with the
  project, not undone.
- They sit under the ruler and don't scroll vertically with the tracks. Headers on the left, lanes
  on the right, sharing the tracks' zoom and horizontal scroll.

| Lane | Height | What it's for |
|---|---|---|
| Arrangement | 26 pt | The song's sections (Intro, Verse, Chorus…): move or copy whole parts of the song |
| Marker | 22 pt | Named places to jump to and to remember (Logic's markers) |
| Signature | 22 pt | Time signature and key changes |
| Tempo | 64 pt | Tempo changes, as a stepped line |

- **Arrangement**: the header's **+** adds an 8-bar section after the last one, named with the next
  unused of Intro, Verse, Chorus, Bridge, Outro… and colored by name. A click selects a section and
  the regions that start in it; dragging moves it with its content (regions split at its edges,
  automation and markers too) and the sections after close the gap and open one where it lands;
  Option-drag copies it. The right edge resizes it. A double click renames it; the shortcut menu
  has Name (the usual names), Rename…, Delete (with its content) and Delete Marker Only. Track ›
  Add Arrangement Marker.
- **Marker**: the header's **+** (or Navigate › Create Marker) adds one at the bar nearest the
  playhead, "Marker N"; each lasts until the next one. A click moves the playhead to it; dragging
  moves it (snapped); a double click renames it (on empty space, adds one). The shortcut menu has
  Rename…, Color and Delete Marker. Navigate › Go to Previous / Next Marker.
- **Signature**: the time signature and key in effect from each change, at its bar ("3/4", "A
  minor"). A click opens a menu to set the time signature or key at that bar, or delete the change.
  The first ones are the project's (as the control bar's).
- **Tempo**: the tempo at the playhead in the header. A line steps at each change, with its points
  and bpm; guide values at the right. Dragging a point moves it in time and tempo; dragging the line
  between two points changes that stretch's tempo; a double click adds a point; the shortcut menu
  deletes one. MIDI regions, Flex & Follow audio, automation and the cycle keep their bars and beats
  when tempos change; other audio keeps its time. The metronome follows tempo and signature changes.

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
