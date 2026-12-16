#include <UI/GlobalTracks.h>
#include <UI/QuickHelp.h>
#include <UI/Theme.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkPath.h>
#include <CZ/skia/core/SkRRect.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace CZ;

namespace LV
{

using namespace Theme;

static constexpr SkColor GlobalHeaderBg { 0xFF4C4C4C }, GlobalLaneBg { 0xFF2A2A2A }, GlobalLine { 0xFF222222 };
static constexpr SkColor MarkerGray { 0xFF8E8E8E }, TempoColor { 0xFF4FC3A1 }, SignatureColor { 0xFFD7D7D7 };

static constexpr struct { GlobalLane lane; float height; const char *name; } Lanes[] {
    { LaneArrangement, 26.f, "Arrangement" },
    { LaneMarker, 22.f, "Marker" },
    { LaneSignature, 22.f, "Signature" },
    { LaneTempo, 64.f, "Tempo" },
};

std::vector<GlobalRow> GlobalRows(const Project &p)
{
    std::vector<GlobalRow> rows;

    if (!p.globalTracksShown())
        return rows;

    float y { 0.f };

    for (const auto &l : Lanes)
        if (p.globalLaneShown(l.lane))
        {
            rows.push_back({ l.lane, y, l.height });
            y += l.height;
        }

    return rows;
}

float GlobalTracksHeight(const Project &p)
{
    const auto rows { GlobalRows(p) };
    return rows.empty() ? 0.f : rows.back().top + rows.back().height + 1.f; // And the line under them
}

static const char *LaneName(GlobalLane lane) noexcept
{
    for (const auto &l : Lanes)
        if (l.lane == lane)
            return l.name;

    return "";
}

void ShowGlobalTracksMenu(Session &s, const CZInputEvent *event)
{
    if (!s.showMenu)
        return;

    Project &p { s.project };
    std::vector<MenuItem> items;
    items.push_back({ p.globalTracksShown() ? "Hide Global Tracks" : "Show Global Tracks", [&p]{ p.setGlobalTracksShown(!p.globalTracksShown()); } });
    items.push_back({});

    for (const auto &l : Lanes)
    {
        const GlobalLane lane { l.lane };
        items.push_back({ std::string(l.name) + " Track", [&p, lane]{
            p.setGlobalLaneShown(lane, !p.globalLaneShown(lane));
            p.setGlobalTracksShown(true);
        }, true, p.globalLaneShown(lane) });
    }

    s.showMenu(items, event);
}

/* ------------------------------------------ Headers ------------------------------------------ */

GlobalHeaders::GlobalHeaders(Session &s, AKNode *parent) noexcept : AKCanvas(parent), m_session(s)
{
    layout().setFlexShrink(0.f);
    s.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Global | Project::Layout | Project::Tempo))
            update();
    });
    s.onTick.subscribe(this, [this]{
        // The tempo at the playhead
        if (visible() && m_session.project.globalLaneShown(LaneTempo))
            if (const double tempo { m_session.project.tempoAt(m_session.playhead()) }; tempo != m_tempo)
            {
                m_tempo = tempo;
                redraw();
            }
    });
    QuickHelp::Set(this, "Global Tracks", "The Arrangement, Marker, Signature and Tempo tracks: what the whole song has, over every track. "
                   "+ adds a section after the last one (Arrangement) or a marker at the playhead (Marker). Right click chooses which are shown. (⌥G)");
    update();
}

void GlobalHeaders::update() noexcept
{
    const float height { GlobalTracksHeight(m_session.project) };
    setVisible(height > 0.f);

    if (layout().height().value != height)
        layout().setHeight(height);

    redraw();
}

SkRect GlobalHeaders::plusRect(const GlobalRow &row, float width) const noexcept
{
    return SkRect::MakeXYWH(width - 30.f, row.top + (row.height - 16.f) * 0.5f, 20.f, 16.f);
}

