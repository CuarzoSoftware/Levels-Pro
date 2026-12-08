# Colors and typography

All in `src/UI/Theme.h`. Colors are sRGB.

## Window chrome

| Token | Color | Used for |
| --- | --- | --- |
| `ControlBar` | `#3A3A3C` | Title bar and control bar |
| `ControlBarLine` | `#1E1E1E` | Line under the control bar |
| `Plate` / `PlateHover` / `PlateActive` | `#4A4A4C` / `#58585A` / `#6E6E70` | Button groups of the control bar; a view button that's on |
| `Glyph` / `GlyphDisabled` | `#D0D0D0` / `#707070` | Icons of buttons |
| `PaneBar` | `#474747` | Bar on top of the Tracks area and the Mixer |
| `PaneBarButton` / hover | `#585858` / `#666666` | Buttons on those bars |
| `Divider` | `#202020` | 1 pt lines between panes |
| `Accent` | `#266EB8` | A bar button that's on (Snap) |
| `Text` / `TextSecondary` / `TextTertiary` | `#FFFFFF` / `#B5B5B5` / `#969696` | Names / labels / captions |

## LCD and transport

| Token | Color | Used for |
| --- | --- | --- |
| `LcdBackground` | `#24262E` | The display |
| `LcdText` | `#C7D9EA` | Digits |
| `LcdDim` | `#454955` | Leading zeros |
| `LcdCaption` | `#566778` | BAR, BEAT, DIV, TICK, TEMPO, TIME |
| `LcdDivider` | `#2F333C` | Between its fields |
| `PlayGreen` | `#1E8A2F` | Play, while playing |
| `CycleYellow` / `CycleEdge` | `#BA9C44` / `#DAB94E` | Cycle button on, and the cycle strip |
| `CycleOff` | `#6A6A6A` | The cycle strip while cycle is off |

## Tracks area

| Token | Color | Used for |
| --- | --- | --- |
| `Header` / `HeaderSelected` | `#575757` / `#737373` | Track header |
| `HeaderToolbar` | `#464646` | Over the headers (the + button) |
| `HeaderSeparator` | `#424242` | Between headers |
| `HeaderButton` / `HeaderButtonSel` | `#666666` / `#808080` | M and S, off |
| `MuteOn` | `#268692` | M on |
| `SoloOn` | `#B78D2B` | S on |
| `RulerUpper` / `RulerLower` | `#545454` / `#333333` | The two halves of the ruler |
| `RulerText` | `#DBDBDB` | Bar numbers |
| `RulerTickBar` / `Beat` / `Div` | `#707070` / `#616161` / `#525252` | Tick marks |
| `Workspace` / `WorkspaceSelected` | `#2E2E2E` / `#343434` | Lanes; the selected track's lane |
| `GridBar` / `GridBeat` / `GridDiv` | `#454545` / `#3F3F3F` / `#393939` | Vertical grid lines |
| `LaneSeparator` | `#262626` | Between lanes |
| `RegionBorder` | `#101010` | Outline of a region |
| `Playhead` / `PlayheadHead` | `#DADADA` / `#A9A9A9` | The line and its head |

## Mixer

| Token | Color | Used for |
| --- | --- | --- |
| `Strip` / `StripSelected` | `#575757` / `#737373` | Channel strip |
| `StripSeparator` | `#464646` | Between strips |
| `StripButton` | `#676767` | M and S, off |
| `Well` / `ValueBox` | `#393939` / `#373737` | Meter background, fader groove; gain and peak boxes |
| `MeterGreen` / `MeterYellow` / `ClipRed` | `#4BD965` / `#D3C656` / `#D0342C` | Meter below −6 dB / above / clipped |
| `PeakText` | `#66F27E` | Peak value (red once clipped) |
| `PanArc` / `PanRing` / `PanCap` | `#54D769` / `#3C3C3C` / `#868686` | Pan knob |
| `ScaleText` / `FaderTick` | `#9FA0A0` / `#919191` | dB scale |
| `SliderPill` / `SliderKnob` | `#383838` / `#ADADAD` | Volume slider of headers and control bar |
| `MasterLabel` | `#A41A87` | Name label of Stereo Out |

## Track colors

Logic's color palette has 24 hues in 4 rows of decreasing brightness. Two rows are used:

- `ColorsFull` (first row): track icons.
- `ColorsRegion` (second row): regions and the name label at the bottom of a channel strip.

A new track takes the next hue after the previous track's, starting with blue (`#3581D4`), which is
Logic's color for audio. `Pale(color)` (the color mixed with white) draws waveforms and the name
strip of a selected region.

## Typography

Logic uses San Francisco. Levels Pro uses **Inter**, the closest free equivalent (`Theme::Font`).

| Where | Size | Weight |
| --- | --- | --- |
| Window title | 13 | Regular |
| Track name (header) | 13 | Regular |
| Track number, M / S | 11 | Regular / Medium |
| Region name | 10.5 | Medium |
| Ruler bar numbers | 11 | Regular |
| LCD digits | 19 (position), 14 (tempo, signature) | Light / Regular |
| LCD captions | 7, upper case | Medium |
| Mixer values, dB scale | 10 / 7.5 | Regular |
| Channel strip name | 11 | Regular |
