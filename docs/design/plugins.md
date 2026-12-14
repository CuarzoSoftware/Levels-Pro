# Plug-ins

Code: `src/Plugins/ClapHost.cpp` (the host), `src/UI/MixerView.cpp` (`InsertSlots`),
`src/UI/PluginWindows.cpp` (the picker and the plug-in window).

![Plug-ins](plugins.png)

Levels Pro loads **CLAP** audio effects as inserts on a channel: any track, or the output (Stereo
Out), and CLAP **instruments** on software instrument tracks (their Input slot, see
[midi.md](midi.md)), with the same parameter window. Note effects aren't listed yet. LV2 and VST3
are for later.

## The plug-ins' own interfaces

On Linux a CLAP plug-in draws its interface (CLAP's `gui` extension) in an X11 window the host
gives it. Marco is a Wayland toolkit and Cuarzo's compositor has no XWayland, so there's no such
window to give: those interfaces aren't shown. Levels Pro draws their parameters itself instead,
which works for every plug-in, like Logic's *Controls* view.

Plug-ins made for Cuarzo can have an interface of their own anyway, made with Kay, through
[AudioBox](https://github.com/CuarzoSoftware/AudioBox)'s `kay-ui` CLAP extension
(`org.cuarzo.audiobox.kay-ui/1`, `third_party/audiobox/include/audiobox/kay-ui.h`): Levels Pro
gives the plug-in a node of the plug-in window and the plug-in fills it with its own nodes. They
run in Levels Pro's process, with its Kay and its event loop. The plug-in says which Kay it was
built with; one built with an incompatible Kay (another minor version while Kay is 0.x) gets the
parameters view instead.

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

Titled `<plug-in> - <track>`. A bar with **Bypass** (yellow while bypassed), Logic's settings
controls, the number of parameters and, for a plug-in with a Kay interface, **Controls** (Logic's
View menu, shortened).

```
 [Bypass] ‹ › [Warm Room          ⌄]               48 parameters [Controls]
```

The settings popup shows the setting loaded last ("Default" until one is). ‹ and › load the
previous and next saved setting. Its menu, like Logic's Settings menu:

- Next Setting, Previous Setting
- Copy Setting, Paste Setting (between windows of the same plug-in)
- Save Setting (over the loaded one), Save Setting As… (asks for a name), Delete Setting
- Save Setting as Default (new instances of the plug-in start with it), Recall Default Setting
- The saved settings, the loaded one checked

Settings are files in `~/.local/share/levels-pro/Plug-In Settings/<plug-in id>/` (see
[../architecture.md](../architecture.md#presets)). Software instruments' windows have them too,
for built-in instruments under `levels.synth` and `levels.drums`.
Under it the plug-in's interface, at the size it asks for (fixed unless it says it can be
resized), or, with Controls on or for every other plug-in, one row per parameter:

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
