# Mixer

Code: `src/UI/MixerView.cpp`. Opened below the Tracks area with the control bar's button or X; the
splitter between both resizes it.

One **channel strip** per track, in track order, then one per **aux**, 70 pt wide, and the
output's strip (**Stereo Out**) pinned at the right. Strips scroll horizontally when they don't fit. Clicking a strip
selects its track (lighter, like its header).

```
┌────────┐
│○○ In1-2│   input slot: format button (○ mono, ○○ stereo) │ input
│[Reverb]│   Audio FX slots (see plugins.md)
│[      ]│
│[Bus 2]◔│   sends: a button per bus │ level knob outside it ("Sends ○" when none)
│[      ]│
│ Bus 1  │   output slot
│  icon  │   the track's icon
│  (pan) │   pan knob, 34 pt (Stereo Out has none)
│ 0.0│-6.1│   gain box │ peak box
│ ─  0 ▕▏│
│ ▓  6 ▕▏│   fader │ dB scale │ stereo meter
│ ▓ 12 ▕▏│
│ ─ 18 ▕▏│
│   …  ▕▏│
│ [M][S] │   mute, solo (Stereo Out: mute only)
│ Audio 1│   name on the track's color
└────────┘
```

## Label column

At the left of the strips, like Logic's, a column names each row, right aligned beside it: Input,
Audio FX, Sends, Output, Group, Automation, Pan, dB. Beside the faders it has their scale: 6, 3, 0, 3, 6, 10, 15, 20,
30, 40, ∞ (dB above and below 0, without signs), a brighter tick at 0. It doesn't scroll with the
strips. It reads where the rows are from Stereo Out's strip, so it follows the rows as they grow.

## Buttons and slots

Buttons, I/O slots, plug-in slots and sends are raised plates: one light gray image (a gradient,
lighter at the top, a light top edge and a soft shadow below), drawn as a nine-patch and multiplied
by each control's color (Theme::DrawPlate), so every color gets the same shading. The color given
is what the plate averages. Empty slots are flat and darker.

## Input and output (routing)

Like Logic's I/O slots. A click on one opens a menu of choices (flat: Marco's menus have no
submenus), the current one checked.

- **Format button** (the input slot's left part): one circle is mono, two are stereo; a click
  switches it. A mono channel sums both sides of what it plays into one, and its pan places it
  (−3 dB centre law); a stereo one keeps both and its pan is a balance. An empty track takes the
  format of the first file put on it. Projects from before formats: stereo if any region is.
- **Input**: No Input, the interface's inputs (`Input 1`, `Input 2`… mono; `Input 1-2`… stereo),
  or a bus. On audio tracks it's what they'd record: kept, not used until recording exists. On
  auxes it's what they play.
- **Output**: No Output, Stereo Out, the interface's output pairs (`Output 1-2`, `Output 3-4`…:
  straight to them, without Stereo Out's inserts and fader), or a bus (`Bus 1 → Aux 1` when an aux
  plays it). An aux can't pick the bus it plays.
- **Auxes**: choosing a bus no aux plays yet makes one (like Logic): stereo, playing that bus, to
  Stereo Out, named Aux 1, Aux 2… after the tracks' strips. It's a channel like any other
  (inserts, pan, fader, mute, solo, its own output), selected by clicking it (the Inspector then
  shows it), deleted with Delete Track (what goes to its bus stays there). Auxes aren't in the
  Tracks area.
- **Buses**: 32. The menus list those used and some free ones after them (at least 8).
- **Solo** follows the routing: a soloed track keeps playing the auxes it reaches; a soloed aux
  keeps playing what feeds it.
- The interface's channels are those of PipeWire's default output and input devices, asked when
  Levels Pro starts. Stereo Out always plays through outputs 1-2.

Narrow strips shorten the names: `In 1-2`, `Out 3-4`.

## Sends

Like Logic's: below the Audio FX slots, a row per send and an empty one to add another (every
strip shows as many rows as the channel with most sends, plus one; Stereo Out has none). Each send
is a button with its bus and, outside it at its right, its level knob.

- **No sends**: an empty slot, with an empty circle of the same color where the knob goes (no
  knob). In the Inspector it reads `Sends` (dark text); in the Mixer the label column names the row.
  A click lists the buses.
