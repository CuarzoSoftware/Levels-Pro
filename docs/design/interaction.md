# Interaction

Logic's conventions, with ⌃ meaning **Ctrl** (Cuarzo's primary shortcut modifier) and ⌥ **Alt**.
Every command is in the global menu bar too (File, Edit, Track, Navigate, Record, View).
File > Open Recent lists the last 10 projects opened or saved (most recent first, files that no
longer exist left out, the folder added to names listed twice) and ends with Clear Menu. The list
is kept in `~/.local/state/levels-pro/recent.json` and read each time the menu opens, so all
instances share it.

## Pointer

| Where | Gesture | Result |
| --- | --- | --- |
| Region | Click | Selects it (and its track). Shift-click adds or removes |
| Region | Drag | Moves the selected regions, to other tracks too |
| Region | ⌥-drag | Copies them |
| Region edges | Drag | Trims the start or the end (an audio region never past the audio it has; a MIDI region freely) |
| MIDI region | Double click | Opens it in the Piano Roll |
| Instrument track's lane | Double click on empty space | Creates a one bar MIDI region |
| Region, right edge of its name strip | Drag | Loops it up to where it's dragged (the Loop pointer shows) |
| Region, workspace, header | Right click | Context menu |
| Popup, slot or button with a menu | Click while its menu is shown | Closes the menu (it doesn't open again) |
| Workspace | Click on empty space | Deselects; selects that lane's track |
| Ruler, lower half | Click or drag | Moves the playhead |
| Ruler, upper half | Click | Cycle on and off |
| Ruler, upper half | Drag | Sets the cycle range; drag its ends to adjust it |
| Any drag on the timeline | Hold Ctrl | No snapping |
| Fader, slider, knob | Drag; Shift for fine | Changes the value |
| Fader, slider, knob | Double click or ⌥-click | Default value (0 dB, center) |
| Track name | Double click | Rename |
| Track header, bottom edge | Drag (Shift: all tracks) | Resizes the track |
| Track header, Mixer strip | Shift-click | Selects the range from the selected track to this one |
| Track header, Mixer strip | ⌃-click | Adds this track to the selection, or takes it out |
| A control of one of several selected tracks (header, strip, M/S keys) | Mute, solo, arm, input monitoring, automation mode, volume, pan | Changes all the selected tracks like Logic: buttons to the same state; volume by the same dB (the same ratio of level: -6 dB halves each one's), pan by as much |
| Header of one of several selected tracks | Drag up or down | Moves them all there, in their order (a badge says how many). Between a stack's subtracks they join it; outside it they leave it. A click without dragging selects only that track |
| Main track's disclosure arrow | Click (⌥: all stacks) | Shows or hides the stack's subtracks |
| Region, with the Fade tool | Drag over its start or end, or over two regions | Fade in, fade out, crossfade |
| Timeline | Hold ⌃ | The Control-click tool |
| A button with a key (transport, panels, M/S, toolbar, tools…) | Rest the pointer a second | A pale yellow tooltip (Logic's help tag) with its name and key; a move, a click or a key hides it |
| Tracks area | Two finger scroll | Scrolls, with inertia |
| Tracks area | Pinch, or Ctrl + scroll | Zooms the timeline around the pointer |
| Window | Drop audio files | Imports them where they're dropped: one after another on an audio track, else a new track each below the last one. While they're dragged, outlines of the regions to come show where they'd land, as long as each file is (no waveform yet) |
| Window | Drop MIDI files | Imports them as new instrument tracks below the last one, where they're dropped (outlined while dragged too) |
| Track header (name, icon or an empty spot) | Drag up or down | Moves the track there (a copy follows the pointer, a white line shows where it goes; near the top or bottom the list scrolls) |
| Mixer channel strip (name, icon or an empty spot) | Drag sideways | Moves the channel there, among the tracks' (or the auxes') |
| Channel strip, empty send slot | Click, choose a bus | Adds a send; the Inspector shows the aux it feeds at the right of the track right away |
| Window | Drop a `.levels` file | Opens it |

Moves, trims and the playhead **snap** to the grid shown at the current zoom (bars, beats or
divisions) while Snap is on.

## Keys

| Key | Command |
| --- | --- |
| Space | Play or stop |
| Return | Go to the beginning |
| , and . | Rewind / forward one bar |
| C | Cycle on and off |
| R | Record (Stop or Space ends it) |
| K / ⇧K | Metronome / count-in on and off |
| ⌃, | Settings (General, Audio, Recording, MIDI, Automation) |
| X | Show or hide the Mixer |
| E | Show or hide the Piano Roll (in the Mixer's place) |
| ⌃K | Show or hide Musical Typing |
| Y | Show or hide the Library |
| I | Show or hide the Inspector |
| ? | Show or hide Quick Help |
| ⌃⌥T | Show or hide the Toolbar |
| V | Show the selected track's plug-in windows, or hide all of them |
| M / S | Mute / solo the selected track |
| ↑ / ↓ | Select the previous / next track |
| ⇧Return | Rename the selected track |
| ⌃⌥N | New track (the Create New Track dialog) |
| ⌃⌥A / ⌃⌥S | New audio track / new software instrument track |
| ⌃⌫ | Delete the selected track |
| ⌃D | New track with the selected one's settings (instrument, plug-ins, sends, mixer), below it |
| ⌃⌥⇧D | Duplicate the selected track with its regions and automation |
| ⌫ or Delete | Delete the selected automation points, or else the marquee's range, or else the selected regions |
| T | Tool menu (then a tool's letter: P E I J S M Y A U W R, ⇧T) |
| ⌃J | Join the selected regions |
| ⌃M | Mute or unmute the selected regions |
| ⌃⇧D | Create Track Stack (Folder or Summing) of the selected tracks |
| ⌃⇧H / ⌃⇧G | Create a folder stack / a summing stack directly |
| G | Group Clutch on and off (groups don't link anything while it's on) |
| ⇧G | Groups active on and off |
| A | Show or hide automation |
| ⌃Y | Show the selected track's next parameter with automation |
| ⌃⇧Y | Automation display off (the selected track's lane), or on again |
| ⌃⌥⌫ / ⌃⌥⇧⌫ | Delete the selected track's visible automation / all its automation |
| ⌃T | Split at the playhead (the selected regions, or those of the selected track); with a marquee, at its edges |
| ⌃R | Repeat the selected regions |
| L | Loop the selected regions (again: stop looping them) |
| ⌃U | Set the cycle to the selected regions and turn it on |
| ⌃X ⌃C ⌃V | Cut, copy, paste at the playhead on the selected track |
| ⌃A | Select all regions (the notes, when the Piano Roll has the focus) |
| Q | Quantize the Piano Roll's selected notes |
| ⌥↑ / ⌥↓, ⌥⇧↑ / ⌥⇧↓ | Transpose the selected notes a semitone, an octave |
| ⌃Z / ⌃⇧Z | Undo / redo (the Edit menu names the step: "Undo Move Region") |
| ⌃⌥Z | Undo History: the steps, a click undoes or redoes up to one |
| ` | Catch on and off (of the Tracks area, or of the Piano Roll when it has the focus) |
| ⌃⌥P | Show or hide the Note Pad |
| 1 … 9 | Recall a screenset (a new number makes one from the window as it is) |
| ⌃← / ⌃→ | Zoom out / in |
| ⌃G | Snap on and off |
| ⌃N ⌃O ⌃S ⌃⇧S | New, open, save, save as |
| ⌃⇧I | Import audio files (MIDI files among them become instrument tracks) |
| ⌃B | Bounce the project (or the cycle range, if it's on) to a WAVE file |
| ⌃W | Close |

Keys without ⌃ do nothing while a text field is being edited.

## Undo History (⌃⌥Z)

Logic's Undo History window: the steps that can be undone, oldest first, after a first row for the
project as it was opened. Each has a name and the time it was done. The last step done is
highlighted; those below it were undone (gray) and Redo does them again. A click on a row undoes or
redoes every step up to it (the first row: all of them). **Delete Undo History** (its button, or
Edit › Delete Undo History) forgets them all.

Steps are named after what they changed, found by comparing the project before and after (Create
Track, Move Region, Split Region, Delete Notes, Move Automation, Tempo Change…), as Logic names
them. Like Logic's (without its *Include Mixer Undo Steps* setting), mixer moves aren't steps.

## Screensets (1 … 9)

Logic's screensets: layouts of the main window, saved with the project. The number keys recall
them; the menu bar's Screenset menu (its title is the number shown) lists 1 to 9 with their names,
and has Duplicate…, Rename…, Delete, Lock and Revert to Saved.

A screenset holds the panels shown (Library, Inspector, Quick Help, Toolbar, Note Pad), the pane
under the Tracks area (Mixer, Piano Roll or none) and its height, and the zoom. Changing any of
them changes the screenset shown, unless it's **locked** (a bullet before its name): then it comes
back as it was each time it's recalled. A number without a screenset makes one, as the window is.
While Musical Typing is shown, its keys 1 … 8 are its own (the pitch bend and modulation wheels).
**Revert to Saved** brings back the screenset as the project file has it.

## Dialogs

- Files are chosen with the desktop's file chooser (XDG portal), opened as a child of the main
  window: the window is exported (xdg-foreign v2) and its handle is the request's parent window.
- Closing, New and Open with unsaved changes ask first: **Save**, **Don't Save**, **Cancel**.
- Slow work (decoding, bouncing) runs in the background and is named in the title bar.
