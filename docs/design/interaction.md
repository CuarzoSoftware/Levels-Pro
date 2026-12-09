# Interaction

Logic's conventions, with ⌘ meaning **Ctrl** (Cuarzo's primary shortcut modifier) and ⌥ **Alt**.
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
| Tracks area | Two finger scroll | Scrolls, with inertia |
| Tracks area | Pinch, or Ctrl + scroll | Zooms the timeline around the pointer |
| Window | Drop audio files | Imports them where they're dropped (below the last track: new tracks) |
| Window | Drop MIDI files | Imports them as new instrument tracks, where they're dropped |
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
| ⌘, | Settings (Audio, Recording) |
| X | Show or hide the Mixer |
| E | Show or hide the Piano Roll (in the Mixer's place) |
| ⌘K | Show or hide Musical Typing |
| Y | Show or hide the Library |
| I | Show or hide the Inspector |
| ? | Show or hide Quick Help |
| ⌥⌘T | Show or hide the Toolbar |
| V | Show the selected track's plug-in windows, or hide all of them |
| M / S | Mute / solo the selected track |
| ↑ / ↓ | Select the previous / next track |
| ⇧Return | Rename the selected track |
| ⌥⌘N | New track (the Create New Track dialog) |
| ⌥⌘A / ⌥⌘S | New audio track / new software instrument track |
| ⌘⌫ | Delete the selected track |
| ⌫ or Delete | Delete the selected automation points, or else the selected regions |
| A | Show or hide automation |
| ⌘Y | Show the selected track's next parameter with automation |
| ⇧⌘Y | Automation display off (the selected track's lane), or on again |
| ⌥⌘⌫ / ⇧⌥⌘⌫ | Delete the selected track's visible automation / all its automation |
| ⌘T | Split at the playhead (the selected regions, or those of the selected track) |
| ⌘R | Repeat the selected regions |
| L | Loop the selected regions (again: stop looping them) |
| ⌘U | Set the cycle to the selected regions and turn it on |
| ⌘X ⌘C ⌘V | Cut, copy, paste at the playhead on the selected track |
| ⌘A | Select all regions (the notes, when the Piano Roll has the focus) |
| Q | Quantize the Piano Roll's selected notes |
| ⌥↑ / ⌥↓, ⇧⌥↑ / ⇧⌥↓ | Transpose the selected notes a semitone, an octave |
| ⌘Z / ⇧⌘Z | Undo / redo |
| ⌘← / ⌘→ | Zoom out / in |
| ⌘G | Snap on and off |
| ⌘N ⌘O ⌘S ⇧⌘S | New, open, save, save as |
| ⇧⌘I | Import audio files (MIDI files among them become instrument tracks) |
| ⌘B | Bounce the project (or the cycle range, if it's on) to a WAVE file |
| ⌘W | Close |

Keys without ⌘ do nothing while a text field is being edited.

## Dialogs

- Files are chosen with the desktop's file chooser (XDG portal), opened as a child of the main
  window: the window is exported (xdg-foreign v2) and its handle is the request's parent window.
- Closing, New and Open with unsaved changes ask first: **Save**, **Don't Save**, **Cancel**.
- Slow work (decoding, bouncing) runs in the background and is named in the title bar.