void GlobalHeaders::draw(SkCanvas &c, const SkSize &s)
{
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), GlobalHeaderBg);
    setOpaque();
    const SkFont font { Font(11.5f, Weight::Medium) }, value { Font(11.f) };

    for (const GlobalRow &row : GlobalRows(m_session.project))
    {
        DrawText(c, LaneName(row.lane), 12.f, CenterBaseline(font, row.top, row.height), font, Text);
        FillRect(c, SkRect::MakeXYWH(0.f, row.top + row.height - 1.f, s.width(), 1.f), GlobalLine);

        if (row.lane == LaneArrangement || row.lane == LaneMarker)
        {
            const SkRect plus { plusRect(row, s.width()) };
            DrawPlate(c, plus, HeaderToolbarButton, 4.f);
            SkPaint pen;
            pen.setAntiAlias(true);
            pen.setColor(Text);
            pen.setStrokeWidth(1.5f);
            pen.setStrokeCap(SkPaint::kRound_Cap);
            c.drawLine(plus.centerX() - 4.f, plus.centerY(), plus.centerX() + 4.f, plus.centerY(), pen);
            c.drawLine(plus.centerX(), plus.centerY() - 4.f, plus.centerX(), plus.centerY() + 4.f, pen);
        }
        else if (row.lane == LaneTempo)
        {
            char text[32];
            std::snprintf(text, sizeof(text), "%.2f bpm", m_session.project.tempoAt(m_session.playhead()));
            DrawText(c, text, s.width() - 12.f, CenterBaseline(value, row.top, 22.f), value, TextSecondary, Align::Right);
        }
    }

    FillRect(c, SkRect::MakeXYWH(0.f, s.height() - 1.f, s.width(), 1.f), Divider);
}

void GlobalHeaders::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (!e.pressed)
        return;

    m_session.onEndEditing.notify();

    if (e.button == BTN_RIGHT)
    {
        m_session.menuBelow = SkIRect::MakeEmpty();
        ShowGlobalTracksMenu(m_session, &e);
        return;
    }

    if (e.button != BTN_LEFT)
        return;

    const SkPoint p { pointerPos() };
    Project &project { m_session.project };

    for (const GlobalRow &row : GlobalRows(project))
        if (plusRect(row, size().width()).makeOutset(3.f, 3.f).contains(p.x(), p.y()))
        {
            if (row.lane == LaneArrangement)
                project.addSection();
            else if (row.lane == LaneMarker)
            {
                // At the bar nearest the playhead (Logic's Create Marker rounds to it)
                const int64_t tick { project.framesToTicks(m_session.playhead()) };
                const TimeMap &map { project.timeMap() };
                const int64_t bar { map.barAt(double(tick)) };
                const int64_t a { map.barTick(bar) }, b { map.barTick(bar + 1) };
                project.addMarker(tick - a <= b - tick ? a : b);
            }
        }
}

/* ------------------------------------------- Lanes ------------------------------------------- */

GlobalLanes::GlobalLanes(Session &s, AKNode *parent) noexcept : AKCanvas(parent), m_session(s)
{
    layout().setFlexShrink(0.f);
    s.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Global | Project::Layout | Project::Tempo | Project::Regions | Project::Selection | Project::Cycle))
            update();
    });
    s.onViewChanged.subscribe(this, [this]{ redraw(); });
    QuickHelp::Set(this, "Global Tracks",
                   "Arrangement: the song's sections; drag one to move it with everything in it (Option: copy), its right edge to resize it. "
                   "Marker: click goes there, drag moves, double-click renames or adds. Signature: right click adds or changes a time or key "
                   "signature. Tempo: drag the line up or down, drag a point, double-click adds a tempo change.");
    update();
}

void GlobalLanes::update() noexcept
{
    const float height { GlobalTracksHeight(m_session.project) };
    setVisible(height > 0.f);

    if (layout().height().value != height)
        layout().setHeight(height);

    redraw();
}

bool GlobalLanes::rowAt(float y, GlobalRow &out) const noexcept
{
    for (const GlobalRow &row : GlobalRows(m_session.project))
        if (y >= row.top && y < row.top + row.height)
        {
            out = row;
            return true;
        }

    return false;
}

