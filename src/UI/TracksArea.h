#ifndef LV_TRACKSAREA_H
#define LV_TRACKSAREA_H

#include <UI/Session.h>
#include <UI/GlobalTracks.h>
#include <UI/ToolKind.h>
#include <UI/WaveCache.h>
#include <UI/Widgets/TileLayer.h>
#include <map>
#include <optional>
#include <tuple>
#include <UI/Widgets/Controls.h>
#include <CZ/AK/Nodes/AKContainer.h>
#include <CZ/AK/Nodes/AKSolidColor.h>
#include <CZ/AK/Nodes/AKSubScene.h>
#include <CZ/AK/Nodes/AKText.h>
#include <CZ/AK/Nodes/AKTextInput.h>
#include <CZ/Core/CZLinearAnimation.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <functional>
#include <memory>
#include <vector>

namespace LV
{

/// The bottom edge of a track header: dragged, it resizes the track; double-clicked, it goes back
/// to the default height.
class ResizeGrip final : public CZ::AKCanvas
{
public:
    static constexpr float Height { 6.f };
    explicit ResizeGrip(CZ::AKNode *parent) noexcept;
    std::function<void()> onBegin;
    std::function<void(float dy)> onDrag; ///< How far the pointer is from where the drag began
    std::function<void()> onDoubleClick;  ///< Instead of a drag

protected:
    void draw(SkCanvas &, const SkSize &) override {}
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    bool m_dragging { false };
    float m_startY { 0.f };
};

/// Beside a track's take lanes (an open take folder): the header's color, nothing in it (like Logic's).
class TakeLanesHeader final : public CZ::AKCanvas
{
public:
    TakeLanesHeader(Session &session, uint64_t trackId, CZ::AKNode *parent) noexcept;
    void sync() noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;

private:
    Session &m_session;
    uint64_t m_id;
};

/**
 * @brief The automation controls of a lane's header, while automation is shown (like Logic's).
 *
 * On a track's header (a row under its controls):
 * [ > | Read | Volume              | 0.0 dB ]
 *   the disclosure triangle (its sub-lanes), the mode, what the lane shows, its value now.
 *
 * As the header of a sub-lane (all of it, darker), what the sub-lane shows and its value, with
 * buttons to remove the sub-lane and add one while the pointer is over it.
 *
 * Dragging the value moves the whole curve up or down (the control itself if there's none).
 */
class AutoRow final : public CZ::AKCanvas
{
public:
    static constexpr float Height { 18.f };

    /// @p sub: -1 for the track's lane (the row of its header), else the index of its sub-lane.
    AutoRow(Session &session, uint64_t trackId, int sub, CZ::AKNode *parent) noexcept;

    int sub() const noexcept { return m_sub; }
    uint64_t trackIdOf() const noexcept { return m_id; }

    /// What it shows: its lane's target.
    const AutoTarget *target() const noexcept;

    /// Redraws if the value shown changed (each tick, while playing).
    void update() noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void pointerEnterEvent(const CZ::CZPointerEnterEvent &e) override;
    void pointerLeaveEvent(const CZ::CZPointerLeaveEvent &e) override;

private:
    struct Parts { SkRect chevron, mode, param, power, value, remove, add; };
    Parts parts(const SkSize &size) const noexcept;
    SkIRect world(const SkRect &rect) const noexcept;
    std::string valueText() const;

    Session &m_session;
    uint64_t m_id;
    int m_sub;
    bool m_hover { false };
    bool m_hoverParam { false }; // Its On/Off button shows
    std::string m_shown;

    // A sub-lane's header dragged up or down: it moves among the others
    bool m_reordering { false };
    float m_reorderY { 0.f };

