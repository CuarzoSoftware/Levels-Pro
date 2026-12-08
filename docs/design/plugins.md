# Plug-ins

Code: `src/Plugins/ClapHost.cpp` (the host), `src/UI/MixerView.cpp` (`InsertSlots`),
`src/UI/PluginWindows.cpp` (the picker and the plug-in window).

![Plug-ins](plugins.png)

Levels Pro loads **CLAP** audio effects as inserts on a channel: any track, or the output (Stereo
Out), and CLAP **instruments** on software instrument tracks (their Input slot, see
[midi.md](midi.md)), with the same parameter window. Note effects aren't listed yet. LV2 and VST3
are for later.

## Why the plug-ins' own interfaces aren't shown

On Linux a plug-in draws its interface in an X11 window the host gives it. Marco is a Wayland
toolkit and Cuarzo's compositor has no XWayland, so there's no such window to give. Instead Levels
Pro draws every plug-in's parameters itself, which works for all of them, like Logic's *Controls*
view. What's lost is what only a custom interface has: curves, spectrums, presets browsers.

## Audio FX slots

At the top of every channel strip, as in Logic's mixer:

- A button per plug-in, in the order the audio goes through them, before the fader: blue
  (`#3A6FB5`) when active, gray (`#646464`) when bypassed, dull red (`#7A4038`) when the plug-in
  of a project couldn't be loaded.
- Below them an empty slot (`#454545`). Every strip shows the same number of rows (one more than
  the channel with the most plug-ins, at least two), so the strips line up.

| Gesture | Result |
| --- | --- |
| Click on the empty slot | Opens the plug-in picker |
| Click on a plug-in | Opens its window |
| Right click on a plug-in | Menu: Open, Bypass, Remove Plug-in |
| V | Shows the selected track's plug-in windows, or hides all of them |

Adding and removing a plug-in are undo steps; undoing a removal brings the plug-in back with its
settings. Bypass is like the mixer's controls: saved, not an undo step.

## The picker

A small window: a search field over the list of effects installed, name on the left and vendor on
the right. Typing filters by either. Enter picks the first one listed, Escape closes it.

The picker and the plug-in windows are children of the main window (`xdg_toplevel.set_parent`):
the compositor keeps them over it.

Plug-ins are looked for when the app starts, in `$CLAP_PATH`, `~/.clap`, `/usr/lib64/clap`,
`/usr/lib/clap` and their `/usr/local` twins.

## The plug-in window

Titled `<plug-in> - <track>`. A bar with **Bypass** (yellow while bypassed) and the number of
parameters, then one row per parameter:

```
 Dry Level        ━━━━━━━━━━●────────────           80.0 %
 name             slider                            value, as the plug-in words it
```

- Drag the slider; a double click or ⌥-click returns to the default.
- Parameters with steps snap to them; on/off ones switch with a click.
- Read-only parameters (meters) have no handle.
- Groups of parameters (CLAP's *module*) get a title.
- The values are read back a few times a second, so what the plug-in changes by itself shows.
- The window is as tall as its parameters up to a point; past it the rows scroll.

## Limits, for now

- No latency compensation: a plug-in that delays the audio (look-ahead limiters, linear phase
  EQs) leaves its track late by that much.
- Tails ring out while stopped, but a bounce ends where the project (or the cycle) does.
- Plug-in parameters can't be automated, and moving them isn't an undo step.
- The plug-in gets no tempo or position (tempo-synced delays run at their default tempo).
