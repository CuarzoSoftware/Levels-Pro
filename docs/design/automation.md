# Automation

Track automation, as in Logic Pro: volume, pan, mute, the sends and every plug-in and instrument
parameter can change over time, drawn as curves on the tracks' lanes or recorded by moving the
controls while playing. Behavior and look follow the Automation chapter of Apple's Logic Pro User
Guide (Logic Pro 13: "Show automation curves", "Choose automation modes", "Automation settings",
"Snap automation to grid positions") and its screenshots.

## Showing it (A)

**View › Show Automation** (A, also in **Mix**, the track menu, and the Show/Hide Automation button at
the left of the Tracks area's bar, with Logic's glyph: a line rising through two points) shows it on
every track. Each lane
is then at least 86 pt tall, to make room for a new row in the track headers:

```
[ 1 | icon | Piano                                 ]
[   |      | [M][S] [R][I] (====volume====o) (pan) ]
[   |      | > [Read v] [Volume        v] [0.0 dB] ]
```

- **Disclosure triangle**: shows or hides the track's sub-lanes. Opening it with none adds one.
  Option-click: a sub-lane for every parameter with automation that the track's lane doesn't show
  (Logic's Reset Automation Subtracks).
- **Mode**: a popup in the mode's color (see Modes).
- **Parameter**: what the lane shows, in the parameter's color. Its menu lists Volume, Pan, Mute,
  the sends, and an item for each plug-in (and the instrument) that opens the menu of its
  parameters. Parameters with automation are marked with a dot (•). The menu bar can't nest menus
  that come and go with the plug-ins, which is why there are two menus. On the track's lane the menu
  starts with **Display Off** (⌃⇧Y: the lane shows no automation, its regions look and edit as
  without it, and the popup reads "Display Off") and **Cycle Through** (⌃Y).
- **On/Off**: with the pointer over the parameter of a lane with points, a blue button with the power
  glyph shows at its left. It turns the parameter's automation off: its curve and name turn gray, it
  doesn't play (the control is as it's set), and its points stay. While off, the button stays shown,
  gray. One undo step.
- **Value**: the parameter's value now. Dragging it moves the whole curve up or down (Logic's
  trim); without automation it moves the control (Shift or Control: finer).

