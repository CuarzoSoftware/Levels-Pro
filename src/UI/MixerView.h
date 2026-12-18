#ifndef LV_MIXERVIEW_H
#define LV_MIXERVIEW_H

#include <CZ/Core/CZDoubleClick.h>
#include <UI/Session.h>
#include <UI/Widgets/Controls.h>
#include <UI/Widgets/Plate.h>
#include <CZ/AK/Nodes/AKContainer.h>
#include <CZ/AK/Nodes/AKSolidColor.h>
#include <CZ/AK/Nodes/AKText.h>
#include <CZ/AK/Nodes/AKTextInput.h>
#include <memory>
#include <vector>

namespace LV
{

/// A small dark box with a value in it (a strip's fader gain and its peak level).
class ValueBox final : public CZ::AKCanvas
{
public:
    explicit ValueBox(CZ::AKNode *parent = nullptr) noexcept;
    void setText(const std::string &text, SkColor color) noexcept;
    CZ::CZSignal<> onClick;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;

private:
    std::string m_text;
    SkColor m_color { Theme::Text };
};

/// The colored label with the channel's name at the bottom of a strip. A double click on it edits
/// the name (Return applies it, Escape leaves it as it was).
class StripLabel final : public CZ::AKCanvas
{
public:
    StripLabel(Session &session, uint64_t trackId, CZ::AKNode *parent) noexcept;
    ~StripLabel() noexcept { m_renaming = false; } // Its field losing the focus as it goes renames nothing
    void set(const std::string &text, SkColor color) noexcept;

    /// Replaces the name with a text field to type a new one.
    void rename() noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;

private:
    void endRename(bool apply) noexcept;
    Session &m_session;
    uint64_t m_id;
    bool m_renaming { false };
    std::string m_text;
    SkColor m_color { Theme::Accent };
    CZ::AKTextInput m_edit { "", this };
};

/**
 * @brief The Audio FX slots of a channel strip: a button per plug-in (blue; gray if bypassed), and
 *        an empty one below them to add another.
 *
 * Like Logic's, a plug-in's slot under the pointer shows a power button at its left (bypass), an
 * arrow at its right (its menu, as a right click shows it) and, in place of its name, faders: a
 * click there opens its window, a right click its menu; a click on the empty slot opens the plug-in
 * picker. Dragging a plug-in moves it (a blue line shows where it goes). With the pointer on the
 * edge between two slots (or atop the first), a faint white line shows there: a click on it opens
 * the picker to add one right there.
 */
class InsertSlots final : public CZ::AKContainer
{
public:
    static constexpr float RowHeight { 17.f }, Gap { 2.f };
    /// @param placeholderText "Audio FX" in the empty slot while there are none (where no label
    ///        column names the row: the Inspector).
    InsertSlots(Session &session, uint64_t trackId, CZ::AKNode *parent, bool placeholderText,
                float width = Theme::StripWidth - 10.f) noexcept;

    /// How many rows every strip shows, so they line up: one more than the channel with most plug-ins.
    static int Rows(Project &project) noexcept;
    void sync() noexcept;

protected:
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void pointerLeaveEvent(const CZ::CZPointerLeaveEvent &e) override;

private:
    /// Where the pointer is on a plug-in's slot: its power button, its arrow or the rest, or on the
    /// edge between two slots (Insert: the row is then the index a plug-in added there gets).
    enum class Part { None, Bypass, Replace, Body, Insert };
    static constexpr float ButtonWidth { 15.f };
    static constexpr float InsertReach { 3.f };   ///< How far from an edge between slots its line shows
    static constexpr float DragDistance { 3.f };  ///< How far a pressed plug-in moves before it's dragged
    Part partAt(SkPoint p, int *row) const noexcept;
    /// Where a plug-in dragged to @p y goes: the index it's put before (past the end: last).
    size_t dropIndexAt(float y) const noexcept;
    /// Shows the plug-ins (a SlotPlate each, and the empty one), the hovered one's buttons and the
    /// line: an insert point (faint white), or where a dragged plug-in goes (blue).
    void updateRows() noexcept;
    void endDrag() noexcept;
    SkSize size() const noexcept { return SkSize::Make(worldRect().width(), worldRect().height()); }