    // Dragging the value
    bool m_trimming { false }, m_trimmed { false };
    float m_trimY { 0.f }, m_trimControl { 0.f };
    std::vector<float> m_trimValues;
};

/// The menu of what an automation lane can show: volume, pan, mute, the sends, and an item per
/// plug-in that opens the menu of its parameters. Those with automation are marked. A track's own
/// lane (@p trackLane) also has Display Off and Cycle Through at the top (like Logic's).
void ShowAutoParamMenu(Session &session, uint64_t trackId, const AutoTarget &current, std::function<void(const AutoTarget &)> pick,
                       const CZ::CZInputEvent *event, bool trackLane = false);

/// The color of an automation curve (gray: it doesn't play).
SkColor AutoColor(const AutoTarget &target, bool plays) noexcept;

/**
 * @brief An audio track header's Flex pop-up menu, beside its name while Flex is shown (Logic's
 *        ⌘F): its mode. Shift-click: every audio track's. (The Track Flex button is with M and S.)
 *
 * [ Audio 1        Monophonic ⌃⌄ ]
 */
class FlexMenu final : public CZ::AKCanvas
{
public:
    static constexpr float Width { 104.f }, Height { 16.f };
    FlexMenu(Session &session, uint64_t trackId, CZ::AKNode *parent) noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;

private:
    Session &m_session;
    uint64_t m_id;
};

/// Logic's Flex pop-up menu: Off, Flex Time's algorithms, Flex Pitch (@p ids: the tracks it sets).
void ShowFlexModeMenu(Session &session, const std::vector<uint64_t> &ids, FlexMode current, const CZ::CZInputEvent *event);

/**
 * @brief The groove track's strip, on the left edge of a track header (Logic's): the groove track
 *        shows a star, the others a Match Groove Track checkbox. Without a groove track, a star
 *        shows under the pointer: a click makes the track the groove track.
 */
class GrooveStrip final : public CZ::AKCanvas
{
public:
    GrooveStrip(Session &session, uint64_t trackId, CZ::AKNode *parent) noexcept;
    static constexpr float Width { 14.f };

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerEnterEvent(const CZ::CZPointerEnterEvent &e) override;
    void pointerLeaveEvent(const CZ::CZPointerLeaveEvent &e) override;

private:
    Session &m_session;
    uint64_t m_id;
    bool m_hover { false };
};

/**
 * @brief Before a track header's icon: a stack's main track has the disclosure arrow that shows or
 *        hides its subtracks (Option-click: every stack's); a subtrack is indented by it.
 */
class StackArrow final : public CZ::AKCanvas
{
public:
    StackArrow(Session &session, uint64_t trackId, CZ::AKNode *parent) noexcept;
    void sync() noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;

private:
    Session &m_session;
    uint64_t m_id;
};

/**
 * @brief A track's header: number, icon, name, Mute and Solo (Record Enable and Input Monitoring
 *        on audio tracks with an input), the volume slider and the pan knob.
 *
 * [ 1 | icon | Audio 1                              ]
 * [   |      | [M][S] [R][I] (====volume====o) (pan) ]
 */
class TrackHeader final : public CZ::AKSolidColor
{
public:
    TrackHeader(Session &session, uint64_t trackId, CZ::AKNode *parent) noexcept;

    uint64_t trackId() const noexcept { return m_id; }

    /// Shows the track's current state (number, name, color, mixer values, selection).
    void sync() noexcept;

    /// Moves the meter inside the volume slider (and blinks R while armed).
    void updateLevel() noexcept;

    /// Replaces the name with a text field to type a new one.
    void rename() noexcept;

    /// Dragged up or down by its name, icon or an empty spot (like Logic's): the Tracks area shows
    /// where it would go (@p done false, with the pointer's height in the window) and moves it
    /// there when it's let go (@p done true).
    std::function<void(float y, bool done)> onReorder;

protected:
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    void endRename(bool apply) noexcept;

    Session &m_session;
    uint64_t m_id;
    bool m_renaming { false };
    bool m_pressed { false }, m_dragging { false };
    bool m_selectOnRelease { false }; // Pressed on one of several selected tracks: a click selects only it
    float m_pressY { 0.f };
    uint64_t m_lastPressMs { 0 };