Sub-lanes are below their track, as tall as its lane, with a darker header (#3A3A3A) holding only
the parameter and value popups, aligned with the track's own. With the pointer over a sub-lane
header, two buttons appear on its left, as in Logic 13: ⊗ at the top hides the sub-lane (its
automation stays) and ⊕ at the bottom adds another, showing a parameter that has automation but
isn't shown, if there's one. Dragging a sub-lane header up or down moves it among the others.
Regions are only on the track's lane. Choosing, for the track's lane, a parameter that a sub-lane
shows swaps the two.

While automation is shown, region bodies are darker and their name strips keep their color: the
name strip still selects, moves, trims and loops the region, and the rest of the lane edits
automation.

## Look

| Parameter | Curve |
| --- | --- |
| Volume | #FFF05B yellow |
| Pan | #66D468 green |
| Mute | #55EDDE turquoise |
| Sends | #FFA65B orange (Levels Pro's own: the guide doesn't say) |
| Plug-ins | #78BBFF light blue |
| Mode Off, or the track muted | #8E8E8E gray |

- **Curve**: 1.5 pt. Before the first point it holds the first point's value; after the last point
  it goes on to the right edge, thinner (1 pt) and dimmer. Stepped parameters (mute, switches,
  stepped plug-in parameters) hold each value until the next point.
- **Fill**: under the curve, the curve's color at about 11% alpha. Pan fills from the center.
- **Points**: 2.3 pt dots of the curve's color with a dark ring. Selected points are white and a
  little larger, and the segments between selected points are white.
- **Values**: next to each point where the value changes, in bold 9.5 pt of the curve's color. Above
  peaks, below dips, and skipped where labels would overlap.
- **Lane without points**: a gray #5A5A5A line where the control is, with its value at the left.
- **Other parameters**: on the track's lane, faint lines (25% alpha) of the parameters with
  automation that no lane shows.
- **Hover**: a line down the lane through the point under the pointer.
- **Help tag** while dragging a point or a segment, below the lane: a dark #121212 box with
  **Position** (bar beat division tick, in gold #C9B27A) and the parameter's value. While bending,
  the curve amount is shown instead.

### Mode colors

| Mode | Popup |
| --- | --- |
| Off | gray text on #2D2D2D |
| Read, no automation on the track | green text #66FF80 on #2D2D2D |
| Read, with automation | white on #007B27 green |
| Touch | white on #9E7F00 mustard |
| Latch | white on #C06100 orange |
| Write | white on #7B3FB0 purple |

The Mixer and the Inspector show the mode in each channel strip, below the Output slot, in the
same colors. Its row is labeled "Automation" in the Mixer's label column.

## Editing with the pointer

| Gesture | Result |
| --- | --- |
| Click a lane without points | A point there, and one at the project's start with the same value |
| Click the line | A point on the line |
| Double-click an empty spot | A point there |
| Double-click a point | Deletes it |
| Click a point | Selects it; Shift-click adds or removes it |
| Drag a point | Moves the selected points, in time and value (Control: finer). They don't pass the points that stay |
| Drag the line | Moves the segment up or down (Control: finer) |
| Control-Shift-drag the line | Bends the segment into a curve (not on stepped parameters) |
| Drag an empty spot | Selects the points in that range (Shift adds them) |
| ⌫ or Delete | Deletes the selected points (before the selected regions) |

Tools (see tracks-area.md): the **Pencil** draws points, the **Eraser** deletes them, **Automation
Select** (U) selects without adding points, **Automation Curve** (W) bends a segment, and ⌥-click
with it makes the segment a **step** (the value holds, then jumps; ⌃⌥⇧-click with the Pointer).
Steps are saved as a 4th element of the point.

Editing points on a track that's Off turns it to Read, as in Logic.

With Snap Automation on (Settings › Automation), points added and dragged snap to its grid, plus its
offset; Control moves them freely. When dragging, the grabbed point snaps and the others keep their
distance to it.

## Modes

| Mode | Playing |
| --- | --- |
| Off | The automation is ignored: the controls are as they are set |
| Read | The automation moves the controls. Moving one does nothing: it jumps back |
| Touch | Moving a control records it while it's held. When it's let go, it goes back to the automation that was there over the Ramp Time (200 ms unless set otherwise) |
| Latch | Like Touch, but when it's let go its last value goes on being recorded until playback stops |
| Write | From the start of playback, every parameter with automation is recorded with its control's value (moving it records the moves) until playback stops. Then the track turns to Touch (or to what Write Mode Changes To says) |

- While stopped, modes don't record anything. A control moved while stopped keeps the value it was
  given until playback starts or the playhead moves, and then follows its automation again.
- What's being recorded is drawn live on the lane and shows on the track's lane. It replaces the
  points it passes over. Fewer points are kept: those on the line between their neighbors are
  dropped. Each recorded pass is one undo step.
- With the cycle on, recording goes on after each jump back. What was recorded up to the cycle's
  end is kept, and a held or latched control keeps recording from the cycle's start.
- Moving the playhead while playing ends what was being recorded there, and Write starts again from
  the new position.
- A track turned to Write while playing starts writing right away.

Controls that record: the track header's volume and pan, the channel strip's fader, pan, mute and
send knobs (in the Mixer and the Inspector), the plug-in windows' parameters, and the controls in
plug-ins' own interfaces (CLAP gestures: begin is a touch, end lets go). Settings › Automation ›
Write Automation For can leave kinds of parameters out (Write doesn't write over them either).

**Mix › Autoselect Automation Parameter in Read Mode**: on a track in Read, clicking or touching a
control (fader, knob, a plug-in's parameter) shows its automation on the track's lane.

## Automation settings

**Levels Pro › Settings › Automation** (also **Mix › Automation Settings…**), like Logic's pane, saved
with the other settings:

```
[ Move Track Automation with Regions: [Ask                  ⌃⌄] ]
[                                     [x] Include trails, if possible ]
[                     Snap Automation: [ ] Active  [Automatic ⌃⌄] ]
[                         Snap Offset: [⌄   0   ⌃] Ticks ]
[                           Ramp Time: [⌄  200  ⌃] ms ]
[               Write Mode Changes To: [Touch                ⌃⌄] ]
[                Write Automation For: [x] Volume [x] Send ]
[                                      [x] Pan    [x] Plug-in ]
[                                      [x] Mute ]
```

| Setting | Effect |
| --- | --- |
| Move Track Automation with Regions | Never, Always, or Ask (a dialog: Don't Move / Move; Copy when Option-dragging copies). The points under the regions moved go with them, part of the same undo step |
| Include trails, if possible | Also the points after each region, up to the next region on its track (or to the last point) |
| Snap Automation › Active, grid | Points added and moved snap to the zoom's grid (Automatic), a bar, or a note value from 1/2 to 1/64, straight or triplet |
| Snap Offset | Ticks (960 to a quarter note, -960 to 960) added to the snapped positions |
| Ramp Time | 0 to 2000 ms (10 per click of the arrows, 100 with Shift; double-click: 200): Touch going back, and the automation where moved regions land coming back after them |
| Write Mode Changes To | Read, Touch or Latch |
| Write Automation For | Volume, Pan, Mute, Send, Plug-in |

Moving automation with a region: the points from the region's start to its end (and its trails)
move by as much as the region, onto the same parameter of the track it lands on (volume, pan and
mute go to any track; a send's or plug-in's only within its own track). Where they land, the value
there before holds up to them, they replace what they cover, and that comes back over the Ramp
Time. Where they were, the value the lane had at the region's start holds across the place left.

Not here: Logic's Region Automation and Pencil Tool settings (Levels Pro has neither), and
Automation Quick Access (a hardware controller learned for the active parameter).

## Commands

| Command | Key | Menu |
| --- | --- | --- |
| Show/Hide Automation | A | View, Mix, track menu |
| Show Next Parameter with Automation (the selected track's lane) | ⌃Y | Mix |
| Automation Display Off (the selected track's lane) | ⌃⇧Y | Mix |
| Toggle Automation Lanes / Show Automation Lanes with Data (the selected track) | | Mix |
| Autoselect Automation Parameter in Read Mode | | Mix |
| Automation Settings… | | Mix |
| Automation Mode › Off, Read, Touch, Latch, Write (the selected track) | | Mix |
| Set All Tracks to › Off, Read, Touch, Latch | | Mix |
| Delete Visible Automation on Selected Track | ⌃⌥⌫ | Mix |
| Delete All Automation on Selected Track | ⌃⌥⇧⌫ | Mix |

Logic uses ⌃⌫ and ⌃⇧⌫ for the last two. Levels Pro's ⌃ already is the Control key, so its
Option is used instead.