    Session &m_session;
    uint64_t m_id;
    int m_hoverRow { -1 };
    Part m_hoverPart { Part::None };
    uint64_t m_pressed { 0 };          ///< The plug-in pressed (dragged once it moves, opened if it doesn't)
    SkPoint m_pressPos {};
    bool m_dragging { false };
    int m_line { -1 };                 ///< The edge a dragged plug-in goes to (an index into the slots), -1: none
    bool m_placeholderText;
    std::vector<std::unique_ptr<SlotPlate>> m_rows;
    Icon m_overlay { this };           ///< Over the slots: the insert point or the drop line
};

/**
 * @brief The Sends of a channel strip, like Logic's: a button per send (its bus; blue, gray while
 *        bypassed) with its level knob outside it, at the right (a green arc on a dark band around a
 *        light disc), and an empty slot below them to add another. A channel without sends shows an
 *        empty slot with an empty circle of its color where the knob goes ("Sends" in it, in the
 *        Inspector: the Mixer's label column names the row).
 *
 * A click on a send toggles showing its aux in the Inspector, at the right of the track; an Option
 * click bypasses it; a right click opens its menu (bus, position, bypass, remove: MainWindow,
 * "send-menu"). A click on the empty slot (or the placeholder) opens the buses. The knob is dragged
 * up and down (the slot shows the level meanwhile); a double click or an Option click is 0 dB.
 */
class SendSlots final : public CZ::AKContainer
{
public:
    static constexpr float RowHeight { 17.f }, Gap { 2.f }, KnobWidth { 17.f }, ArrowWidth { 13.f };
    /// @param placeholderText Whether the placeholder of a channel without sends says "Sends" (in the
    ///        Inspector: the Mixer's label column says it beside it).
    SendSlots(Session &session, uint64_t trackId, CZ::AKNode *parent, bool placeholderText) noexcept;

    /// How many rows every strip shows, so they line up: one more than the channel with most sends.
    static int Rows(Project &project) noexcept;
    void sync() noexcept;

protected:
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void pointerLeaveEvent(const CZ::CZPointerLeaveEvent &e) override;
    void layoutEvent(const CZ::CZLayoutEvent &e) override;

private:
    /// A send: its button (a SlotPlate) and its level knob beside it.
    struct Row final : public CZ::AKContainer
    {
        Row(CZ::AKNode *parent) noexcept;
        SlotPlate plate { RowHeight, this };
        Icon knob { this };
    };

