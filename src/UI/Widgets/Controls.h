#ifndef LV_CONTROLS_H
#define LV_CONTROLS_H

#include <CZ/AK/Nodes/AKCanvas.h>
#include <CZ/AK/Nodes/AKRoundSolidColor.h>
#include <CZ/AK/Nodes/AKText.h>
#include <UI/Theme.h>
#include <CZ/Core/CZSignal.h>
#include <functional>
#include <string>

namespace LV
{

/**
 * @brief A flat push button: a rounded rect (AKRoundSolidColor) with a label (AKText) or an icon.
 *
 * It doesn't toggle by itself: its owner calls setOn() when what it stands for changes (the mute of
 * a track, the transport playing…), so the button always shows the model's state.
 */
class Button final : public CZ::AKRoundSolidColor
{
public:
    enum class Icon { None, Play, Stop, Rewind, Forward, ToStart, Cycle, Mixer, Editors, Plus, Tracks, Magnet, Library, Inspector, QuickHelp, Toolbar, Record, Metronome, CountIn, Automation, Catch, Link, NotePad, Flex, GlobalTracks, Tuner };

    Button(const std::string &label, CZ::AKNode *parent = nullptr) noexcept;
    Button(Icon icon, CZ::AKNode *parent = nullptr) noexcept;

    void setLabel(const std::string &label) noexcept;
    void setOn(bool on) noexcept;
    bool on() const noexcept { return m_on; }
    void setEnabled(bool enabled) noexcept;

    /// Fill while off (transparent: only shown on hover) and while on.
    void setColors(SkColor off, SkColor on) noexcept;
    /// Text or icon color while off and while on.
    void setGlyphColors(SkColor off, SkColor on) noexcept;
    void setRadius(float radius) noexcept { m_radius = radius; updateRadius(); }
    void setFont(float size, Theme::Weight weight) noexcept;

    /// Which corners are rounded (pairs of joined buttons round only their outer ones).
    void setJoin(bool left, bool right) noexcept { m_joinLeft = left; m_joinRight = right; updateRadius(); }

    CZ::CZSignal<> onClick;
    /// A right press (a menu of options, like the Global Tracks button's): unset, nothing.
    std::function<void(const CZ::CZPointerButtonEvent &e)> onRightPress;

    /// A ⌄ at the button's right (Logic's metronome and count-in buttons): a press on it, or a
    /// right press anywhere, calls this (its menu) instead of clicking. Unset: no caret.
    void setMenu(std::function<void(const CZ::CZPointerButtonEvent &e)> menu) noexcept;
    static constexpr float CaretWidth { 13.f };

protected:
    void pointerEnterEvent(const CZ::CZPointerEnterEvent &e) override;
    void pointerLeaveEvent(const CZ::CZPointerLeaveEvent &e) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;

private:
    /// The icon, drawn once into a texture (redrawn only when its color changes).
    class Glyph final : public CZ::AKCanvas
    {
    public:
        Glyph(Button &button) noexcept;
        SkColor color { 0 };
    protected:
        void draw(SkCanvas &c, const SkSize &size) override;
    private:
        Button &m_button;
    };

    void init() noexcept;
    void update() noexcept;
    std::function<void(const CZ::CZPointerButtonEvent &e)> m_menu;
    void updateRadius() noexcept;

    Icon m_icon { Icon::None };
    CZ::AKText m_text;
    Glyph m_glyph;
    SkColor m_off { Theme::HeaderButton }, m_onColor { Theme::Accent };
    SkColor m_glyphOff { Theme::Text }, m_glyphOn { Theme::Text };
    float m_radius { 4.f };
    bool m_on { false }, m_hover { false }, m_pressed { false }, m_enabled { true };
    bool m_joinLeft { false }, m_joinRight { false };
};

/// Logic's Flex icon (the Show/Hide Flex and Track Flex buttons' bow tie), centered at @p cx, @p cy.
void DrawFlexIcon(SkCanvas &c, float cx, float cy, SkColor color);

/**
 * @brief The pan knob: a ring open at the bottom, lit in green from the top to its value.
 *
 * Dragged up and down (Shift: finer). A double click or an Alt click centers it.
 */
class Knob final : public CZ::AKCanvas
{
public:
    explicit Knob(float diameter, CZ::AKNode *parent = nullptr) noexcept;
    void setValue(float value) noexcept; ///< -1 … 1
    float value() const noexcept { return m_value; }
    CZ::CZSignal<float> onChanged;
    CZ::CZSignal<bool> onTouch; ///< Taken hold of (true) and let go (false): automation writes meanwhile

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    float m_value { 0.f }, m_dragValue { 0.f }, m_dragY { 0.f };
    bool m_dragging { false };
};

/**
 * @brief The volume fader of a channel strip: a silver cap on a groove, with its tick marks.
 *
 * Its value is the cap's travel (0 bottom, 1 top), see DbToFader(). Dragged from anywhere on it,
 * without jumping (Shift: finer). A double click or an Alt click emits onReset (0 dB).
 */
class Fader final : public CZ::AKCanvas
{
public:
    static constexpr float CapWidth { 18.f }, CapHeight { 37.f }, Width { 30.f };

    explicit Fader(CZ::AKNode *parent = nullptr) noexcept;
    void setValue(float pos) noexcept;
    float value() const noexcept { return m_value; }
    CZ::CZSignal<float> onChanged;
    CZ::CZSignal<bool> onTouch; ///< Taken hold of (true) and let go (false): automation writes meanwhile
    CZ::CZSignal<> onReset;