    CZ::AKContainer m_numberBox { YGFlexDirectionRow, false, this };
    CZ::AKText m_number { "", &m_numberBox };
    StackArrow m_stackArrow { m_session, m_id, this };
    TrackIcon m_icon { this };
    CZ::AKContainer m_column { YGFlexDirectionColumn, false, this };
    CZ::AKContainer m_nameRow { YGFlexDirectionRow, false, &m_column };
    CZ::AKText m_name { "", &m_nameRow };
    CZ::AKTextInput m_nameEdit { "", &m_nameRow };
    FlexMenu m_flexMenu { m_session, m_id, &m_nameRow }; ///< Flex shown: the Flex pop-up (Logic's, beside the name)
    CZ::AKContainer m_controls { YGFlexDirectionRow, false, &m_column };
    Button m_mute { "M", &m_controls };
    Button m_solo { "S", &m_controls };
    Button m_record { "R", &m_controls };
    Button m_monitor { "I", &m_controls };
    Button m_flex { Button::Icon::Flex, &m_controls }; ///< Flex shown: the Track Flex button
    VolumeSlider m_volume { &m_controls };
    Knob m_pan { 24.f, &m_controls };
    AutoRow m_autoRow { m_session, m_id, -1, &m_column };
    CZ::AKSolidColor m_separator { Theme::HeaderSeparator, this };
    GrooveStrip m_groove { m_session, m_id, this };
    ResizeGrip m_grip { this };
    float m_gripStartHeight { 0.f };
};

/**
 * @brief The ruler: bar numbers and the cycle strip on its upper half, tick marks on the lower one.
 *
 * Upper half: a click on the cycle strip turns the cycle on and off, a drag sets its range (or
 * moves one of its ends). Lower half: a click or drag moves the playhead.
 */
class Ruler final : public CZ::AKCanvas
{
public:
    Ruler(Session &session, CZ::AKNode *parent) noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    enum class Drag { None, Playhead, CyclePending, CycleNew, CycleStart, CycleEnd };
    Session &m_session;
    Drag m_drag { Drag::None };
    float m_pressX { 0.f };
    int64_t m_anchor { 0 };
};

/**
 * @brief The workspace: the grid, and every track's regions with their waveforms.
 *
 * With the pointer: click selects (Shift adds), drag moves (to other tracks too; Alt copies), the
 * left and right edges resize, the right edge of the name strip loops. Everything snaps to the grid unless Ctrl is held. Regions never
 * overlap on a track: what a moved region covers is cut away when it's dropped.
 *
 * Drawn in tiles (see TileLayer): scrolling moves them, drawing only those coming into view.
 * What changes as it goes (what's being recorded, the tools' outlines, help tags, files dragged
 * over it) is drawn by an overlay over them.
 */
class Workspace final : public TileLayer
{
public:
    Workspace(Session &session, CZ::AKNode *parent) noexcept;

    /// The content changed: drawn again (the tiles in view and the overlay).
    void redraw() noexcept;

    /// Only what the overlay shows changed.
    void redrawOverlay() noexcept { m_overlay.redraw(); }

    /// The view scrolled or zoomed (Session::onViewChanged): the tiles move, or with another zoom
    /// are drawn again.
    void viewChanged() noexcept;

    /// The index of the track whose lane is at @p y (may be past the last one), -1 above the first.
    int trackAt(float y) const noexcept;

    /// Where files dragged over the window would land (Logic's outline of the regions to come):
    /// @p track is a track's index, or past the last one, a new track below (the first new one, the
    /// second…). Empty: none shown.
    struct DropRegion
    {
        int track { 0 };
        int64_t start { 0 }, length { 0 };
        std::string name;
        SkColor color { Theme::ColorsFull[0] };
    };

    void setDropPreview(std::vector<DropRegion> regions) noexcept;

    /// A lane at a height of the workspace: a track's (sub -1), one of its take lanes (take, from
    /// the top: an open take folder's newest take first) or one of its automation sub-lanes.
    struct Lane
    {
        int track { -1 }, sub { -1 }, take { -1 };
        float top { 0.f }, height { 0.f };
    };

    /// The lane at @p y, if there's a track there.
    bool laneAt(float y, Lane &lane) const noexcept;

    /// The Text tool clicked a region: rename it in place, over @p nameRect (the workspace's coordinates).
    std::function<void(uint64_t regionId, const SkRect &nameRect)> onRenameRegion;

protected:
    void drawTile(SkCanvas &c, const SkRect &rect) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void pointerLeaveEvent(const CZ::CZPointerLeaveEvent &e) override;

private:
    enum class Part { None, Body, Left, Right, Loop };
    enum class Drag { None, Pending, Move, TrimLeft, TrimRight, Loop };

    struct Hit
    {
        uint64_t regionId { 0 };
        int track { -1 };
        Part part { Part::None };
    };

    // A region as it was when the drag began
    struct Origin
    {
        uint64_t id;
        int track;
        int64_t position, offset, length;
    };

    Hit hitTest(const SkPoint &p) noexcept;
    /// A repetition of a looped region is drawn darker, at @p position for @p length (its content
    /// left out with @p content false: a block of repetitions thinner than a pixel each).
    void drawRegion(SkCanvas &c, const Track &track, const Region &region, float laneY, float laneHeight, float width,
                    bool repetition = false, int64_t position = -1, int64_t length = -1, bool content = true);
    /// A MIDI region's notes as played, as dashes (its region drawn from @p x0 to @p x1), between @p top and @p bottom.
    void drawNotes(SkCanvas &c, const Track &track, const Region &region, double x0, double x1, float top, float bottom, SkColor color);
    /// A Drummer region's hits: a row per group of the kit, the fills in their own color.
    void drawDrummer(SkCanvas &c, const Track &track, const Region &region, double x0, double x1, float top, float bottom, bool faded);