int64_t GlobalLanes::snappedTick(float x) const noexcept
{
    const Project &p { m_session.project };
    return std::max<int64_t>(0, p.framesToTicks(m_session.snapFrame(std::max<int64_t>(0, m_session.xToFrame(x)))));
}

void GlobalLanes::draw(SkCanvas &c, const SkSize &s)
{
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), GlobalLaneBg);
    setOpaque();

    for (const GlobalRow &row : GlobalRows(m_session.project))
    {
        c.save();
        c.clipRect(SkRect::MakeXYWH(0.f, row.top, s.width(), row.height));

        switch (row.lane)
        {
        case LaneArrangement: drawArrangement(c, row, s.width()); break;
        case LaneMarker: drawMarkers(c, row, s.width()); break;
        case LaneSignature: drawSignatures(c, row, s.width()); break;
        case LaneTempo: drawTempo(c, row, s.width()); break;
        }

        c.restore();
        FillRect(c, SkRect::MakeXYWH(0.f, row.top + row.height - 1.f, s.width(), 1.f), GlobalLine);
    }

    FillRect(c, SkRect::MakeXYWH(0.f, s.height() - 1.f, s.width(), 1.f), Divider);
}

void GlobalLanes::drawArrangement(SkCanvas &c, const GlobalRow &row, float width)
{
    const Project &p { m_session.project };
    const SkFont font { Font(11.f, Weight::Semibold) };

    for (const Section &x : p.state().arrangement)
    {
        const float x0 { float(m_session.frameToX(p.ticksToFrames(x.tick))) }, x1 { float(m_session.frameToX(p.ticksToFrames(x.tick + x.length))) };

        if (x1 < 0.f || x0 > width)
            continue;

        const bool dragged { m_drag == Drag::Section && m_dragId == x.id };
        const SkRect r { SkRect::MakeLTRB(x0 + 1.f, row.top + 3.f, x1 - 1.f, row.top + row.height - 4.f) };
        const SkColor color { ColorsFull[x.color % ColorCount] };
        FillRRect(c, r, 4.f, dragged ? Mix(color, GlobalLaneBg, 0.5f) : color);

        if (x.selected)
        {
            SkPaint border;
            border.setAntiAlias(true);
            border.setStyle(SkPaint::kStroke_Style);
            border.setStrokeWidth(1.5f);
            border.setColor(0xFFFFFFFF);
            c.drawRRect(SkRRect::MakeRectXY(r.makeInset(0.75f, 0.75f), 3.5f, 3.5f), border);
        }

        DrawText(c, Elide(x.name, font, std::max(0.f, r.width() - 12.f)), std::max(r.left(), 0.f) + 6.f,
                 CenterBaseline(font, r.top(), r.height()), font, 0xFF161616);
    }

    // Where a section dragged would go
    if (m_drag == Drag::Section && m_dropTick >= 0)
    {
        const float x { float(m_session.frameToX(p.ticksToFrames(m_dropTick))) };
        FillRect(c, SkRect::MakeXYWH(x - 1.f, row.top + 1.f, 3.f, row.height - 2.f), 0xFFFFFFFF);
    }
}

void GlobalLanes::drawMarkers(SkCanvas &c, const GlobalRow &row, float width)
{
    const Project &p { m_session.project };
    const SkFont font { Font(11.f, Weight::Medium) };

    for (const Marker &m : p.state().markers)
    {
        const float x0 { float(m_session.frameToX(p.ticksToFrames(m.tick))) }, x1 { float(m_session.frameToX(p.ticksToFrames(p.markerEnd(m)))) };

        if (x1 < 0.f || x0 > width)
            continue;

        const SkColor color { m.color >= 0 ? ColorsFull[m.color % ColorCount] : MarkerGray };
        const SkRect r { SkRect::MakeLTRB(x0, row.top + 2.f, x1 - 1.f, row.top + row.height - 3.f) };
        FillRRect(c, r, 3.f, Mix(color, GlobalLaneBg, 0.45f));
        FillRect(c, SkRect::MakeXYWH(x0, row.top + 2.f, 2.f, row.height - 5.f), color);
        DrawText(c, Elide(m.name, font, std::max(0.f, r.width() - 10.f)), std::max(x0, 0.f) + 6.f, CenterBaseline(font, r.top(), r.height()), font, Text);
    }
}

