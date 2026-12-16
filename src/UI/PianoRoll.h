#ifndef LV_PIANOROLL_H
#define LV_PIANOROLL_H

#include <UI/Session.h>
#include <UI/SmartTempoEditor.h>
#include <UI/DrummerEditor.h>
#include <UI/Widgets/Controls.h>
#include <CZ/AK/Nodes/AKContainer.h>
#include <CZ/AK/Nodes/AKSolidColor.h>
#include <CZ/AK/Nodes/AKText.h>
#include <functional>
#include <vector>

namespace LV
{

class PianoRoll;

/**
 * @brief The Piano Roll's local inspector, on its left, like Logic's: the region and its track,
 *        Time Quantize (with its Q button), Strength, Swing and Velocity.
 *
 * Choosing a Time Quantize value quantizes the selected notes (all of the region's if none is
 * selected), as Q does; Velocity changes the selected notes' velocities, keeping their differences.
 */
class NoteInspector final : public CZ::AKCanvas
{
public:
    static constexpr float Width { 182.f };
    NoteInspector(PianoRoll &roll, CZ::AKNode *parent) noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    enum class Part { None, Quantize, QButton, Strength, Swing, Velocity };
    struct Layout { SkRect quantize, qButton, strength, swing, velocity; float strengthLabel, swingLabel, velocityLabel; };
    Layout layoutFor(float width) const noexcept;
    Part partAt(const SkPoint &p) const noexcept;
    void setFromPointer() noexcept;

    PianoRoll &m_roll;
    Part m_dragging { Part::None };
    int m_dragStart { 0 };
};

/**
 * @brief The Piano Roll's keyboard: a key per row of the grid, C3 is MIDI 60 (as in Logic).
 *
 * A press plays the key (louder towards the right, as on Logic's) and selects the notes of its
 * pitch; dragging plays the keys passed over. A drum kit shows its sounds' names instead of keys.
 */
class PianoKeys final : public CZ::AKCanvas
{
public:
    static constexpr float Width { 64.f }, NamesWidth { 112.f };
    PianoKeys(PianoRoll &roll, CZ::AKNode *parent) noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    int keyAt(const SkPoint &p) const noexcept;
    PianoRoll &m_roll;
    int m_playing { -1 };
};

/**
 * @brief The Piano Roll's ruler: bar numbers and ticks on top, and below them the strip of each
 *        region shown, in its color, with its name. A click or drag moves the playhead.
 */
class PianoRuler final : public CZ::AKCanvas
{
public:
    static constexpr float Height { 40.f }, StripHeight { 16.f };
    PianoRuler(PianoRoll &roll, CZ::AKNode *parent) noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    void locate() noexcept;
    PianoRoll &m_roll;
    bool m_dragging { false };
};

/**
 * @brief The notes: a row per key (darker for black keys), the grid, and the notes of the regions
 *        shown, colored by velocity with a line as long as it inside them.
 *
 * Click selects (Shift adds or takes away), dragging an empty place selects what the rectangle
 * touches. A note dragged moves (time and pitch, the selected ones along; Option copies them), its
 * edges change where it starts and ends. A double click or a ⌃ click on an empty place adds a
 * note (drag to set its length). Everything snaps to the grid unless Control is held.
 */
class NoteGrid final : public CZ::AKCanvas
{
public:
    NoteGrid(PianoRoll &roll, CZ::AKNode *parent) noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void pointerLeaveEvent(const CZ::CZPointerLeaveEvent &e) override;

private:
    enum class Part { None, Body, Left, Right };
    enum class Drag { None, Pending, Move, Left, Right, Rubber };

    struct Hit
    {
        uint64_t regionId { 0 };
        size_t index { 0 };
        Part part { Part::None };
    };

    // A note as it was when the drag began
    struct Origin
    {
        uint64_t regionId;
        size_t index;
        int64_t start, length; // Absolute ticks, where it's shown
        int pitch;
        Note note;             // As it was
    };

    Hit hitTest(const SkPoint &p) const noexcept;
    void beginDrag() noexcept;
    void updateDrag() noexcept;
    void endDrag() noexcept;
    void drawHelpTag(SkCanvas &c, const SkSize &size);