    /// What's being recorded on a track: a red region growing with the playhead, with its waveform.
    void drawTake(SkCanvas &c, const Session::Take &take, float laneY, float laneHeight, float width);
    /// A piece of it: @p frames recorded from @p skip on, from @p start to @p end on the timeline
    /// (@p live: the pass going on; else the one before it, still shown).
    void drawTakePass(SkCanvas &c, const Session::Take &take, float laneY, float laneHeight, float width,
                      int64_t start, int64_t skip, int64_t frames, int64_t end, bool live);
    void drawDropPreview(SkCanvas &c, float width);
    std::vector<DropRegion> m_dropPreview;
    WaveCache m_waves; ///< The regions' waveforms, drawn once per zoom and height

    /// What the tiles show of the view's size @p size, as if it were scrolled to them.
    void drawContent(SkCanvas &c, const SkSize &size);
    /// Over the tiles: what changes as it goes.
    void drawOverlay(SkCanvas &c, const SkSize &size);
    /// Whether the overlay shows something (to draw it again when the view scrolls).
    bool overlayActive() const noexcept;

    class Overlay final : public CZ::AKCanvas
    {
    public:
        Overlay(Workspace &workspace) noexcept;
        Workspace &workspace;
        bool drawn { false }; ///< It showed something when last drawn
    protected:
        void draw(SkCanvas &c, const SkSize &size) override;
    };

    Overlay m_overlay { *this };
    double m_tilesZoom { 0.0 }; ///< The zoom the tiles were drawn at
    void beginDrag() noexcept;
    void updateDrag() noexcept;
    void endDrag() noexcept;

    /* Tools (TracksTools.cpp) */

    enum class ToolDrag { None, Pending, Zoom, Marquee, Fade, FadeCurve, Gain, Slip, Rotate, Solo, Scissors };

    /// The tool a press uses now: the Control-click one with ⌃ held (not with Shift too: ⌃⇧ edits
    /// automation curves), else the Left-click one.
    Tool currentTool() const noexcept;
    bool toolPress(const CZ::CZPointerButtonEvent &e, const SkPoint &p, const Hit &hit);
    void toolMove(const SkPoint &p);
    void toolRelease();
    void updateCursor(const SkPoint &p);
    void drawStackOverview(SkCanvas &c, const Track &main, float laneY, float laneHeight, float width);
    void drawToolOverlay(SkCanvas &c, const SkSize &size);
    void drawFades(SkCanvas &c, const Region &region, const SkRect &rect, double x0, double x1);

    /// Logic's help tag: what a drag does, and its values, next to the pointer.
    struct TagInfo
    {
        std::string title;
        std::vector<std::pair<std::string, std::string>> rows;
    };

    void drawHelpTag(SkCanvas &c, const SkSize &size, const TagInfo &tag, const SkPoint &at);
    /// "3 1 1 1" (a position) or "1 0 0 0" (a length, from 0).
    std::string barsText(int64_t frames, bool length) const;

    Tool m_tool { Tool::Pointer };   ///< The tool of the press being handled
    bool m_rightAsLeft { false };    ///< The right button pressed with the Right-click tool: it acts as the left one
    ToolDrag m_toolDrag { ToolDrag::None };
    SkPoint m_toolPress {}, m_toolNow {};
    uint64_t m_toolRegion { 0 };
    int m_toolTrack { -1 };
    std::vector<uint64_t> m_toolIds;  ///< The regions a drag acts on
    std::vector<Region> m_toolOrigins; ///< Them as they were when it started
    int64_t m_toolValue { 0 };         ///< What the drag applied last (frames, ticks)
    float m_toolGain { 0.f };
    bool m_toolAlt { false };
    struct ZoomBack { double pxPerSecond, scrollX; };
    std::vector<ZoomBack> m_zoomBack;  ///< Where the Zoom tool zoomed from (a click goes back)
    int64_t m_soloReturn { 0 };        ///< Where the playhead was before the Solo tool played
    std::optional<TagInfo> m_helpTag;
    SkPoint m_helpAt {};

    /* Take folders (TracksTakes.cpp) */