void GlobalLanes::drawSignatures(SkCanvas &c, const GlobalRow &row, float width)
{
    const Project &p { m_session.project };
    const auto &st { p.state() };
    const SkFont font { Font(11.f, Weight::Medium) }, key { Font(11.f) };

    // Each bar with a change: its time signature and key (bar 1: the project's)
    std::vector<int64_t> bars { 0 };

    for (const SignatureChange &c2 : st.signatureChanges)
        bars.push_back(c2.bar);

    for (const KeyChange &k : st.keyChanges)
        bars.push_back(k.bar);

    std::sort(bars.begin(), bars.end());
    bars.erase(std::unique(bars.begin(), bars.end()), bars.end());

    for (const int64_t bar : bars)
    {
        const float x { float(m_session.frameToX(p.barFrame(bar))) };

        if (x > width)
            break;

        std::string text;
        int num, den;
        p.timeMap().signatureOf(bar, num, den);
        const bool sigHere { bar == 0 || std::any_of(st.signatureChanges.begin(), st.signatureChanges.end(), [bar](const SignatureChange &x){ return x.bar == bar; }) };
        const bool keyHere { bar == 0 || std::any_of(st.keyChanges.begin(), st.keyChanges.end(), [bar](const KeyChange &x){ return x.bar == bar; }) };
        FillRect(c, SkRect::MakeXYWH(x, row.top + 3.f, 1.f, row.height - 6.f), SignatureColor);
        float tx { x + 5.f };

        if (sigHere)
            tx += DrawText(c, std::to_string(num) + "/" + std::to_string(den), tx, CenterBaseline(font, row.top, row.height), font, SignatureColor) + 8.f;

        if (keyHere)
        {
            int root;
            bool minor;
            p.keyAt(bar, root, minor);
            DrawText(c, Project::KeyName(root, minor), tx, CenterBaseline(key, row.top, row.height), key, TextSecondary);
        }
    }
}

void GlobalLanes::tempoRange(double &low, double &high) const noexcept
{
    if (m_drag == Drag::TempoPoint || m_drag == Drag::TempoLine)
    {
        low = m_rangeLow;
        high = m_rangeHigh;
        return;
    }

    const auto &st { m_session.project.state() };
    low = high = st.tempo;

    for (const TempoChange &c : st.tempoChanges)
    {
        low = std::min(low, c.bpm);
        high = std::max(high, c.bpm);
    }

    // Round tens around them, 40 BPM at least
    low = std::max(10.0, std::floor((low - 10.0) / 10.0) * 10.0);
    high = std::ceil((high + 10.0) / 10.0) * 10.0;

    if (high - low < 40.0)
        high = low + 40.0;
}

float GlobalLanes::tempoY(double bpm, const GlobalRow &row) const noexcept
{
    double low, high;
    tempoRange(low, high);
    const double t { std::clamp((bpm - low) / (high - low), 0.0, 1.0) };
    return row.top + row.height - 6.f - float(t) * (row.height - 12.f);
}

double GlobalLanes::yTempo(float y, const GlobalRow &row) const noexcept
{
    double low, high;
    tempoRange(low, high);
    const double t { double(row.top + row.height - 6.f - y) / double(row.height - 12.f) };
    return std::clamp(low + t * (high - low), 20.0, 400.0);
}