- **The empty row**: a click lists the buses; choosing one adds a send to it at 0 dB. A bus no aux
  plays yet gets one, as with outputs.
- **A send's button**: blue while it sends, gray while bypassed: a click toggles that. With the
  pointer over it, a down arrow shows at its right: a click on the arrow (or a right click on the
  button) opens its menu.
- **The knob**: like Logic's, a wide dark band with the level on it as a green arc (the fader's
  law, −∞ to +6 dB; 0 dB at three quarters), around a light gray disc; no pointer line. Gray arc
  while bypassed. Pressing it shows the aux the send feeds in the Inspector, at the right of the
  track, instead of where the track's output goes (selecting another channel puts the output
  back). Drag it up or down (Shift: finer); while dragging, the button shows the level.
  Double-click or Option-click: 0 dB. Levels aren't undo steps, like faders.
- **Its menu** (the button's arrow, or a right click): No Send (removes it), Pre Fader / Post Fader /
  Post Pan, Bypass, and the buses to move it to.
  - **Pre Fader**: after the inserts, before the fader: heard even with the fader down.
  - **Post Fader**: after the fader, before the pan.
  - **Post Pan** (the default): what the channel outputs, fader and pan included.
- A muted (or solo-silenced) channel sends nothing. Sends count for solo like outputs do: a soloed
  aux keeps what sends to it.
- The Mixer grows to show its strips whole when channels get more insert or send rows (the faders
  keep their size); the splitter can't make it shorter than that.

Menus of the I/O and send slots open below them; the strip's own right-click menu at the pointer.
Presses reach a node's parents too: the strip opens its track menu only when the press wasn't on a
slot or the name. They open on the next tick: Marco's window closes its popups on a press, and the press
that asks for a menu reaches the window after the view that handled it.

## Groups (Logic's)

Below the output slot, the **Group** slot: the groups the channel is in. Its menu: No Group, each
group (Shift: in several), "Group N: (new)", Open Group Settings, Groups Active. Changing a channel
changes the others of its groups as their settings say (Group Settings, in the Inspector): volume
and pan by as much (each keeps its difference), mute, solo, record, automation mode, send levels
(the same send, by its place), and Editing: selecting a region selects the others' regions in the
same range. **G** (the Group Clutch) turns the links off while it's on; **⇧G** turns all groups on
or off. Groups are saved with the project.

## Track stacks

A summing stack's main track is an aux among the tracks' strips (its input is the stack's bus); a
folder stack's has only its fader, pan, Group slot, M and S: a VCA over its subtracks. Both have
the stack icon.

## Controls

- **Pan knob**: like the header's, bigger. Mono sources are panned with a −3 dB center law; stereo
  ones are balanced (the far side is attenuated, the near one kept).
- **Gain box**: the fader's value in dB (`0.0`, `-12.5`, `-∞`). **Peak box**: the highest peak
  since it was last clicked, green, red once it went over 0 dBFS. A click clears it.
- **Fader**: an 18×37 pt cap of light gray with a dark center line, on a thin groove. From −∞ to
  +6 dB, with Logic's kind of law: fine around 0 dB, coarse at the bottom. Shift drags finer; a
  double click or Alt-click returns to 0 dB. Faders and meters are always 180 pt tall, in the
  Mixer and the Inspector: a taller strip leaves the room empty above its controls, as Logic's do.
  That's why the Mixer can't be shorter than 430 pt.
- **Scale**: 0, 6, 12, 18, 24, 30, 35, 40, 45, 50, 60 (dB below full scale), 7.5 pt.
- **Meter**: two bars (left, right), post fader. Green up to −6 dB, yellow above. A peak-hold line
  stays for a moment. Levels fall at a steady rate, so short peaks can be seen.
- **M / S**: as on the headers.
- **Name label**: the full width of the strip, in the track's region color; Stereo Out's is
  magenta (`#A41A87`). A double click edits the name in place (Return applies it, Escape cancels,
  clicking elsewhere applies it), in the Mixer and the Inspector, for tracks and auxes. The track
  headers rename the same way.

Everything is the same data as the track header: moving a fader moves the header's slider.
Mixer moves are not undo steps (as in Logic), but they are saved with the project.
