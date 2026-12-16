#ifndef LV_GLOBALTRACKS_H
#define LV_GLOBALTRACKS_H

#include <UI/Session.h>
#include <CZ/AK/Nodes/AKCanvas.h>
#include <vector>

namespace LV
{

/// A global track shown: which, and where in the global tracks' area.
struct GlobalRow
{
    GlobalLane lane;
    float top, height;
};

/// The global tracks shown, top to bottom (none while they're hidden).
std::vector<GlobalRow> GlobalRows(const Project &project);
/// The height of the global tracks' area (0: hidden).
float GlobalTracksHeight(const Project &project);

/// The menu of the global tracks shown (the headers' shortcut menu and the Global Tracks button's).
void ShowGlobalTracksMenu(Session &session, const CZ::CZInputEvent *event);

/**
 * @brief The global tracks' headers (Logic's), under the track headers' toolbar: each one's name,
 *        a + on the Arrangement track (a section after the last one) and the Marker track (a
 *        marker at the playhead), the tempo at the playhead on the Tempo track. Right click:
 *        which of them are shown.
 */
class GlobalHeaders final : public CZ::AKCanvas
{
public:
    GlobalHeaders(Session &session, CZ::AKNode *parent) noexcept;
    void update() noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;

private:
    SkRect plusRect(const GlobalRow &row, float width) const noexcept;
    Session &m_session;
    double m_tempo { 0.0 };
};

/**
 * @brief The global tracks' lanes, under the ruler (Logic's), along the timeline:
 *
 * - **Arrangement**: the song's sections (Intro, Verse, Chorus…). Click selects one and its
 *   regions; dragged, it moves with everything in it to another section's place (Option: a copy);
 *   its right edge resizes it by bars; double-click renames; right click: names, Delete.
 * - **Marker**: named places. Click goes there; dragged, it moves; double-click renames (on an
 *   empty place: a new one); right click: Rename, Color, Delete.
 * - **Signature**: the time signature and key, and their changes at bars. Right click: add or
 *   change one there, Delete.
 * - **Tempo**: the tempo as a line, a point at each change. A point dragged moves it (and its
 *   tempo); the line dragged up or down changes that tempo; double-click adds a change there.
 */
class GlobalLanes final : public CZ::AKCanvas
{
public:
    GlobalLanes(Session &session, CZ::AKNode *parent) noexcept;
    void update() noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    enum class Drag { None, SectionPending, Section, SectionEdge, Marker, TempoPoint, TempoLine };

    void drawArrangement(SkCanvas &c, const GlobalRow &row, float width);
    void drawMarkers(SkCanvas &c, const GlobalRow &row, float width);
    void drawSignatures(SkCanvas &c, const GlobalRow &row, float width);
    void drawTempo(SkCanvas &c, const GlobalRow &row, float width);

    bool rowAt(float y, GlobalRow &row) const noexcept;
    /// The tempo lane's range (BPM) and its y for a tempo.
    void tempoRange(double &low, double &high) const noexcept;
    float tempoY(double bpm, const GlobalRow &row) const noexcept;
    double yTempo(float y, const GlobalRow &row) const noexcept;
    /// The tick under @p x, on the grid (if snapping).
    int64_t snappedTick(float x) const noexcept;
    /// Where a section dragged to @p x would go: a section's start or the last one's end.
    int64_t sectionDrop(float x) const noexcept;

    void arrangementPress(const CZ::CZPointerButtonEvent &e, const SkPoint &p, bool twice);
    void markerPress(const CZ::CZPointerButtonEvent &e, const SkPoint &p, bool twice);
    void signaturePress(const CZ::CZPointerButtonEvent &e, const SkPoint &p);
    void tempoPress(const CZ::CZPointerButtonEvent &e, const SkPoint &p, const GlobalRow &row, bool twice);

    Session &m_session;
    Drag m_drag { Drag::None };
    uint64_t m_dragId { 0 };
    size_t m_dragIndex { 0 };
    int64_t m_dragTick { 0 };   ///< The tempo segment dragged (its start)
    bool m_pushed { false };
    SkPoint m_press {};
    GlobalRow m_dragRow {};
    double m_rangeLow { 0.0 }, m_rangeHigh { 0.0 }; ///< The tempo lane's range while dragging (kept still)
    int64_t m_dropTick { -1 };  ///< A section dragged: where it would go
};

}

#endif
