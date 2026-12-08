<img src="design/logo/app.png" width="128" alt="Levels Pro">

# Levels Pro

A digital audio workstation for the Cuarzo desktop, built with Marco and Kay, following the visual
design of Logic Pro.

![Levels Pro](docs/design/levels-pro.png)

For now it does the basics:

- Projects: new, open, save (`.levels`).
- Audio tracks with volume, pan, mute and solo.
- Regions: import (WAVE and AIFF natively, anything else through ffmpeg), move, trim, split, copy,
  repeat, with snapping to the grid and undo.
- A Tracks area and a Mixer, with sends and auxes.
- CLAP audio effects as inserts on tracks and on the output, with their parameters drawn by the app.
- Software instrument tracks played by built-in sounds (a synth and a drum kit, with a Library of
  patches) or CLAP instruments; MIDI regions edited in a Piano Roll; Musical Typing; Standard MIDI
  File import.
- Cycle playback, and bouncing to a WAVE file.

## Build

CLAP's headers are included (`third_party/clap`, MIT). Needs the Cuarzo framework (cz-core, cz-skia, cz-ream, cz-kay, cz-marco, cz-heaven) and PipeWire.

```sh
meson setup build
meson compile -C build
./build/levels-tests          # headless checks of the engine and the project
./build/levels-pro [project.levels | audio or MIDI files…]
```

## Documentation

- [Design](docs/design/README.md): layout, colors, every view, key commands.
- [Architecture](docs/architecture.md): code layout, the audio engine, the project file.