void GlobalLanes::drawTempo(SkCanvas &c, const GlobalRow &row, float width)
{
    const Project &p { m_session.project };
    const auto &st { p.state() };
    double low, high;
    tempoRange(low, high);

    // Guide lines and their tempos
    const SkFont small { Font(9.5f) }, label { Font(10.5f, Weight::Medium) };

    for (const double bpm : { low, (low + high) * 0.5, high })
    {
        const float y { tempoY(bpm, row) };
        FillRect(c, SkRect::MakeXYWH(0.f, y, width, 1.f), 0xFF333333);
        DrawText(c, std::to_string(int(std::lround(bpm))), width - 4.f, y + (bpm == high ? 10.f : -2.f), small, TextTertiary, Align::Right);
    }

    // The tempo: a step at each change, a point on each
    SkPaint line;
    line.setAntiAlias(true);
    line.setColor(TempoColor);
    line.setStrokeWidth(1.6f);
    line.setStyle(SkPaint::kStroke_Style);
    SkPathBuilder path;
    float lastY { tempoY(st.tempo, row) };
    path.moveTo(-10.f, lastY);
    std::vector<std::pair<SkPoint, double>> points { { { float(m_session.frameToX(0)), lastY }, st.tempo } };

    for (const TempoChange &ch : st.tempoChanges)
    {
        const float x { float(m_session.frameToX(p.ticksToFrames(ch.tick))) }, y { tempoY(ch.bpm, row) };
        path.lineTo(x, lastY);
        path.lineTo(x, y);
        lastY = y;
        points.push_back({ { x, y }, ch.bpm });
    }

    path.lineTo(width + 10.f, lastY);
    c.drawPath(path.detach(), line);

    SkPaint dot;
    dot.setAntiAlias(true);

    for (size_t i = 0; i < points.size(); i++)
    {
        const auto &[pt, bpm] { points[i] };

        if (pt.x() < -60.f || pt.x() > width + 4.f)
            continue;

        dot.setColor(TempoColor);
        c.drawCircle(pt.x(), pt.y(), 3.5f, dot);
        dot.setColor(GlobalLaneBg);
        c.drawCircle(pt.x(), pt.y(), 1.5f, dot);

        // Its tempo beside it (unless the next point is too close)
        const float nextX { i + 1 < points.size() ? points[i + 1].first.x() : width + 100.f };

        if (nextX - pt.x() > 50.f)
        {
            char text[24];
            std::snprintf(text, sizeof(text), "%.2f", bpm);
            DrawText(c, text, pt.x() + 6.f, pt.y() + (pt.y() - row.top > 16.f ? -4.f : 13.f), label, Text);
        }
    }
}

int64_t GlobalLanes::sectionDrop(float x) const noexcept
{
    const Project &p { m_session.project };
    const auto &list { p.state().arrangement };
    int64_t best { -1 };
    float bestDistance { 1e9f };

    const auto consider { [&](int64_t tick) {
        const float d { std::abs(float(m_session.frameToX(p.ticksToFrames(tick))) - x) };

        if (d < bestDistance)
        {
            bestDistance = d;
            best = tick;
        }
    } };

    for (const Section &s : list)
        consider(s.tick);

    if (!list.empty())
        consider(list.back().tick + list.back().length);

    return best;
}

void GlobalLanes::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);
    Project &p { m_session.project };

    if (!e.pressed)
    {
        if (e.button != BTN_LEFT)
            return;

        // A section dropped: it moves there (Option: a copy)
        if (m_drag == Drag::Section && m_dropTick >= 0)
            p.moveSection(m_dragId, m_dropTick, Alt());

        m_drag = Drag::None;
        m_dropTick = -1;
        grabPointer(false);
        redraw();
        return;
    }

    m_session.onGrab.notify();
    m_session.onEndEditing.notify();
    const SkPoint pt { pointerPos() };
    const bool twice { e.button == BTN_LEFT && doubleClick() };
    GlobalRow row;

    if (!rowAt(pt.y(), row))
        return;

    m_press = pt;
    m_pushed = false;

    switch (row.lane)
    {
    case LaneArrangement: arrangementPress(e, pt, twice); break;
    case LaneMarker: markerPress(e, pt, twice); break;
    case LaneSignature: signaturePress(e, pt); break;
    case LaneTempo: tempoPress(e, pt, row, twice); break;
    }

    if (m_drag != Drag::None)
    {
        m_dragRow = row;
        grabPointer(true);
    }
}