    /// The y of the cap's center for a travel @p pos in a fader @p height tall (meters line up with it).
    static float YForValue(float pos, float height) noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    float m_value { 0.f }, m_dragValue { 0.f }, m_dragY { 0.f };
    bool m_dragging { false };
};

/**
 * @brief The stereo level meter of a channel strip, with its dB scale on the left.
 */
class Meter final : public CZ::AKCanvas
{
public:
    static constexpr float BarsWidth { 12.f }, ScaleWidth { 16.f };

    explicit Meter(CZ::AKNode *parent = nullptr) noexcept;

    /// Levels and held peaks in dBFS, per side.
    void setLevels(float left, float right, float holdLeft, float holdRight) noexcept;

protected:
    /// The scale: drawn once (it doesn't change while playing)
    void draw(SkCanvas &c, const SkSize &size) override;

private:
    /// The bars, over the scale's right side: what's redrawn while the levels move
    class Bars final : public CZ::AKCanvas
    {
    public:
        explicit Bars(Meter &meter) noexcept;
    protected:
        void draw(SkCanvas &c, const SkSize &size) override;
    private:
        Meter &m_meter;
    };

    float m_db[2] { -120.f, -120.f }, m_hold[2] { -120.f, -120.f };
    Bars m_bars { *this };
};

/**
 * @brief The volume slider of a track header: a dark pill with the track's level inside and a
 *        round knob. Same value and gestures as Fader.
 */
class VolumeSlider final : public CZ::AKCanvas
{
public:
    explicit VolumeSlider(CZ::AKNode *parent = nullptr) noexcept;
    void setValue(float pos) noexcept;
    float value() const noexcept { return m_value; }
    void setLevels(float left, float right) noexcept; ///< dBFS
    CZ::CZSignal<float> onChanged;
    CZ::CZSignal<bool> onTouch; ///< Taken hold of (true) and let go (false): automation writes meanwhile
    CZ::CZSignal<> onReset;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    float m_value { 0.f }, m_dragValue { 0.f }, m_dragX { 0.f };
    float m_db[2] { -120.f, -120.f };
    bool m_dragging { false };
};

/**
 * @brief An invisible strip on the edge of a panel that resizes it when dragged.
 *
 * The owner positions it (absolute, over its edge) and applies the drag: onDrag gives how far
 * the pointer is from where it was pressed, along the axis the panel resizes in. A double click
 * calls onReset.
 */
class EdgeGrip final : public CZ::AKCanvas
{
public:
    enum Axis { Horizontal, Vertical };
    static constexpr float Thickness { 6.f };

    EdgeGrip(Axis axis, CZ::AKNode *parent) noexcept;
    std::function<void()> onBegin, onReset;
    std::function<void(float delta)> onDrag;

protected:
    void draw(SkCanvas &, const SkSize &) override {}
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    float axisPos() const noexcept;
    Axis m_axis;
    bool m_dragging { false };
    float m_start { 0.f };
};

struct Track;

/**
 * @brief The rounded tile that stands for a track, in its color.
 *
 * By default the one of its kind: a waveform (audio), a keyboard (a software instrument), a drum
 * (a drum kit) or layers (a stack). Like Logic's, another one can be chosen (Track › Icon, or a
 * click on the icon in the Inspector's strip): a microphone, a guitar, a bass, a synth, strings,
 * brass or a speaker. Stored by name in Track::icon.
 */
class TrackIcon final : public CZ::AKCanvas
{
public:
    enum class Kind { Audio, Keyboard, Drums, Stack, Microphone, Guitar, Bass, Synth, Strings, Brass, Speaker, Count };
    explicit TrackIcon(CZ::AKNode *parent = nullptr) noexcept;
    void setColor(SkColor color) noexcept;
    void setKind(Kind kind) noexcept;

    /// The icon of @p track: the one chosen for it, else the one of its kind (@p stackMain: a stack's main track).
    static Kind KindOf(const Track &track, bool stackMain = false) noexcept;

    /// What Track::icon stores for @p kind, and its name in menus.
    static const char *Name(Kind kind) noexcept;
    static const char *Title(Kind kind) noexcept;

    /// The kind named @p name (see Name()), or Count if none is.
    static Kind FromName(const std::string &name) noexcept;

    /// Draws the tile of @p kind in @p color filling @p size (menus draw it too).
    static void Draw(SkCanvas &c, const SkSize &size, Kind kind, SkColor color) noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;

private:
    SkColor m_color { Theme::ColorsFull[0] };
    Kind m_kind { Kind::Audio };
};

/**
 * @brief What a track (or a channel strip) being dragged to a new place looks like, drawn over its
 *        area: the place it left darkened, a translucent copy following the pointer (its color on
 *        its edge, its number and name), and a line where it will go.
 *
 * Doesn't take input. Its owner places it over the area (absolute, the area's size) and sets what
 * to draw in its own coordinates; empty rects aren't drawn.
 */
class ReorderOverlay final : public CZ::AKCanvas
{
public:
    explicit ReorderOverlay(CZ::AKNode *parent = nullptr) noexcept;

    struct Look
    {
        SkRect left;   ///< The place it left
        std::vector<SkRect> alsoLeft; ///< Several dragged: the places the others left
        int count { 1 }; ///< How many are dragged (more than one: a stack of copies, "N tracks")
        SkRect ghost;  ///< Its copy, under the pointer
        SkRect line;   ///< Where it goes
        SkColor color { Theme::ColorsFull[0] };
        std::string number, name;
        bool vertical { false }; ///< A channel strip: color on top, name at the bottom
    };

    void show(const Look &look) noexcept;
    void hide() noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;

private:
    Look m_look;
};

/// Where a level in dBFS falls on a meter (0: its bottom, -60 dB or less; 1: its top, 0 dB).
float MeterPosition(float db) noexcept;

}

#endif