    /// Shows the sends (a Row each, and the empty one), their levels and the hovered one's arrow.
    void updateRows() noexcept;
    const std::vector<Send> *sends() noexcept;
    bool onKnob(float x) const noexcept;
    bool onArrow(float x) const noexcept;
    void setHovered(int row) noexcept;
    int rowAt(float y) const noexcept { return int(y / (RowHeight + Gap)); }
    Session &m_session;
    uint64_t m_id;
    bool m_placeholderText;
    uint64_t m_dragging { 0 }; // The send whose knob is being dragged
    int m_hovered { -1 };      // The send whose button the pointer is over: it shows its menu's arrow
    float m_dragStartY { 0.f }, m_dragStartPos { 0.f };
    std::vector<float> m_shownLevels; // The knobs as drawn (automation moves them)
    std::vector<std::unique_ptr<Row>> m_rows;
    CZ::CZDoubleClick m_doubleClick;
public:
    /// Redraws if automation moved a knob.
    void update() noexcept;
};

/**
 * @brief A channel strip's input or output slot, like Logic's.
 *
 * The input slot shows what the channel plays, with its format button at the left (one circle:
 * mono, two: stereo; a click switches it); the output slot where its audio goes. A click on the
 * name opens the menu of choices (MainWindow builds it: "io-menu").
 */
class IOSlot final : public SlotPlate
{
public:
    static constexpr float Height { 17.f }, FormatWidth { 16.f };
    IOSlot(Session &session, uint64_t trackId, bool input, CZ::AKNode *parent) noexcept;
    void sync() noexcept;

protected:
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void layoutEvent(const CZ::CZLayoutEvent &e) override;

private:
    Session &m_session;
    uint64_t m_id;
    bool m_input;
    int m_width { -1 }; // Synced for: narrow ones say "In 1-2"
};

/**
 * @brief A channel strip's automation mode, below its output slot (like Logic's): Off, Read,
 *        Touch, Latch or Write, in the mode's color. A click opens the menu of modes.
 */
class AutoModeSlot final : public SlotPlate
{
public:
    static constexpr float Height { 17.f };
    AutoModeSlot(Session &session, uint64_t trackId, CZ::AKNode *parent) noexcept;
    void sync() noexcept;

protected:
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;

private:
    Session &m_session;
    uint64_t m_id;
};

/**
 * @brief A channel strip's Group slot, between its output and automation slots (Logic's): the
 *        Mixer groups it's in ("Group 1", or "1, 2"). A click opens the menu: No Group, the groups
 *        (Shift: in several), a new one, Open Group Settings, Groups Active.
 */
class GroupSlot final : public SlotPlate
{
public:
    static constexpr float Height { 17.f };
    GroupSlot(Session &session, uint64_t trackId, CZ::AKNode *parent) noexcept;
    void sync() noexcept;

protected:
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;

private:
    Session &m_session;
    uint64_t m_id;
};

/**
 * @brief A channel strip of the mixer: a track's, or the master's (Stereo Out: trackId 0).
 *
 * From top to bottom: the input slot, the Audio FX slots, the sends, the output slot, icon, pan knob, the fader's gain and the peak level (click it to clear it),
 * the volume fader beside the level meter, Record Enable and Input Monitoring (audio tracks with an
 * input), Mute and Solo, and the name on the track's color.
 */
class ChannelStrip final : public CZ::AKSolidColor
{
public:
    /// @param inInspector Wider, and not lighter when its track is selected (it always is).
    ChannelStrip(Session &session, uint64_t trackId, CZ::AKNode *parent, bool inInspector = false) noexcept;
    uint64_t trackId() const noexcept { return m_id; }
    bool inInspector() const noexcept { return m_inInspector; }
    void sync() noexcept;

    /// How tall its content is (all strips are: their rows line up), from the sizes set in the constructor.
    static float ContentHeight(Project &project) noexcept;
    void updateLevel() noexcept;

    /// Where its parts are (global coordinates, in points): the middle of a row (of the first one
    /// of the inserts and sends), and the fader's box. For the Mixer's label column.
    struct Rows { float input, inserts, sends, output, group, automation, pan, values; SkRect fader; };
    Rows rows() const noexcept;

    /// Dragged sideways by its name, icon or an empty spot (like Logic's): the Mixer shows where it
    /// would go (@p done false, with the pointer's x in the window) and moves it there when it's
    /// let go (@p done true). Not set: it isn't dragged (Stereo Out, the Inspector's).
    std::function<void(float x, bool done)> onReorder;

protected:
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    std::shared_ptr<ChannelParams> params() noexcept;
    Session &m_session;
    uint64_t m_id;
    bool m_inInspector;
    bool m_pressed { false }, m_dragging { false };
    bool m_selectOnRelease { false };
    float m_pressX { 0.f };

