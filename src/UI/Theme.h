#ifndef LV_THEME_H
#define LV_THEME_H

#include <CZ/skia/core/SkCanvas.h>
#include <CZ/skia/core/SkColor.h>
#include <CZ/skia/core/SkFont.h>
#include <string_view>

/**
 * Colors, sizes and drawing helpers of the user interface. The values follow docs/design/: every
 * one of them is documented there, with where it was measured from.
 */
namespace LV::Theme
{

/* ---------------------------------------- Window chrome ---------------------------------------- */

inline constexpr SkColor ControlBar         { 0xFF3A3A3C };
inline constexpr SkColor ControlBarLine     { 0xFF1E1E1E };
inline constexpr SkColor Plate              { 0xFF4A4A4C }; // Button groups of the control bar
inline constexpr SkColor PlateHover         { 0xFF58585A };
inline constexpr SkColor PlateActive        { 0xFF6E6E70 }; // A view button that's on
inline constexpr SkColor Glyph              { 0xFFD0D0D0 };
inline constexpr SkColor GlyphDisabled      { 0xFF707070 };
inline constexpr SkColor PaneBar            { 0xFF474747 }; // The bar on top of the Tracks area and the Mixer
inline constexpr SkColor PaneBarButton      { 0xFF585858 };
inline constexpr SkColor PaneBarButtonHover { 0xFF666666 };
inline constexpr SkColor Divider            { 0xFF202020 };
inline constexpr SkColor Accent             { 0xFF266EB8 };

inline constexpr SkColor Text               { 0xFFFFFFFF };
inline constexpr SkColor TextSecondary      { 0xFFB5B5B5 };
inline constexpr SkColor TextTertiary       { 0xFF969696 };

/* --------------------------------------------- LCD --------------------------------------------- */

inline constexpr SkColor LcdBackground      { 0xFF24262E };
inline constexpr SkColor LcdText            { 0xFFC7D9EA };
inline constexpr SkColor LcdDim             { 0xFF454955 };
inline constexpr SkColor LcdCaption         { 0xFF566778 };
inline constexpr SkColor LcdDivider         { 0xFF2F333C };

/* ------------------------------------------ Transport ------------------------------------------ */

inline constexpr SkColor PlayGreen          { 0xFF1E8A2F };
inline constexpr SkColor CycleYellow        { 0xFFBA9C44 };
inline constexpr SkColor CycleEdge          { 0xFFDAB94E };
inline constexpr SkColor CycleOff           { 0xFF6A6A6A };
inline constexpr SkColor ModeViolet         { 0xFF7D5BDD }; // The count-in and metronome buttons while on (Logic's)

/* ----------------------------------------- Tracks area ----------------------------------------- */

inline constexpr SkColor HeaderToolbar      { 0xFF464646 };
inline constexpr SkColor HeaderToolbarButton{ 0xFF5E5E5E };
inline constexpr SkColor Header             { 0xFF575757 };
inline constexpr SkColor HeaderSelected     { 0xFF737373 };
inline constexpr SkColor HeaderSeparator    { 0xFF424242 };
inline constexpr SkColor HeaderButton       { 0xFF666666 };
inline constexpr SkColor HeaderButtonSel    { 0xFF808080 }; // On a selected row
inline constexpr SkColor MuteOn             { 0xFF268692 };
inline constexpr SkColor RecordRed          { 0xFFE0392F }; // Record button, armed tracks, the recording region
inline constexpr SkColor RecordOn           { 0xFF9A2A24 }; // The Record button's plate while recording
inline constexpr SkColor MonitorOn          { 0xFFDC7A22 }; // Input monitoring (I)
inline constexpr SkColor SoloOn             { 0xFFB78D2B };

inline constexpr SkColor RulerUpper         { 0xFF545454 };
inline constexpr SkColor RulerLower         { 0xFF333333 };
inline constexpr SkColor RulerSeparator     { 0xFF383838 };
inline constexpr SkColor RulerText          { 0xFFDBDBDB };
inline constexpr SkColor RulerTickBar       { 0xFF707070 };
inline constexpr SkColor RulerTickBeat      { 0xFF616161 };
inline constexpr SkColor RulerTickDiv       { 0xFF525252 };

inline constexpr SkColor Workspace          { 0xFF2E2E2E };
inline constexpr SkColor WorkspaceSelected  { 0xFF343434 }; // The selected track's lane
inline constexpr SkColor GridBar            { 0xFF454545 };
inline constexpr SkColor GridBeat           { 0xFF3F3F3F };
inline constexpr SkColor GridDiv            { 0xFF393939 };
inline constexpr SkColor LaneSeparator      { 0xFF262626 };

// Automation (Logic's: a color per kind of parameter, the modes' colors on their popups)
inline constexpr SkColor AutoVolume         { 0xFFFFF05B };
inline constexpr SkColor AutoPan            { 0xFF66D468 };
inline constexpr SkColor AutoMute           { 0xFF55EDDE };
inline constexpr SkColor AutoSend           { 0xFFFFA65B };
inline constexpr SkColor AutoPlugin         { 0xFF78BBFF };
inline constexpr SkColor AutoDisabled       { 0xFF8E8E8E }; // A lane that doesn't play (Off, or the track muted)
inline constexpr SkColor AutoEmptyLine      { 0xFF5A5A5A }; // A lane without points: where its control is
inline constexpr SkColor AutoReadText       { 0xFF66FF80 }; // Read, on a track without automation
inline constexpr SkColor AutoReadOn         { 0xFF007B27 }; // Read, on a track with automation
inline constexpr SkColor AutoTouch          { 0xFF9E7F00 };
inline constexpr SkColor AutoLatch          { 0xFFC06100 };
inline constexpr SkColor AutoWrite          { 0xFF7B3FB0 };
inline constexpr SkColor AutoPopup          { 0xFF2D2D2D }; // The popups and the value box of a header's automation row
inline constexpr SkColor AutoSubLane        { 0xFF3A3A3A }; // A sub-lane's header
inline constexpr SkColor AutoSubLaneArea    { 0xFF2A2A2A }; // A sub-lane, in the workspace
inline constexpr SkColor HelpTag            { 0xFF121212 }; // The box that tells where a dragged point is
inline constexpr SkColor HelpTagBorder      { 0xFF4A4A4A };
inline constexpr SkColor HelpTagPosition    { 0xFFC9B27A };
inline constexpr SkColor RegionBorder       { 0xFF101010 };
inline constexpr SkColor Playhead           { 0xFFDADADA };
inline constexpr SkColor PlayheadHead       { 0xFFA9A9A9 };

/* -------------------------------------------- Mixer -------------------------------------------- */

inline constexpr SkColor Strip              { 0xFF575757 };
inline constexpr SkColor StripSelected      { 0xFF737373 };
inline constexpr SkColor StripSeparator     { 0xFF464646 };
inline constexpr SkColor StripButton        { 0xFF676767 };
inline constexpr SkColor Well               { 0xFF393939 }; // Meters, grooves, value boxes
inline constexpr SkColor ValueBox           { 0xFF373737 };
inline constexpr SkColor MeterGreen         { 0xFF4BD965 };
inline constexpr SkColor MeterYellow        { 0xFFD3C656 };
inline constexpr SkColor ClipRed            { 0xFFD0342C };
inline constexpr SkColor PanArc             { 0xFF54D769 };
inline constexpr SkColor PanRing            { 0xFF3C3C3C };
inline constexpr SkColor PanCap             { 0xFF868686 };
inline constexpr SkColor FaderCap           { 0xFFB0B2B3 };
inline constexpr SkColor PeakText           { 0xFF66F27E };
inline constexpr SkColor ScaleText          { 0xFF9FA0A0 };
inline constexpr SkColor FaderTick          { 0xFF919191 };
inline constexpr SkColor SliderPill         { 0xFF383838 };
inline constexpr SkColor SliderKnob         { 0xFFADADAD };
inline constexpr SkColor MasterLabel        { 0xFFA41A87 };
inline constexpr SkColor IOSlotFill         { 0xFF3D3D3D }; // A strip's input and output slots
inline constexpr SkColor IOSlotDivider      { 0xFF2C2C2C };
inline constexpr SkColor PanelBackground    { 0xFF333333 }; // Library, Inspector
inline constexpr SkColor PanelHeader        { 0xFF404040 };
inline constexpr SkColor QuickHelpBackground{ 0xFF2A2A2A };
inline constexpr SkColor InsertOn           { 0xFF3A6FB5 }; // An insert slot with a plug-in
inline constexpr SkColor InsertBypassed     { 0xFF646464 };
inline constexpr SkColor InsertMissing      { 0xFF7A4038 };
inline constexpr SkColor InsertEmpty        { 0xFF454545 };
inline constexpr SkColor LabelText          { 0xFFCFCFCF }; // The Mixer's label column
inline constexpr SkColor PlaceholderText    { 0xFF1E1E1E }; // "Sends" on an empty slot, like Logic's

/* ------------------------------------------- Metrics ------------------------------------------- */

inline constexpr float TitleBarHeight       { 28.f };
inline constexpr float ControlBarHeight     { 52.f };
inline constexpr float PlateHeight          { 30.f };
inline constexpr float PlateRadius          { 7.f };
inline constexpr float PaneBarHeight        { 30.f };
inline constexpr float RulerHeight          { 38.f };
inline constexpr float RulerUpperHeight     { 18.f };
inline constexpr float HeaderWidth          { 300.f };
inline constexpr float TrackHeight          { 64.f };
inline constexpr float StripWidth           { 70.f };
inline constexpr float InspectorStripWidth  { 84.f };
inline constexpr float InspectorWidth       { 2 * InspectorStripWidth + 1.f };
inline constexpr float InspectorMaxWidth    { 2 * 150.f + 1.f };
inline constexpr float LibraryMinWidth      { 200.f };
inline constexpr float LibraryMaxWidth      { 520.f };
inline constexpr float QuickHelpMinHeight   { 70.f };
inline constexpr float QuickHelpMaxHeight   { 400.f };
inline constexpr float LibraryWidth         { 270.f };
inline constexpr float ToolbarHeight        { 34.f };
inline constexpr float QuickHelpHeight      { 132.f };
inline constexpr float MixerHeight          { 500.f };
inline constexpr float MixerMinHeight       { 460.f }; // Fits the strips (fixed faders) with one insert and one send row
inline constexpr float FaderHeight          { 180.f }; // The faders' and meters' height, in the Mixer and the Inspector
inline constexpr float RegionNameStrip      { 18.f };

/* -------------------------------------- Track color palette ------------------------------------ */

inline constexpr int ColorCount { 24 };

/// The full brightness row: icons, selected name strips are tinted from it.
inline constexpr SkColor ColorsFull[ColorCount] {
    0xFF3581D4, 0xFF3E67D6, 0xFF4644D8, 0xFF5F40D6, 0xFF7739D3, 0xFF902ED1, 0xFFA510C9, 0xFFC910CA,
    0xFFC90FA5, 0xFFC93B10, 0xFFC95B10, 0xFFCA7D11, 0xFFC9A411, 0xFFC9CA11, 0xFFA4CA10, 0xFF80CA11,
    0xFF5BC912, 0xFF0ECA30, 0xFF0EC95A, 0xFF13C980, 0xFF12C9A5, 0xFF13C9CA, 0xFF0DA5C9, 0xFF2596CE };

/// The second row: regions and the mixer's name labels.
inline constexpr SkColor ColorsRegion[ColorCount] {
    0xFF376FAB, 0xFF3C5BAD, 0xFF4242B1, 0xFF553EAE, 0xFF6638AB, 0xFF7A31AA, 0xFF871BA3, 0xFFA41AA4,
    0xFFA41A87, 0xFFA33A1A, 0xFFA3511A, 0xFFA36A1A, 0xFFA3881A, 0xFFA3A31A, 0xFF87A41B, 0xFF6DA21B,
    0xFF51A21B, 0xFF1BA231, 0xFF19A351, 0xFF1BA36D, 0xFF1CA388, 0xFF1AA3A3, 0xFF1A89A3, 0xFF2A7CA6 };

/// @p a over @p b by @p t (0: all b, 1: all a).
constexpr SkColor Mix(SkColor a, SkColor b, float t) noexcept
{
    const auto ch = [t](unsigned x, unsigned y){ return unsigned(float(x) * t + float(y) * (1.f - t) + 0.5f); };
    return SkColorSetARGB(ch(SkColorGetA(a), SkColorGetA(b)), ch(SkColorGetR(a), SkColorGetR(b)), ch(SkColorGetG(a), SkColorGetG(b)), ch(SkColorGetB(a), SkColorGetB(b)));
}

/// Drummer regions' color (Logic's are yellow, whatever their track's), and what's drawn on them.
constexpr SkColor DrummerRegion { 0xFFE0B232 }, DrummerInk { 0xFF4E3A0C }, DrummerFill { 0xFF9C3D14 };

/// The pale tint of a region color: waveforms, and the name strip of a selected region.
constexpr SkColor Pale(SkColor c) noexcept { return Mix(0xFFFFFFFF, c, 0.76f); }

/* ----------------------------------------- Drawing help ---------------------------------------- */

enum class Weight { Light = 300, Regular = 400, Medium = 500, Semibold = 600, Bold = 700 };
enum class Align { Left, Center, Right };

/// The interface font (Inter, the closest free match of SF Pro) at @p size points.
SkFont Font(float size, Weight weight = Weight::Regular) noexcept;

/// Draws @p text with its baseline at @p y. With Align::Center and Right, @p x is its center or right end.
/// Returns its width.
float DrawText(SkCanvas &c, std::string_view text, float x, float y, const SkFont &font, SkColor color, Align align = Align::Left) noexcept;

float TextWidth(std::string_view text, const SkFont &font) noexcept;

/// @p text cut with an ellipsis so it fits in @p maxWidth.
std::string Elide(std::string_view text, const SkFont &font, float maxWidth) noexcept;

/// The baseline that centers the font's capitals vertically in [top, top + height].
float CenterBaseline(const SkFont &font, float top, float height) noexcept;

void FillRRect(SkCanvas &c, const SkRect &rect, float radius, SkColor color) noexcept;
void FillRect(SkCanvas &c, const SkRect &rect, SkColor color) noexcept;

/// A flat button or slot: a rounded rect in @p color. A joined side is square (buttons side by side).
void DrawPlate(SkCanvas &c, const SkRect &rect, SkColor color, float radius = 3.f, bool joinLeft = false, bool joinRight = false) noexcept;

/// A macOS checkbox (blue with a tick when on) and its label, centered vertically in @p box.
void DrawCheckbox(SkCanvas &c, const SkRect &box, bool on, std::string_view label, bool enabled = true) noexcept;

/// A macOS popup button: @p text and the up and down arrows on a blue square at its right.
void DrawPopup(SkCanvas &c, const SkRect &rect, std::string_view text, bool enabled = true) noexcept;

}

#endif