    /// A take folder's name strip: its disclosure triangle (open, close) and its Take Folder menu's button.
    struct FolderStrip { SkRect triangle, menu; };
    FolderStrip folderStrip(const SkRect &regionRect) const noexcept;
    /// A source's waveform from frame @p from to @p to, its frame 0 at @p x0 (clipped to the view).
    void drawWave(SkCanvas &c, const std::shared_ptr<const Source> &source, double x0, int64_t from, int64_t to, float mid, float amp, SkColor color, float width);
    /// A take folder's body: what it plays, each section's take, lines where they meet.
    void drawComp(SkCanvas &c, const Region &folder, float top, float bottom, SkColor color, float width);
    /// A track's take lanes: each open folder's takes, the parts in its comp in color.
    void drawTakeLanes(SkCanvas &c, const Track &track, float laneBottom, float width);

    /// The take under @p p, in a take lane.
    struct TakeAt
    {
        uint64_t region { 0 }, take { 0 };
        int track { -1 };
        SkRect rect {};  ///< What it shows of it
    };

    bool takeAt(const SkPoint &p, TakeAt &at) const noexcept;
    /// A press on a folder's name strip (its triangle, its menu) or a double click on it.
    bool folderPress(const CZ::CZPointerButtonEvent &e, const SkPoint &p, const Hit &hit, bool twice);
    /// A press on a take lane: Quick Swipe Comping (the Pointer and the Pencil).
    bool takePress(const CZ::CZPointerButtonEvent &e, const SkPoint &p);
    void takeMove(const SkPoint &p);
    void takeRelease();
    void showTakeFolderMenu(uint64_t regionId, const SkRect &below, const CZ::CZInputEvent *event);
    /// The pointer over a take lane (Pointer and Pencil): the text pointer to swipe, the resize
    /// one on a comp section's edges, the arrow on its name strip. False if it isn't over one.
    bool updateCompCursor(const SkPoint &p);

    enum class CompDrag { None, Pending, Swipe, Edge };
    CompDrag m_compDrag { CompDrag::None };
    TakeAt m_compAt;
    int64_t m_compFrom { 0 };              ///< Where the swipe started (timeline)
    std::vector<CompSection> m_compOrigin; ///< What played when it started
    bool m_compPushed { false };           ///< The undo step was pushed (on the first change)
    size_t m_compSection { 0 };            ///< Dragging a section's edge: which (in m_compOrigin)
    bool m_compEnd { false }, m_compAlone { false }; ///< Its end (or start); with Shift, the next one doesn't follow
    SkPoint m_compPress {};
    void compChange() noexcept;            ///< The first change: the undo step

    /* Flex (TracksFlex.cpp) */

    /// What's under the pointer on a region's waveform, for Flex.
    struct FlexAt
    {
        uint64_t region { 0 };
        int track { -1 };
        SkRect wave {};       ///< The region's waveform area (the workspace's coordinates)
        bool upper { false }; ///< In its upper half (one marker made there; three in the lower one)
        int marker { -1 };    ///< A flex marker of its own under it (index in its flexMarkers)
        int quantize { -1 };  ///< A quantize marker under it (index in its quantizeMarkers())
        int note { -1 };      ///< Flex Pitch: a note under it (index in pitchNotes())
        int hotspot { -1 };   ///< … and a hotspot of it (0 … 5: upper left, middle, right, lower left, middle, right)
        int64_t content { 0 }; ///< The content frame under it
        bool pitch { false };  ///< Its track is in Flex Pitch
    };

    /// Whether a track's regions show Flex (the Flex view, its Flex on), or the Flex tool is dragging on it.
    bool flexShown(const Track &track) const noexcept;
    /// What's under @p p for Flex: false if it isn't over a flexed region's waveform (@p tool: the
    /// Flex tool, on any audio region).
    bool flexAt(const SkPoint &p, FlexAt &at, bool tool) const;
    /// A flexed region's waveform, as it plays (false: it plays as recorded, not drawn).
    bool drawFlexWave(SkCanvas &c, const Track &track, const Region &r, double x0d, float top, float bottom, SkColor color, float width);
    /// Its transients, flex and quantize markers, or its Flex Pitch notes.
    void drawFlex(SkCanvas &c, const Track &track, const Region &r, double x0d, float top, float bottom, SkColor color, float width);
    void drawFlexPitch(SkCanvas &c, const Track &track, const Region &r, double x0d, float top, float bottom, SkColor color, float width);
    /// The pointer's ghost markers, where a click would make them.
    void drawFlexOverlay(SkCanvas &c, const SkSize &size);
    bool flexPress(const CZ::CZPointerButtonEvent &e, const SkPoint &p, bool twice);
    void flexMove(const SkPoint &p);
    void flexRelease();
    /// The pointer over a region's waveform in the Flex view: false if it isn't.
    bool updateFlexCursor(const SkPoint &p);
    void showFlexMarkerMenu(uint64_t regionId, int marker, const CZ::CZInputEvent *event);
    /// The flex markers of a region moved: marker @p index to content frame @p dst (@p slide:
    /// Option, the audio stays where it is). Neighbours crossed jump to the next transient.
    std::vector<FlexMarker> movedMarkers(const Track &track, const Region &r, int index, int64_t dst, bool slide) const;