void GlobalLanes::arrangementPress(const CZPointerButtonEvent &e, const SkPoint &pt, bool twice)
{
    Project &p { m_session.project };
    const Section *hit {};
    bool edge { false };

    for (const Section &x : p.state().arrangement)
    {
        const float x0 { float(m_session.frameToX(p.ticksToFrames(x.tick))) }, x1 { float(m_session.frameToX(p.ticksToFrames(x.tick + x.length))) };

        if (pt.x() >= x0 && pt.x() < x1 + 3.f)
        {
            hit = &x;
            edge = pt.x() > x1 - 6.f;
            break;
        }
    }

    if (!hit)
    {
        if (e.button == BTN_LEFT)
        {
            p.clearSectionSelection();
            redraw();
        }

        return;
    }

    const uint64_t id { hit->id };

    if (e.button == BTN_RIGHT)
    {
        if (!m_session.showMenu)
            return;

        std::vector<MenuItem> names;

        for (const std::string &name : Project::SectionNames())
            names.push_back({ name, [&p, id, name]{ p.renameSection(id, name); }, true, hit->name == name });

        std::vector<MenuItem> items;
        MenuItem nameItem { "Name" };
        nameItem.submenu = std::move(names);
        items.push_back(std::move(nameItem));
        items.push_back({ "Rename…", [this, id]{
            const Section *x { m_session.project.section(id) };

            if (x && m_session.askName)
                m_session.askName("Rename Arrangement Marker", x->name, [this, id](const std::string &name){ m_session.project.renameSection(id, name); });
        } });
        items.push_back({});
        items.push_back({ "Delete", [&p, id]{ p.deleteSection(id, true); } });
        items.push_back({ "Delete Marker Only", [&p, id]{ p.deleteSection(id, false); } });
        m_session.menuBelow = SkIRect::MakeEmpty();
        m_session.showMenu(items, &e);
        return;
    }

    if (e.button != BTN_LEFT)
        return;

    if (twice)
    {
        const std::string name { hit->name };

        if (m_session.askName)
            m_session.askName("Rename Arrangement Marker", name, [this, id](const std::string &chosen){ m_session.project.renameSection(id, chosen); });

        return;
    }

    p.selectSection(id, Shift());
    m_dragId = id;
    m_drag = edge ? Drag::SectionEdge : Drag::SectionPending;
}

void GlobalLanes::markerPress(const CZPointerButtonEvent &e, const SkPoint &pt, bool twice)
{
    Project &p { m_session.project };
    const Marker *hit {};

    for (const Marker &m : p.state().markers)
    {
        const float x0 { float(m_session.frameToX(p.ticksToFrames(m.tick))) }, x1 { float(m_session.frameToX(p.ticksToFrames(p.markerEnd(m)))) };

        if (pt.x() >= x0 - 2.f && pt.x() < x1)
            hit = &m;
    }

    if (!hit)
    {
        // A double click on an empty place: a marker there
        if (twice)
            p.addMarker(snappedTick(pt.x()));

        return;
    }

    const uint64_t id { hit->id };

    if (e.button == BTN_RIGHT)
    {
        if (!m_session.showMenu)
            return;

        std::vector<MenuItem> colors;
        colors.push_back({ "Gray", [&p, id]{ p.setMarkerColor(id, -1); }, true, hit->color < 0 });

        for (int i = 0; i < ColorCount; i += 2)
            colors.push_back({ "Color " + std::to_string(i / 2 + 1), [&p, id, i]{ p.setMarkerColor(id, i); }, true, hit->color == i });

        std::vector<MenuItem> items;
        items.push_back({ "Rename…", [this, id]{
            const Marker *m { m_session.project.marker(id) };

            if (m && m_session.askName)
                m_session.askName("Rename Marker", m->name, [this, id](const std::string &name){ m_session.project.renameMarker(id, name); });
        } });
        MenuItem color { "Color" };
        color.submenu = std::move(colors);
        items.push_back(std::move(color));
        items.push_back({});
        items.push_back({ "Delete Marker", [&p, id]{ p.removeMarker(id); } });
        m_session.menuBelow = SkIRect::MakeEmpty();
        m_session.showMenu(items, &e);
        return;
    }

    if (e.button != BTN_LEFT)
        return;

    if (twice)
    {
        if (m_session.askName)
            m_session.askName("Rename Marker", hit->name, [this, id](const std::string &name){ m_session.project.renameMarker(id, name); });

        return;
    }

    // Click: the playhead goes there; dragged, it moves
    m_session.locate(p.ticksToFrames(hit->tick));
    m_dragId = id;
    m_drag = Drag::Marker;
}

