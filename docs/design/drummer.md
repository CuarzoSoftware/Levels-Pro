# Drummer

Like Logic's Drummer: a virtual session drummer who plays a Drummer track's regions, with a style
of their own, told how to play by each region's settings.

## Drummer tracks

**Track › New Drummer Track** (⌃⌥U), or a drummer clicked in the Library's Drummer category (or
dragged onto the Tracks area), makes a Drummer track:

- Its instrument is **AudioBox Drums (Multi-Output)** if it's installed (the built-in drum kit
  otherwise). Each of its outputs past the first (Kick In, Kick Out, Snare Top, Snare Bottom,
  Tom 1–3, Hi-Hat, Ride, Room) gets an aux track, and they all go in a summing stack named
  "Drums", as Logic does with Drum Kit Designer's multi-output version. The instrument track itself
  plays the overheads.
- It's named after the drummer, with the drums icon.
- An empty track gets an 8 bar Drummer region; a track with MIDI regions has them turned into
  Drummer regions.

## Drummers

| Drummer | Genre | Style |
| --- | --- | --- |
| Mason | Rock | Pop rock: tight 8ths on the hi-hat, a solid backbeat, tasteful fills |
| Ruby | Rock | Hard rock: driving 8ths on the ride, double kicks, big tom fills |
| Theo | Alternative | Indie rock: loose and roomy, floor tom grooves, washy open hats |
| Nora | Songwriter | Singer-songwriter: quiet side stick, light hats |
| Eli | Songwriter | Brushes: swirls on the snare, a soft feathered kick |
| Jalen | R&B | Neo soul: laid back, ghost notes, swung 16ths |
| Dex | R&B | Funk: 16th hats, syncopated kicks, ghost notes, on top of the beat |
| Walt | Jazz | Swinging ride, hi-hat on 2 and 4, snare comping |
| Lucia | Latin | Bossa nova: cross-stick clave, the bossa kick |

## Drummer regions

Yellow, whatever their track's color, with a row of ticks for each part of the kit (cymbals, hi-hat
and ride, toms, kick and snare), as high as the hit is loud; fills in a darker red. Their notes are
generated again whenever their settings, their length, the tempo or the time signature change.
The Piano Roll doesn't show them: **Convert to MIDI** in the Drummer Editor makes one a normal MIDI
region.

## Drummer Editor

A tab of the editor pane ("Drummer"), there while a Drummer region is selected and chosen when one
is.

```
┌───────────────────┬───────────────┬──────────────────────┬──────────────┬─────────────────────┐
│ (M) Mason ⌄       │     Loud      │ KIT                  │ FILLS        │ DETAILS             │
│     Rock          │    ·    ·     │ ● Cymbals  ──┼──●──  │  (◜)   🔒    │ Feel   Pull ─●─ Push│
│ Pop rock. Tight…  │ Simple  ● Cpx │ ● Hi-Hat   ──┼──●──  │              │ Ghost Notes ───●──  │
│                   │    ·    ·     │ ○ Ride     ──●──┼──  │ SWING        │ Hi-Hat Closed─●─Open│
│ Preset [Verse  ⌃⌄]│               │ ● Kick & Snare ●───  │  (◜)   🔒 8th │ [ ] Half-time       │
│ Regenerate  Convert to MIDI       │ ● Toms     ●──────   │           16th│                     │
└───────────────────┴───────────────┴──────────────────────┴──────────────┴─────────────────────┘
```

- **The drummer's card**: their name (a menu of every drummer by genre: the track's Drummer
  regions take the new one's default preset), genre and style. **Preset**: the drummer's presets
  and the user's, and **Save Preset…**. **Regenerate** plays another take of the same settings.
- **XY pad**: drag the puck. Left is simpler, right more complex; up louder, down softer.
- **Kit**: each piece on or off (the round button), and its pattern (the slider: to the right,
  busier).
- **Fills** and **Swing** knobs (drag up or down), each with a padlock: locked, choosing a preset
  or another drummer doesn't change it. Swing on the **8th** or **16th** notes.
- **Details**: **Feel** (pull: behind the beat, push: ahead of it), **Ghost Notes**, **Hi-Hat**
  (closed to open), **Half-time**.

Every change is an undo step; a drag is one.
