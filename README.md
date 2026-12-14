<img src="design/logo/icon.png" width="128" alt="Levels Pro">

# Levels Pro

A digital audio workstation for the Cuarzo desktop, built with Marco and Kay, following the visual
design of Logic Pro.

![Levels Pro](docs/design/levels-pro.png)

For now it does the basics:

- Projects: new, open, save, as a folder like Logic's (`Song/Song.levels`, `Audio Files/`,
  `Bounces/`), with the audio they use copied in.
- Audio tracks with volume, pan, mute and solo.
- Regions: import (WAVE and AIFF natively, anything else through ffmpeg), move, trim, split, copy,
  repeat, with snapping to the grid and undo.
- A Tracks area and a Mixer, with sends and auxes.
- CLAP audio effects as inserts on tracks, auxes and the output, with their parameters drawn by the
  app (or their own interface, with AudioBox's kay-ui), and plug-in delay compensation: plug-ins
  with latency (linear phase EQs, lookahead limiters) stay in time with everything else, through
  sends and auxes too, while playing and in bounces.
- Software instrument tracks played by built-in sounds (a synth and a drum kit, with a Library of
  patches) or CLAP instruments; MIDI regions edited in a Piano Roll; Musical Typing; MIDI keyboards
  (every MIDI input, with the sustain pedal; Settings › MIDI); Standard MIDI File import.
- Audio recording, Logic style: Settings › Audio (input and output devices, I/O buffer size,
  latency, recording delay, software monitoring), Record Enable and Input Monitoring, a count-in
  and a metronome, takes saved as WAVE or AIFF in the project's Audio Files folder. MIDI recording on
  software instrument tracks, which have R and I too.
- Track automation, Logic style (A shows it): volume, pan, mute, sends and plug-in parameters drawn
  as curves on the tracks' lanes and sub-lanes, or recorded by moving the controls while playing,
  with the Off, Read, Touch, Latch and Write modes, and Logic's Automation settings (automation that
  moves with regions, snap, ramp time).
- Flex Time and Flex Pitch, Logic style (⌃F shows them): transient detection, flex markers dragged
  on the waveforms (or with the Flex tool), Slicing, Rhythmic, Monophonic, Polyphonic, Speed and
  Tempophone, audio quantized like MIDI, each note's pitch, drift, vibrato, gain and formants, Pitch
  Correction to a scale, and Create MIDI Track from Flex Pitch Data. Varispeed on the control bar.
- Cycle playback, and bouncing to a WAVE file.

## Build

CLAP's headers are included (`third_party/clap`, MIT). Needs the Cuarzo framework (cz-core, cz-skia, cz-ream, cz-kay, cz-marco, cz-heaven) and PipeWire.

```sh
meson setup build
meson compile -C build
./build/levels-tests          # headless checks of the engine and the project
./build/cz-levels-pro [project.levels | audio or MIDI files…]
```

## License

Levels Pro is licensed under the GNU Lesser General Public License 2.1 (see `LICENSE`). CLAP's
headers in `third_party/clap` are MIT licensed (see `third_party/clap/LICENSE`), and AudioBox's
kay-ui extension in `third_party/audiobox` is LGPL 2.1 (see `third_party/audiobox/LICENSE`).

## Documentation

- [Design](docs/design/README.md): layout, colors, every view, key commands.
- [Architecture](docs/architecture.md): code layout, the audio engine, the project file.
- [To do](docs/TODO.md): what's still missing compared with Logic Pro.
