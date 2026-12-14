# What Levels Pro is still missing from Logic Pro

Checked against Apple's [Logic Pro User Guide](https://support.apple.com/guide/logicpro/welcome/mac)
(December 2026) and Levels Pro's code. Grouped like the guide's chapters; each heading links to
its chapter. Items are marked by how much they matter to a DAW:

- **P1**: a basic DAW workflow is missing without it.
- **P2**: expected by Logic users, but work can be done without it.
- **P3**: advanced or niche.

What Levels Pro already has is listed in the [README](../README.md) and the [design docs](design/README.md).
Apple-only features are at the end, as out of scope.

## Basics and windows ([guide](https://support.apple.com/guide/logicpro/what-is-logic-pro-for-mac-lgcpe9cc45dd/mac))

- [x] **P2** Right-click tool (a third tool, besides the Left-click and Control-click ones), and
      Settings › General › Right Mouse Button's other choices (Tool menu, Tool and Shortcut menu)
- [x] **P2** Automation Select tool (the Text, Scissors, Join, Solo, Mute, Zoom, Fade, Gain,
      Marquee, Pencil, Eraser, Automation Curve and Flex tools are there)
- [x] **P2** Catch: the view follows the playhead, with Catch buttons in the Tracks area and the
      Piano Roll (`), and Settings › General › Catch
- [x] **P2** Undo History window (⌃⌥Z), steps named by what they changed, Delete Undo History
- [x] **P2** Note Pads: project notes and track notes (⌃⌥P)
- [x] **P3** Screensets: saved window layouts, recalled with number keys (1 … 9), lock, rename,
      duplicate, delete, revert to saved
- [x] **P3** Link: the Piano Roll's Link button (Content Link, or off)
- [ ] **P3** What Logic's window basics have beyond that: right-click tools in the Piano Roll,
      ⌃-click in the Undo History (one step on its own), Include Mixer Undo Steps, screensets past
      9 and with the floating windows (plug-ins, Musical Typing) and the scroll positions, Same
      Level Link (Levels Pro has one editor)

## Project handling ([guide](https://support.apple.com/guide/logicpro/projects-overview-lgcpce072a17/mac))

- [ ] **P1** Autosave and backups (Logic keeps up to 10 per save, File › Revert to)
- [x] **P1** Project Settings window: sample rate, end, key signature, playback volume
- [ ] **P3** Project start before bar 1 (Logic's negative bars, for pickups), and Project End earlier than the last region
- [ ] **P2** Project alternatives: named snapshots sharing the same audio files
- [ ] **P2** Clean Up Project (delete unused audio files) and Consolidate (copy external files in)
- [ ] **P2** Import tracks, channel strips, regions and automation from another project
- [ ] **P2** LCD display modes: Beats & Project, Time (SMPTE), Custom; customizable control bar
- [ ] **P2** MIDI activity display and MIDI reset (panic) command
- [ ] **P2** Skip cycle (a cycle with its end before its start leaves out a passage)
- [ ] **P3** Chase events: notes and controllers already playing when starting in the middle of a region

## Tracks ([guide](https://support.apple.com/guide/logicpro/tracks-overview-lgcpd9638760/mac))

- [ ] **P1** Track Protect (lock) and Track On/Off (deactivate a track to save CPU)
- [ ] **P1** Hide tracks (H) and Show/Hide toggle (only stack subtracks hide now)
- [ ] **P1** Freeze tracks (Pre Fader / Source Only) to save CPU
- [ ] **P2** Bounce in place: a track, several tracks or regions, rendered to new audio regions
- [ ] **P2** Track alternatives: several playlists per track, sharing its channel strip
- [ ] **P2** Track icons chosen by the user
- [ ] **P2** Export tracks or regions as audio files; MIDI regions as MIDI files
- [ ] **P2** Track inspector parameters: MIDI channel, transpose, velocity, Q-Reference (Flex mode
      and its parameters are there)
- [ ] **P3** Replace or double drum sounds from an audio track's transients
- [ ] **P3** Selection-based processing: apply plug-ins to selected regions or a marquee selection
- [ ] **P3** Articulation sets (keyswitches) and the Articulation Set editor

## Recording ([guide](https://support.apple.com/guide/logicpro/overview-lgcp7f3af10b/mac))

- [x] **P1** Cycle recording into take folders
- [ ] **P1** Punch in and out: Autopunch with punch locators, and punching in on the fly
- [ ] **P1** Recording on several tracks at once
- [x] **P2** Take folders: Quick Swipe Comping, comps (create, rename, save), flatten, flatten and
      merge, export takes to new tracks, unpack to tracks
- [ ] **P3** Take folders, the rest: Quick Swipe Comping off (takes edited as regions, dragged
      between lanes), MIDI take folders, Unpack to Track Alternatives, Select Previous/Next Take or
      Comp key commands, Option-click preview of a take
- [x] **P1** Overlapping MIDI recordings: Merge (default), Create Tracks (and Mute), Replace
- [ ] **P2** Overlapping MIDI recordings: Create Take Folders, Merge only in Cycle Record
- [ ] **P2** Overlapping audio recordings: Create New Tracks (and Create New Tracks and Mute)
- [ ] **P2** MIDI recording modes: merge (overdub) into the region, new takes, Replace mode
- [x] **P2** Replace mode for audio recording (Settings › Recording › Overlapping Audio Recordings)
- [ ] **P2** Record Toggle, Record Repeat, Discard Recording and Return to Last Play Position
- [ ] **P2** Step input: Step Input Keyboard and step entry from a MIDI keyboard
- [ ] **P2** Note Repeat while playing a software instrument (rate, velocity, gate)
- [ ] **P2** Capture as Recording / Flashback Capture: keep the last MIDI (and audio) played
      without recording
- [x] **P2** Metronome settings: Simple Mode, click while recording or playing, only during the
      count-in, volume (the metronome button's ⌄ and Project Settings › Metronome)
- [ ] **P3** Metronome sound choice (Klopfgeist), accent levels, pre-roll as an alternative to the
      count-in
- [ ] **P2** Recording file settings: bit depth (16/24/32 float), CAF
- [ ] **P3** Spot erase (delete notes while recording)
- [ ] **P3** Low Latency Monitoring mode (bypasses plug-ins with latency while recording)

## Browser and sounds ([guide](https://support.apple.com/guide/logicpro/intro-to-the-browser-lgcp9d7845e1/mac))

- [ ] **P2** Loops and one-shots browser: preview in the project's tempo and key, drag into tracks
- [ ] **P2** Tags and search across patches, loops and plug-in presets
- [x] **P2** Save your own patches (a channel strip with its instrument and effects) to the Library
- [x] **P2** Drummer: drummers by genre, Drummer regions and the Drummer Editor, Drummer presets,
      multi-output kits in a summing stack
- [x] **P2** The plug-in window's Settings menu: save, load, copy and paste settings, a default
- [ ] **P3** More drummers and genres (Electronic, Hip Hop), percussionists, Drummer's follow
      (kick and snare following an audio or MIDI track)
- [ ] **P2** All Files browser (files on disk, previewed, dragged in) and Project Audio browser
      (every audio file of the project, used or not, with regions)
- [ ] **P3** Your own folders of sounds in the Browser

## Arranging ([guide](https://support.apple.com/guide/logicpro/arranging-overview-lgcpf7c0a8b1/mac))

- [ ] **P1** Drag modes: Overlap, No Overlap, X-Fade, Shuffle L/R (regions never overlap now,
      what a region covers is cut away)
- [ ] **P1** Normalize audio regions (region gain is there)
- [ ] **P2** Insert and cut time (add or remove a gap across all tracks)
- [ ] **P2** Time stretch regions to a length (Option-drag the end)
- [ ] **P2** Scrubbing with the playhead
- [ ] **P2** Speed Up / Slow Down fades (the other fade types and crossfades are there)
- [ ] **P2** Auto-crossfade on overlapping regions (a project setting)
- [ ] **P2** MIDI region aliases, and converting a looped region to real copies
- [ ] **P2** Demix MIDI regions by channel or by note pitch
- [ ] **P2** Region solo (not only the Solo tool's momentary solo)
- [ ] **P2** Folders: pack regions into a folder region, open and close it
- [ ] **P2** Groove templates from a region, used as quantize grids (the Groove track is there)
- [ ] **P2** Smart Quantize and the Q-Velocity and Q-Length quantize parameters (Q-Swing,
      Q-Strength, Q-Range and Q-Flam are there)
- [ ] **P2** Remove Silence (Strip Silence): split an audio region where it's quiet
- [ ] **P2** Region inspector for audio: Fine Tune, Transpose (Flex, Quantize, Q-Swing,
      Q-Strength, Q-Range, Pitch Correction, Scale Quantize, Tempo and Flex & Follow are there)
- [ ] **P2** Region inspector for MIDI: Clip Length, Pitch Source (Velocity, Delay, Transpose,
      Dynamics, Gate Time and Quantize are there)
- [ ] **P3** Convert audio regions to a sampler instrument
- [ ] **P3** Chord track and region chords (add, edit, transpose, analyze chords from audio or MIDI)
- [ ] **P3** Stem splitting: vocals, drums, bass, guitar, piano and other as separate regions

## Audio editing ([guide](https://support.apple.com/guide/logicpro/overview-lgcp650a7dcc/mac))

- [ ] **P1** Audio Track Editor (E on an audio track): the waveform large, with editing
- [ ] **P2** Both channels of stereo regions drawn separately (they're summed in one waveform now)
- [ ] **P2** Snap edits to zero crossings
- [ ] **P2** Audio File Editor (destructive): normalize, silence, fade, reverse, invert phase,
      remove DC offset, trim, with backups
- [ ] **P3** Open an audio file in an external editor

## MIDI editing ([Piano Roll](https://support.apple.com/guide/logicpro/overview-lgcpa9111b0d/mac), [advanced editors](https://support.apple.com/guide/logicpro/logic-pro-for-mac-advanced-editors-overview-lgcp2158ea5b/mac))

- [ ] **P1** MIDI controllers in regions: CC (modulation, sustain, expression…), pitch bend,
      aftertouch and program changes, recorded, played and edited (only notes are kept now)
- [ ] **P1** Piano Roll velocity and controller lanes under the notes
- [ ] **P2** Event List: every event of a region, filtered by type, editable in place
- [ ] **P2** Piano Roll: scale quantize, mute notes, note colors by region or MIDI channel, time
      stretch notes, split chords, Brush tool
- [ ] **P2** Piano Roll: Pencil, Eraser and Velocity tools of its own; Collapse mode (only used pitches)
- [ ] **P2** MIDI file export
- [ ] **P3** Step Editor: lanes of steps for notes and controllers
- [ ] **P3** MIDI Transform window: select and change events by conditions (presets like
      Humanize, Crescendo, Fixed Velocity)
- [ ] **P3** Score Editor: notation, part box, chord symbols, lyrics, score sets, printing, MusicXML

## Flex Time and Flex Pitch ([guide](https://support.apple.com/guide/logicpro/flex-time-and-pitch-overview-lgcp15968647/mac))

- [x] **P2** Flex tool (Logic's: drags a flex marker; needs Flex Time below)
- [x] **P2** Transient detection and flex markers on audio regions
- [x] **P2** Flex Time algorithms: Slicing, Rhythmic, Monophonic, Polyphonic, Speed, Tempophone
- [x] **P2** Quantize audio (Flex Time on, then Q)
- [x] **P3** Flex Pitch: per-note pitch, drift, vibrato, formant and gain; scale correction
- [x] **P3** Create MIDI from audio (Flex Pitch to MIDI)
- [x] **P3** Varispeed: the whole project faster or slower, with or without pitch
- [ ] **P2** Flex on take folders (their comps play as recorded for now)
- [ ] **P3** Flex Pitch editing in the Audio Track Editor (notes are edited in the Tracks area only),
      with note splitting and gluing, and notes moved in time by dragging them
- [ ] **P3** Flex markers snapped to another track's transients (⌃-drag), and markers made at
      a marquee selection's edges
- [ ] **P3** Varispeed and input monitoring (live input glitches while Varispeed is on), and
      Varispeed and MIDI changing software instruments' pitch apart from the audio

## Global tracks, tempo and markers ([guide](https://support.apple.com/guide/logicpro/global-changes-overview-lgcp4eac0ab9/mac))

- [x] **P1** Global tracks (⌥G, the button by the headers' +) with lanes shown one by one:
      Arrangement, Marker, Signature, Tempo
- [x] **P1** Tempo changes on a Tempo track (points dragged, added, deleted); everything keeps its
      bars, the metronome follows
- [ ] **P2** Tempo curves (ramps between points) and the Tempo List; a resizable Tempo track
- [x] **P1** Markers: Marker track, add, rename, color, move, go to the next or previous one
- [ ] **P2** Marker List, and markers from regions
- [x] **P1** Time signature changes on a Signature track
- [ ] **P2** Signature List, signature changes dragged in the track
- [x] **P2** Key signature changes
- [x] **P2** Arrangement track: sections (Intro, Verse, Chorus) moved or copied with their content,
      renamed, resized, deleted
- [ ] **P2** Tempo changes inside a looped region (loops repeat its first length), Flex & Follow and
      count-in use the tempo at the project's start
- [x] **P2** Smart Tempo Editor: beats and downbeats over the waveform, Set Downbeat, beats
      dragged to change the tempo, ×2 and ÷2, Reset, Apply to Project
- [ ] **P2** Variable tempos (a file's tempo map, each beat marker moved on its own in the Smart
      Tempo Editor), Adapt when recording without the metronome; Smart Tempo is there (detection,
      Keep, Adapt and Automatic, Flex & Follow, Apply Region Tempo to Project Tempo)
- [ ] **P2** Tap tempo and Tempo Operations (create a tempo curve, fit a region to a length)
- [ ] **P3** Beat mapping: align the bars to a free performance

## Mixer ([guide](https://support.apple.com/guide/logicpro/mixing-overview-lgcpbc219818/mac))

- [ ] **P1** Sidechain inputs for plug-ins (compressor keyed by the kick)
- [ ] **P1** Tempo and position sent to plug-ins (CLAP transport): tempo-synced delays and LFOs
      run at their default tempo now
- [ ] **P1** Channel strip settings: save and load a whole strip
- [ ] **P1** Plug-in presets: the plug-in's own presets (CLAP preset discovery), save your own,
      a preset menu in the plug-in window
- [ ] **P2** VCA channel strips (VCA groups; stacks already use a VCA internally)
- [ ] **P2** Multi-output instruments (an instrument's extra outputs to auxes)
- [ ] **P2** Plug-in Manager: categories, hide plug-ins, rescan
- [ ] **P2** Peak hold and clip indicators on the meters, reset by clicking
- [ ] **P2** I/O Labels: names for the inputs and outputs
- [ ] **P2** Mixer views: Single, Tracks, All, and filters by strip type
- [ ] **P2** Undo for Mixer and plug-in parameter changes
- [ ] **P2** Plug-in latency compensation modes (Audio and Instrument Tracks, or All)
- [ ] **P3** MIDI FX slots on instrument tracks: Arpeggiator, Chord Trigger, Transposer, Velocity
      Processor, Note Repeater, Randomizer, Scripter
- [ ] **P3** Other plug-in formats: LV2, VST3 (only CLAP now)
- [ ] **P3** External Instrument: an instrument track that drives MIDI hardware and returns its audio
- [ ] **P3** MIDI output to hardware and other apps; MPE
- [ ] **P3** Surround and Spatial Audio: surround formats, panners, Dolby Atmos (needs a lot)

## Automation ([guide](https://support.apple.com/guide/logicpro/automation-overview-lgcpb1a1ea03/mac))

- [ ] **P2** Trim and Relative automation modes (Off, Read, Touch, Latch and Write are there)
- [ ] **P2** Region automation (moving with its region), besides track automation
- [ ] **P2** Automation Event List
- [ ] **P2** Automation of plug-in bypass and of Mixer groups
- [ ] **P3** Automation from external controllers and control surfaces

## Smart Controls ([guide](https://support.apple.com/guide/logicpro/smart-controls-overview-lgcp7e59f24b/mac))

- [ ] **P2** Smart Controls pane: macro knobs mapped to one or several plug-in parameters, with
      ranges and scaling, layouts, automation
- [ ] **P3** The Smart Controls' Arpeggiator
- [ ] **P3** Learn mode: assign a hardware knob to a control

## Live Loops and Step Sequencer ([Live Loops](https://support.apple.com/guide/logicpro/live-loops-overview-lgcpf46ffc88/mac), [Step Sequencer](https://support.apple.com/guide/logicpro/step-sequencer-overview-lgcp39acefc9/mac))

- [ ] **P3** Live Loops grid: cells and scenes launched in time, recording into cells, the
      performance recorded to the Tracks area
- [ ] **P3** Step Sequencer pattern regions: rows of steps with velocity, gate, chance, note
      repeat, step rate and automation, randomize, a drum machine instrument

## Session Players ([guide](https://support.apple.com/guide/logicpro/session-players-overview-lgcpbf624405/mac))

- [ ] **P3** Generated drum, bass and keyboard parts following a style and the chords, with
      complexity and intensity controls (this needs a large library of patterns and samples)

## Sharing and exporting ([guide](https://support.apple.com/guide/logicpro/sharing-overview-lgcp5a70f0fc/mac))

- [ ] **P1** Bounce options: range, file formats (WAVE, AIFF, FLAC, MP3, Ogg), bit depth, sample
      rate, dithering, normalize, real-time or offline, plug-in tails (a bounce ends where the
      project or cycle does now)
- [ ] **P2** Export all tracks as audio files (stems)
- [ ] **P2** Export MIDI regions and the project as a MIDI file
- [ ] **P3** AAF and Final Cut Pro XML import and export; MusicXML export

## Video and sync ([guide](https://support.apple.com/guide/logicpro/video-and-synchronization-overview-lgcp215935ca/mac))

- [ ] **P3** Movie track and Movie window, scene markers, the movie's audio
- [ ] **P3** Synchronization: MIDI clock and MTC in and out, MMC, Ableton Link

## Settings and key commands ([guide](https://support.apple.com/guide/logicpro/logic-pro-settings-overview-lgcp53689108/mac))

- [ ] **P1** Key Commands window: see, search and reassign every command
- [ ] **P2** Settings › General (project handling, editing, catch), View (track and Mixer
      appearance), Automation (the Automation settings window is there)
- [ ] **P3** Tuning settings: other temperaments and the reference pitch
- [ ] **P3** Control surfaces: Mackie Control and similar, controller assignments

## Built-in instruments and effects ([effects](https://support.apple.com/guide/logicpro/chromaglow-controls-lgcp0a30400b/mac), [instruments](https://support.apple.com/guide/logicpro/instruments-introduction-lgsi6c2728cc/mac))

Levels Pro has a synth and a drum kit built in, and uses CLAP plug-ins (AudioBox's) for effects.
The ones a mix usually needs:

- [ ] **P1** Compressor (with sidechain), Limiter, Noise Gate
- [ ] **P1** Reverb and Delay
- [x] **P2** Tuner utility in the control bar: the selected audio track's input, Mute, Reference
      Tuning
- [ ] **P3** Tuner plug-in for channel strips; the Tuner's other temperaments and key
- [ ] **P2** Sampler and Quick Sampler: play an audio file across the keyboard, slices, zones
- [ ] **P2** Meters: Loudness Meter (LUFS), Correlation Meter, MultiMeter
- [ ] **P2** Chorus, Flanger, Phaser, Tremolo, Distortion, Bitcrusher, Gain/Utility
- [ ] **P3** Mastering Assistant: analyze the mix and set EQ, loudness and width on the output
- [ ] **P3** Pitch correction, DeEsser, Exciter, Match EQ, amp simulators

## Documentation that's out of date

- [ ] `design/README.md` "What is in scope" says MIDI recording, automation and fades aren't
      there; they are
- [ ] `design/plugins.md` "Limits, for now" says there's no latency compensation and that plug-in
      parameters can't be automated; both are there now. Its other two items (no tails in bounces, no
      tempo or position for plug-ins) are still true

## Out of scope (Apple-only)

Apple's intelligent assistant and Apple Creator Studio, Logic Remote, Sidecar, the Touch Bar,
sharing to the Music app, Voice Memos, AirDrop and Mail, GarageBand and Logic for iPad projects,
Apple Loops' own format, Apogee device settings, the Environment (Logic's legacy MIDI patching
window).