    enum class FlexDrag { None, Marker, Note, Hotspot };
    FlexDrag m_flexDrag { FlexDrag::None };
    uint64_t m_flexRegion { 0 };       ///< What's dragged, and whose stretching is shaded
    int m_flexIndex { -1 };            ///< The marker or note dragged
    int m_flexHot { -1 };              ///< The hotspot dragged
    bool m_flexSlide { false }, m_flexMoved { false }, m_flexTool { false };
    SkPoint m_flexPress {};
    double m_flexGrab { 0.0 };         ///< The pointer's distance to the marker grabbed (frames)
    int64_t m_flexSrc { -1 };          ///< The source frame of the marker grabbed (its sides are shaded)
    Project::Groove m_paintGroove;     ///< The groove track's, while the content is drawn (none: nothing matches it)
    std::vector<FlexMarker> m_flexOrigin;
    std::vector<FlexNote> m_flexNotes;
    std::vector<float> m_flexGhost;    ///< Where the hover's ghost markers are (x)
    SkRect m_flexGhostWave {};

    /* Automation (TracksAutomation.cpp) */

    struct AutoHit
    {
        Lane lane;
        AutoTarget target;
        int point { -1 };    ///< A point under the pointer
        int segment { -1 };  ///< The segment under the pointer (from this point to the next), on its line
        bool onLine { false };
    };

    enum class AutoDrag { None, PendingPoint, PendingLine, PendingRange, Points, Segment, Bend, Range, Draw };

    /// What an automation lane shows at a height: none on a track's lane above its regions' bodies
    /// (the name strip edits the regions) or while automation isn't shown.
    bool autoLaneAt(const SkPoint &p, AutoHit &hit) const noexcept;
    void autoHitTest(const SkPoint &p, AutoHit &hit) const;
    const AutoTarget *laneTarget(const Track &track, int sub) const noexcept;
    float valueY(float value, const Lane &lane) const noexcept;
    float yValue(float y, const Lane &lane) const noexcept;
    /// The points a lane draws: its own, and what's being written over them.
    std::vector<AutoPoint> displayPoints(const Track &track, const AutoTarget &target) const;
    void drawAutomation(SkCanvas &c, const Track &track, const AutoTarget &target, const Lane &lane, float width, bool ghosts);
    void drawAutoHelpTag(SkCanvas &c, const SkSize &size);
    bool autoPress(const CZ::CZPointerButtonEvent &e, const SkPoint &p);
    void autoMove(const SkPoint &p);
    void autoRelease();
    float quantize(const Track &track, const AutoTarget &target, float value) const;

    AutoDrag m_autoDrag { AutoDrag::None };
    uint64_t m_autoTrack { 0 };
    AutoTarget m_autoTarget;
    Lane m_autoLane;
    SkPoint m_autoPress {};
    int m_autoGrab { -1 };          ///< The point grabbed, or the segment
    struct AutoOrigin { size_t index; int64_t frame; float value; };
    std::vector<AutoOrigin> m_autoOrigins;
    std::vector<bool> m_autoWasSelected; ///< Range selection with Shift: what was selected before
    float m_bendOrigin { 0.f };
    bool m_forceBend { false };     ///< The Automation Curve tool: a drag on the line bends it
    int64_t m_drawLast { 0 };       ///< The Pencil drawing automation: where its last point went
    int64_t m_rangeFrom { 0 }, m_rangeTo { 0 };
    // Hover: the point under the pointer (a line down the lane through it)
    uint64_t m_hoverTrack { 0 };
    AutoTarget m_hoverTarget;
    int m_hoverPoint { -1 };
    Lane m_hoverLane;