void GlobalLanes::signaturePress(const CZPointerButtonEvent &e, const SkPoint &pt)
{
    if (e.button != BTN_RIGHT && e.button != BTN_LEFT)
        return;

    if (!m_session.showMenu)
        return;

    Project &p { m_session.project };
    const auto &st { p.state() };
    const int64_t bar { p.barAtFrame(std::max<int64_t>(0, m_session.xToFrame(pt.x()))) };

    // A change near the pointer (its bar's start within a few points): that one
    int64_t at { bar };
    const float barX { float(m_session.frameToX(p.barFrame(bar))) }, nextX { float(m_session.frameToX(p.barFrame(bar + 1))) };

    if (std::abs(nextX - pt.x()) < std::abs(barX - pt.x()))
        at = bar + 1;

    const bool sigHere { std::any_of(st.signatureChanges.begin(), st.signatureChanges.end(), [at](const SignatureChange &x){ return x.bar == at; }) };
    const bool keyHere { std::any_of(st.keyChanges.begin(), st.keyChanges.end(), [at](const KeyChange &x){ return x.bar == at; }) };
    int num, den;
    p.timeMap().signatureOf(at, num, den);
    int root;
    bool minor;
    p.keyAt(at, root, minor);

    static constexpr int Common[][2] { { 4, 4 }, { 3, 4 }, { 2, 4 }, { 5, 4 }, { 6, 4 }, { 6, 8 }, { 7, 8 }, { 9, 8 }, { 12, 8 }, { 2, 2 } };
    std::vector<MenuItem> sigs, majors, minors;

    for (const auto &[n, d] : Common)
        sigs.push_back({ std::to_string(n) + "/" + std::to_string(d), [&p, at, n, d]{ p.setSignatureChange(at, n, d); }, true, n == num && d == den });

    for (int k = 0; k < 12; k++)
    {
        majors.push_back({ Project::KeyName(k, false), [&p, at, k]{ p.setKeyChange(at, k, false); }, true, !minor && root == k });
        minors.push_back({ Project::KeyName(k, true), [&p, at, k]{ p.setKeyChange(at, k, true); }, true, minor && root == k });
    }

    const std::string where { "Bar " + std::to_string(at + 1) };
    std::vector<MenuItem> items;
    MenuItem sigItem { "Time Signature at " + where };
    sigItem.submenu = std::move(sigs);
    MenuItem majorItem { "Key at " + where + " (Major)" }, minorItem { "Key at " + where + " (Minor)" };
    majorItem.submenu = std::move(majors);
    minorItem.submenu = std::move(minors);
    items.push_back(std::move(sigItem));
    items.push_back(std::move(majorItem));
    items.push_back(std::move(minorItem));

    if (sigHere || keyHere)
        items.push_back({});

    if (sigHere)
        items.push_back({ "Delete Time Signature Change", [&p, at]{ p.removeSignatureChange(at); } });

    if (keyHere)
        items.push_back({ "Delete Key Change", [&p, at]{ p.removeKeyChange(at); } });

    m_session.menuBelow = SkIRect::MakeEmpty();
    m_session.showMenu(items, &e);
}