    PianoRoll &m_roll;
    Drag m_drag { Drag::None };
    Part m_pressPart { Part::None };
    SkPoint m_press {}, m_pointer {};
    Hit m_grabbed;
    bool m_copy { false }, m_pressWasSelected { false }, m_created { false };
    std::vector<Origin> m_origins;
    std::vector<std::pair<uint64_t, std::vector<bool>>> m_rubberBase; // The selection before a rubber band (Shift adds to it)
    int m_sounding { -1 }; // The key played while a note is dragged
};

/**
 * @brief The Piano Roll, in the bottom of the window (instead of the Mixer): the notes of the
 *        selected MIDI regions (or, if none is selected, of the selected track's) on a grid of
 *        keys over time.
 *
 * [ Piano Roll                                                  F#3   2 3 2 1 ]
 * [ inspector | keys | 1        2        3        4                          ]
 * [           |      | [Region name                    ]                     ]
 * [ Quantize  | C4   |   ▬▬▬▬      ▬▬                                         ]
 * [ Strength  |      |         ▬▬▬▬▬▬                                         ]
 *
 * It has its own zoom and scroll. Its times are ticks from the project's start (the tempo is
 * constant): a region's content starts at its position minus its offset.
 */
class PianoRoll final : public CZ::AKContainer
{
public:
    PianoRoll(Session &session, CZ::AKNode *parent) noexcept;

    Session &session;

    /* ------------------------------------------- View ------------------------------------------ */

    double pxPerTick { 90.0 / double(Ppq) };
    double scrollX { 0.0 }, scrollY { 0.0 }; ///< Points
    float rowHeight { 14.f };

    double tickToX(double tick) const noexcept { return tick * pxPerTick - scrollX; }
    double xToTick(double x) const noexcept { return (x + scrollX) / pxPerTick; }
    float pitchToY(int pitch) const noexcept { return float(double(127 - pitch) * rowHeight - scrollY); }
    int yToPitch(float y) const noexcept { return 127 - int(std::floor((double(y) + scrollY) / rowHeight)); }

    /// Ticks between the grid's finest lines at this zoom (what notes snap to).
    int64_t gridStep() const noexcept;

    /// @p tick on the grid (the closest line, or the line before with @p floor), unless Control is held.
    int64_t snap(double tick, bool floor = false) const noexcept;

    void setScroll(double x, double y) noexcept;
    void setZoom(double pxPerTick, double anchorX) noexcept;

    /// Scrolls to the regions shown: their start, and their notes' pitches (C3 when there are none).
    void reveal() noexcept;

    /* ----------------------------------------- Regions ----------------------------------------- */

    /// The MIDI regions shown (and their track): the selected ones, or the selected track's.
    const std::vector<uint64_t> &regions() const noexcept { return m_regions; }

    /**
     * @brief Link (Logic's Link button, Content): on, the Piano Roll shows what's selected in the
     *        Tracks area; off, it keeps showing the regions it shows, whatever is selected.
     */
    void setLink(bool link) noexcept;
    bool link() const noexcept { return m_link; }
    const Track *track() const noexcept;

    /// Where a region's content starts, in ticks from the project's start.
    double originTick(const Region &region) const noexcept;

    /// The ticks a region spans: its start and end (to where it loops), in ticks.
    double regionStartTick(const Region &region) const noexcept;
    double regionEndTick(const Region &region) const noexcept;

    /// The region shown that holds @p tick, or the last one before it (null: before all of them).
    Region *regionFor(double tick) noexcept;

    /// Makes the regions long enough for their notes (a note added or moved past one's end).
    void fitRegions() noexcept;

    /* --------------------------------------- Groove view --------------------------------------- */

    /**
     * @brief The regions shown are on a track matching the groove track: their notes are shown
     *        where they play (the groove's), and the notes as recorded (the original, kept) are
     *        outlined where they differ.
     */
    bool grooveView() const noexcept;

    /// Editing in the groove view changes where the groove plays the notes (Flex shown, ⌃F); else
    /// their own timing (the original), and the groove places them again.
    bool grooveEdit() const noexcept;

    /// The groove the notes follow (worked out once per change of the project).
    const Project::Groove &groove() const noexcept;

    /// Where a note is shown (and plays): its start in ticks from the project's start, and its length.
    double noteStart(const Region &region, const Note &note) const noexcept;
    int64_t noteLength(const Region &region, const Note &note) const noexcept;

    /// Moves @p note (of @p region) to be shown at @p start (ticks from the project's start) for
    /// @p length: Project::placeNote(). @p pressed: the note before the edit.
    void placeNote(const Region &region, Note &note, const Note &pressed, double start, int64_t length) noexcept;

    /// The groove view's notes edited where the groove plays them go back to where it puts them
    /// (the selected ones, or all of them).
    void resetGrooveTiming() noexcept;
    bool hasGrooveEdits() const noexcept;

    /* ------------------------------------------ Notes ------------------------------------------ */

    int64_t quantize { Ppq / 4 }; ///< Time Quantize, in ticks (0: off)
    bool triplet { false };
    int strength { 100 }, swing { 50 }; ///< Percent
    int64_t lastLength { Ppq / 4 };  ///< Of the notes added: the length of the last one edited
    int lastVelocity { 100 };