    Session &m_session;
    Drag m_drag { Drag::None };
    Part m_pressPart { Part::None };
    SkPoint m_press {};
    uint64_t m_grabbed { 0 };
    bool m_pressWasSelected { false }, m_copy { false };
    /// The Loop pointer (a circular arrow) as the cursor, or back to the node's shape. The standard
    /// cursor shapes have none like it: it's an image (MApp::setCursorImage()).
    void showLoopPointer(bool show) noexcept;
    bool m_loopPointerShown { false };
    bool m_toolCursorShown { false };
    std::vector<Origin> m_origins;
};

/// The playhead: its head on the lower half of the ruler and a line down the workspace.
class PlayheadMarker final : public CZ::AKCanvas
{
public:
    static constexpr float Width { 17.f };
    explicit PlayheadMarker(CZ::AKNode *parent) noexcept;

    /// Red while recording (like Logic's).
    void setRecording(bool recording) noexcept { if (recording != m_recording) { m_recording = recording; redraw(); } }

protected:
    void draw(SkCanvas &c, const SkSize &size) override;

private:
    bool m_recording { false };
};

/**
 * @brief A Tool menu button of the Tracks area's bar (Logic's two, at its right): the tool's icon and
 *        an arrow. A click opens the menu below it.
 */
class ToolButton final : public CZ::AKCanvas
{
public:
    ToolButton(Session &session, ToolSlot slot, CZ::AKNode *parent) noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerEnterEvent(const CZ::CZPointerEnterEvent &e) override;
    void pointerLeaveEvent(const CZ::CZPointerLeaveEvent &e) override;

private:
    Session &m_session;
    ToolSlot m_slot;
    bool m_hover { false };
};

/**
 * @brief The Tracks area: its bar (snap, zoom), the track headers on the left and, on the right,
 *        the ruler over the workspace, with the playhead across both.
 *
 * [ (auto) Snap                                   - zoom + ]
 * [ +            | 1     2     3     4     5     6        ]
 * [ 1 Audio 1    | [region~~~~~~]   [region~~~]           ]
 * [ 2 Audio 2    |        [region~~~~~~~~~~~~]            ]
 */
class TracksArea final : public CZ::AKContainer
{
public:
    TracksArea(Session &session, CZ::AKNode *parent) noexcept;

    /// The workspace's rect in the window, to place what's dropped on it.
    SkIRect workspaceRect() const noexcept { return m_workspace.worldRect(); }
    Workspace &workspace() noexcept { return m_workspace; }

    /// Starts renaming the selected track.
    void renameSelectedTrack() noexcept;

    /// Scrolls so the playhead is in view.
    void revealPlayhead() noexcept;

protected:
    bool event(const CZ::CZEvent &e) noexcept override; // Touchpad pinches
    void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;
    void layoutEvent(const CZ::CZLayoutEvent &e) override;

private:
    void rebuildHeaders() noexcept;
    void syncHeaders() noexcept;
    void applyScroll() noexcept;
    /// Only the headers in view are in the list (and a margin, and the one being edited or
    /// dragged): with many tracks, scrolling lays out and renders a handful, not all of them.
    void updateVisibleHeaders() noexcept;
    void updatePlayhead() noexcept;
    int64_t m_caughtAt { -1 }; // Where the playhead was the last time (Catch: moved, it's followed)

    /*
     * Kinetic scrolling, per axis (0: along the timeline, 1: across the tracks), like AKScroll's:
     * the fingers move the view 1:1 and, once lifted, it keeps going and slows down; a wheel step
     * glides to where it leads. No rubber band: the view just stops at its ends.
     */
    struct Axis
    {
        enum class Phase { Idle, Tracking, Momentum, Wheel };
        Phase phase { Phase::Idle };
        double vel { 0.0 };         // Points per ms
        double wheelTarget { 0.0 };
        uint64_t lastEventUs { 0 };
    };

    void scrollAxis(int axis, double delta, CZ::CZPointerScrollEvent::Source source, bool stop) noexcept;
    void glide() noexcept;
    void stopGliding() noexcept;
    double scroll(int axis) const noexcept { return axis == 0 ? m_session.scrollX : m_session.scrollY; }
    double pointerX() const noexcept;
    bool pointerInside() const noexcept;
    void scaleTrackHeights(double delta) noexcept;

    // Ctrl + vertical scrolling: every track's height scaled from what it was when it began
    struct HeightScaling
    {
        std::map<uint64_t, float> base;
        double factor { 1.0 };
        uint64_t lastUs { 0 };
    } m_heightScaling;

    Axis m_axes[2];
    CZ::CZLinearAnimation m_glider;
    uint64_t m_lastGlideUs { 0 };
    double m_glided[2] { 0.0, 0.0 }; // Where gliding left the view (it stops if something else moved it)
    double m_pinchScale { 0.0 }; // The one of the pinch under way's last update (0: none)