void GlobalLanes::tempoPress(const CZPointerButtonEvent &e, const SkPoint &pt, const GlobalRow &row, bool twice)
{
    Project &p { m_session.project };
    const auto &st { p.state() };

    // A point under the pointer (a change: the first point is the project's tempo, a line's end)
    int point { -1 };

    for (size_t i = 0; i < st.tempoChanges.size(); i++)
    {
        const float x { float(m_session.frameToX(p.ticksToFrames(st.tempoChanges[i].tick))) }, y { tempoY(st.tempoChanges[i].bpm, row) };

        if (std::abs(x - pt.x()) <= 6.f && std::abs(y - pt.y()) <= 8.f)
            point = int(i);
    }

    if (e.button == BTN_RIGHT)
    {
        if (!m_session.showMenu)
            return;

        std::vector<MenuItem> items;

        if (point >= 0)
            items.push_back({ "Delete Tempo Change", [&p, point]{ p.removeTempoChange(size_t(point)); } });
        else
        {
            const int64_t tick { snappedTick(pt.x()) };
            const double bpm { std::round(yTempo(pt.y(), row)) };
            items.push_back({ "Add Tempo Change Here", [&p, tick, bpm]{ p.setTempoChange(tick, bpm); }, tick > 0 });
        }

        m_session.menuBelow = SkIRect::MakeEmpty();
        m_session.showMenu(items, &e);
        return;
    }

    if (e.button != BTN_LEFT)
        return;

    tempoRange(m_rangeLow, m_rangeHigh);

    if (point >= 0)
    {
        m_drag = Drag::TempoPoint;
        m_dragIndex = size_t(point);
        return;
    }

    // A double click: a change there, at the tempo under the pointer
    if (twice)
    {
        const int64_t tick { snappedTick(pt.x()) };

        if (tick > 0)
            p.setTempoChange(tick, std::round(yTempo(pt.y(), row)));

        return;
    }

    // The line: its tempo up or down
    m_drag = Drag::TempoLine;
    m_dragTick = p.framesToTicks(std::max<int64_t>(0, m_session.xToFrame(pt.x())));
}

void GlobalLanes::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKCanvas::pointerMoveEvent(e);

    if (m_drag == Drag::None)
        return;

    Project &p { m_session.project };
    const SkPoint pt { pointerPos() };

    switch (m_drag)
    {
    case Drag::SectionPending:
        if (std::abs(pt.x() - m_press.x()) < 4.f)
            return;

        m_drag = Drag::Section;
        [[fallthrough]];
    case Drag::Section:
        m_dropTick = sectionDrop(pt.x());
        redraw();
        return;
    case Drag::SectionEdge:
    {
        const Section *x { p.section(m_dragId) };

        if (!x)
            return;

        // Whole bars from its start, to the bar line nearest the pointer
        const TimeMap &map { p.timeMap() };
        const int64_t first { map.barAt(double(x->tick)) };
        const double tick { p.tickAt(double(m_session.xToFrame(pt.x()))) };
        const int64_t bar { map.barAt(tick) };
        const int64_t end { tick - double(map.barTick(bar)) < double(map.barTick(bar + 1)) - tick ? bar : bar + 1 };
        p.resizeSection(m_dragId, std::max<int64_t>(1, end - first), !std::exchange(m_pushed, true));
        return;
    }
    case Drag::Marker:
        if (!m_pushed && std::abs(pt.x() - m_press.x()) < 3.f)
            return;

        p.moveMarker(m_dragId, snappedTick(pt.x()), !std::exchange(m_pushed, true));
        return;
    case Drag::TempoPoint:
    {
        if (m_dragIndex >= p.state().tempoChanges.size())
            return;

        const double bpm { Shift() ? std::round(yTempo(pt.y(), m_dragRow) * 100.0) / 100.0 : std::round(yTempo(pt.y(), m_dragRow)) };
        p.moveTempoChange(m_dragIndex, std::max<int64_t>(1, snappedTick(pt.x())), bpm, !std::exchange(m_pushed, true));
        return;
    }
    case Drag::TempoLine:
    {
        const double bpm { Shift() ? std::round(yTempo(pt.y(), m_dragRow) * 100.0) / 100.0 : std::round(yTempo(pt.y(), m_dragRow)) };
        p.setTempoAt(m_dragTick, bpm, !std::exchange(m_pushed, true));
        return;
    }
    case Drag::None:
        return;
    }
}

}