    bool hasSelectedNotes() const noexcept;
    void selectAll() noexcept;
    void deleteSelected() noexcept;
    void transpose(int semitones) noexcept;

    /// Quantizes the selected notes (or all of them if none is) to Time Quantize, with Strength and Swing.
    void quantizeNotes() noexcept;

    /// The selected notes' velocity (their average), or -1 if none is selected.
    int selectedVelocity() const noexcept;

    void copyNotes() noexcept;
    void cutNotes() noexcept;
    void pasteNotes() noexcept;
    bool canPaste() const noexcept { return !m_clipboard.empty(); }

    /// What the keyboard and the grid show while the pointer is over them: a pitch and a position.
    void setPointerInfo(int pitch, double tick) noexcept;

    /// Bars, beats, divisions (sixteenths) and ticks, from 1: "2 3 2 1" (a length: from 0).
    std::string formatPosition(double tick, bool length = false) const;

    /// What the Piano Roll's parts draw changed: all of them are drawn again.
    void redrawAll() noexcept;

    /* -------------------------------------------- Tabs ------------------------------------------- */

    /**
     * @brief What the editor pane shows, by its tabs: the Piano Roll, the Smart Tempo Editor or
     *        the Drummer Editor (Logic's). Selecting only audio regions shows the Smart Tempo
     *        Editor, a Drummer region the Drummer Editor (its tab is there while one is
     *        selected), a MIDI region the Piano Roll (while Link is on).
     */
    enum class Tab { PianoRoll, SmartTempo, Drummer };
    void setTab(Tab tab) noexcept;
    Tab tab() const noexcept { return m_tabShown; }
    SmartTempoEditor &smartTempo() noexcept { return m_smartTempo; }

protected:
    void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;
    void layoutEvent(const CZ::CZLayoutEvent &e) override;

private:
    friend class NoteGrid;
    void updateRegions() noexcept;
    void updatePlayhead() noexcept;
    void updateBar() noexcept;
    void updateFlexButton() noexcept;
    void applyKeysWidth() noexcept;

    std::vector<uint64_t> m_regions;
    uint64_t m_trackId { 0 }; // The track of the regions shown
    bool m_link { true };
    int64_t m_caughtAt { -1 }; // Where the playhead was the last time (Catch: moved, it's followed)
    std::vector<std::pair<int64_t, Note>> m_clipboard; // Ticks from the first note copied
    int m_infoPitch { -1 };
    double m_infoTick { -1.0 };
    double m_playheadX { -1e9 };
    bool m_revealPending { true };
    mutable Project::Groove m_groove;
    mutable bool m_grooveDirty { true };

    CZ::AKSolidColor m_line { Theme::Divider, this };
    CZ::AKSolidColor m_bar { Theme::PaneBar, this };
    CZ::AKContainer m_barLeft { YGFlexDirectionRow, false, &m_bar };
    Button m_linkButton { Button::Icon::Link, &m_barLeft };
    Button m_catch { Button::Icon::Catch, &m_barLeft };
    Button m_flex { Button::Icon::Flex, &m_barLeft };
    CZ::AKContainer m_tabs { YGFlexDirectionRow, false, &m_bar };
    Button m_tab { "Piano Roll", &m_tabs };
    Button m_tempoTab { "Smart Tempo", &m_tabs };
    Button m_drummerTab { "Drummer", &m_tabs };
    Tab m_tabShown { Tab::PianoRoll };
    CZ::AKContainer m_barRight { YGFlexDirectionRow, false, &m_bar };
    CZ::AKText m_info { "", &m_barRight };
    CZ::AKSolidColor m_barLine { Theme::Divider, this };
    CZ::AKContainer m_body { YGFlexDirectionRow, false, this };
    NoteInspector m_inspector { *this, &m_body };
    CZ::AKSolidColor m_inspectorLine { Theme::Divider, &m_body };
    CZ::AKContainer m_keysColumn { YGFlexDirectionColumn, true, &m_body };
    CZ::AKSolidColor m_keysCorner { Theme::RulerUpper, &m_keysColumn };
    PianoKeys m_keys { *this, &m_keysColumn };
    CZ::AKSolidColor m_keysLine { Theme::Divider, &m_body };
    CZ::AKContainer m_right { YGFlexDirectionColumn, true, &m_body };
    PianoRuler m_ruler { *this, &m_right };
    NoteGrid m_grid { *this, &m_right };
    CZ::AKSolidColor m_playhead { Theme::Playhead, &m_right };
    SmartTempoEditor m_smartTempo { session, this };
    DrummerEditor m_drummer { session, this };
};

/// The color of a note of @p velocity (1 … 127), as Logic's: violet and blue soft, green and
/// yellow medium, orange and red loud.
SkColor VelocityColor(int velocity) noexcept;

}

#endif