    Session &m_session;

    // Bar
    CZ::AKSolidColor m_bar { Theme::PaneBar, this };
    Button m_autoButton { Button::Icon::Automation, &m_bar };
    Button m_flexButton { Button::Icon::Flex, &m_bar };
    Button m_catch { Button::Icon::Catch, &m_bar };
    Button m_snap { "Snap", &m_bar };
    ToolButton m_leftTool { m_session, ToolSlot::Left, &m_bar };
    ToolButton m_cmdTool { m_session, ToolSlot::Command, &m_bar };
    ToolButton m_rightTool { m_session, ToolSlot::Right, &m_bar }; ///< Shown when the right button is assignable to a tool
    CZ::AKContainer m_barSpacer { YGFlexDirectionRow, false, &m_bar };
    CZ::AKText m_zoomLabel { "Zoom", &m_bar };
    Button m_zoomOut { "−", &m_bar };
    Button m_zoomIn { "+", &m_bar };
    CZ::AKSolidColor m_barLine { Theme::Divider, this };

    CZ::AKContainer m_body { YGFlexDirectionRow, false, this };

    // Left: the header toolbar over the headers
    CZ::AKSolidColor m_left { Theme::Header, &m_body };
    CZ::AKSolidColor m_headerToolbar { Theme::HeaderToolbar, &m_left };
    Button m_add { Button::Icon::Plus, &m_headerToolbar };
    CZ::AKContainer m_headerSpacer { YGFlexDirectionRow, false, &m_headerToolbar };
    Button m_globalButton { Button::Icon::GlobalTracks, &m_headerToolbar }; ///< Logic's Global Tracks button (right click: which)
    GlobalHeaders m_globalHeaders { m_session, &m_left };
    CZ::AKContainer m_headersClip { YGFlexDirectionColumn, true, &m_left };
    CZ::AKContainer m_headersList { YGFlexDirectionColumn, false, &m_headersClip };
    /// Where the rows out of view wait, hidden (not detached: the scroll events of the header under
    /// the pointer, which AK keeps sending to it until the pointer moves, still reach the Tracks area)
    CZ::AKContainer m_headersParked { YGFlexDirectionColumn, false, &m_left };
    std::vector<std::unique_ptr<CZ::AKSubScene>> m_headerScenes; // Declared before the headers: destroyed after them
    std::vector<std::unique_ptr<TrackHeader>> m_headers;
    std::vector<std::unique_ptr<AutoRow>> m_subHeaders; ///< The headers of the tracks' automation sub-lanes
    std::vector<std::tuple<uint64_t, size_t, bool>> m_headersShown; ///< Each track, its sub-lanes shown and whether it has take lanes, as the headers were made
    std::vector<std::unique_ptr<TakeLanesHeader>> m_takeHeaders;
    std::vector<std::vector<CZ::AKNode*>> m_trackRows; ///< Each track's header, take lanes header and sub-lane headers, in order
    size_t m_rowsFrom { 0 }, m_rowsTo { 0 };            ///< The tracks whose rows are in the list

    CZ::AKSolidColor m_divider { Theme::Divider, &m_body };

    // Right: the ruler over the workspace, the playhead over both
    CZ::AKContainer m_right { YGFlexDirectionColumn, true, &m_body };
    Ruler m_ruler { m_session, &m_right };
    GlobalLanes m_globalLanes { m_session, &m_right };
    double m_rulerX { -1.0 }, m_rulerZoom { -1.0 }; ///< The view the ruler was drawn for
    Workspace m_workspace { m_session, &m_right };
    PlayheadMarker m_playhead { &m_right };
    double m_playheadX { -1e9 };
    bool m_hadTakes { false }; // Redraw once more after a recording ends

    // The Text tool renames a region in place
    CZ::AKTextInput m_regionName { "", &m_right };
    uint64_t m_renamedRegion { 0 };
    void endRegionRename(bool apply) noexcept;

    // A track header being dragged to another place
    ReorderOverlay m_reorder { this };
    /// What a header drag moves: the selected tracks if it's one of them, else just it.
    std::vector<uint64_t> reorderIds(uint64_t trackId) const;
    float m_reorderGrab { 0.f }; // Where in the header it was taken
    int reorderGap(float y) const noexcept;
    void showReorder(uint64_t trackId, float y) noexcept;
    void endReorder(uint64_t trackId, float y) noexcept;
};

}

#endif