    IOSlot m_inputSlot { m_session, m_id, true, this };
    InsertSlots m_inserts { m_session, m_id, this, m_inInspector };
    SendSlots m_sends { m_session, m_id, this, m_inInspector };
    IOSlot m_outputSlot { m_session, m_id, false, this };
    GroupSlot m_groupSlot { m_session, m_id, this };
    AutoModeSlot m_autoSlot { m_session, m_id, this };
    TrackIcon m_icon { this };
    CZ::AKContainer m_panBox { YGFlexDirectionRow, false, this };
    Knob m_pan { 38.f, &m_panBox };
    CZ::AKContainer m_values { YGFlexDirectionRow, false, this };
    ValueBox m_gainBox { &m_values };
    ValueBox m_peakBox { &m_values };
    CZ::AKContainer m_faderRow { YGFlexDirectionRow, false, this };
    Fader m_fader { &m_faderRow };
    Meter m_meter { &m_faderRow };
    CZ::AKContainer m_recButtons { YGFlexDirectionRow, false, this }; // Its space is kept on every strip: the rows line up
    Button m_record { "R", &m_recButtons };
    Button m_monitor { "I", &m_recButtons };
    CZ::AKContainer m_buttons { YGFlexDirectionRow, false, this };
    Button m_mute { "M", &m_buttons };
    Button m_solo { "S", &m_buttons };
    StripLabel m_label { m_session, m_id, this };
    CZ::AKSolidColor m_separator { Theme::StripSeparator, this };
};

/**
 * @brief The Mixer's label column, at the left of the strips, like Logic's: the name of each row of
 *        the strips (Input, Audio FX, Sends, Output, Pan, dB), right aligned beside it, and the
 *        faders' scale (6 to ∞ dB) beside the faders.
 *
 * It reads where the rows are from a strip (Stereo Out's, always there), each time it's drawn.
 */
class MixerLabels final : public CZ::AKCanvas
{
public:
    static constexpr float Width { 74.f };
    MixerLabels(const ChannelStrip &reference, CZ::AKNode *parent) noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;

private:
    const ChannelStrip &m_ref;
};

/**
 * @brief The Mixer: a strip per track, scrolled sideways when they don't fit, and the master's
 *        strip always in view at the right.
 */
class MixerView final : public CZ::AKContainer
{
public:
    MixerView(Session &session, CZ::AKNode *parent) noexcept;

    /// The least height that shows its strips whole (the faders don't shrink): never less than MixerMinHeight.
    float minHeight() noexcept;

    /// In a window of its own (see MixerWindow): without its pane bar (the window's title bar names
    /// it), as tall as its parent instead of a set height.
    void setStandalone() noexcept;
    bool standalone() const noexcept { return m_standalone; }

protected:
    void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;
    void layoutEvent(const CZ::CZLayoutEvent &e) override;

private:
    void rebuild() noexcept;
    void applyScroll() noexcept;

    Session &m_session;
    bool m_standalone { false };
    double m_scroll { 0.0 };
    CZ::AKSolidColor m_line { Theme::Divider, this };
    CZ::AKSolidColor m_bar { Theme::PaneBar, this };
    CZ::AKText m_title { "Mixer", &m_bar };
    CZ::AKSolidColor m_barLine { Theme::Divider, this };
    CZ::AKSolidColor m_body { Theme::Strip, this };
    CZ::AKContainer m_clip { YGFlexDirectionRow, true, &m_body };
    CZ::AKContainer m_list { YGFlexDirectionRow, false, &m_clip };
    CZ::AKSolidColor m_masterDivider { Theme::Divider, &m_body };
    ChannelStrip m_master { m_session, 0, &m_body };
    MixerLabels m_labels { m_master, &m_body };        // Moved before the strips
    CZ::AKSolidColor m_labelsDivider { Theme::Divider, &m_body };
    std::vector<std::unique_ptr<ChannelStrip>> m_strips;

    // A strip being dragged to another place (among the tracks', or the auxes')
    ReorderOverlay m_reorder { &m_body };
    float m_reorderGrab { 0.f };
    int reorderGap(uint64_t trackId, float x, int &from, int &count) const noexcept;
    void showReorder(uint64_t trackId, float x) noexcept;
    void endReorder(uint64_t trackId, float x) noexcept;
};

}

#endif
