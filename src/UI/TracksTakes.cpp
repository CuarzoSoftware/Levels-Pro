#include <UI/TracksArea.h>
#include <UI/QuickHelp.h>
#include <UI/Tools.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkRRect.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>

using namespace LV;
using namespace LV::Theme;
using namespace CZ;

// Take folders in the Tracks area, like Logic's: a folder's take lanes below its track's lane,
// the newest take on top; what its comp plays of each take in color, the rest gray. Dragging
// across a take (Quick Swipe Comping) makes that part of it play

static constexpr float TakeNameStrip { 15.f };
static constexpr SkColor TakeGray { 0xFF4C4C4C }, TakeGrayWave { 0xFF8E8E8E };

/* --------------------------------------- TakeLanesHeader --------------------------------------- */

TakeLanesHeader::TakeLanesHeader(Session &session, uint64_t trackId, AKNode *parent) noexcept :
    Canvas(parent), m_session(session), m_id(trackId)
{
    layout().setFlexShrink(0.f);
    QuickHelp::Set(this, "Take Lanes", "The takes of the track's open take folders, the newest on top. What the comp plays of each is in color: "
                                       "drag across a take to play that part of it instead (Quick Swipe Comping), click a part to switch it to this take, "
                                       "Shift-click to leave it out.");
    sync();
}

void TakeLanesHeader::sync() noexcept
{
    const Project &p { m_session.project };

    if (const Track *t { p.track(m_id) })
        layout().setHeight(float(p.takeLanes(*t)) * p.takeLaneHeight(*t));

    redraw();
}

void TakeLanesHeader::draw(SkCanvas &c, const SkSize &s)
{
    const bool selected { m_session.project.trackSelected(m_id) };
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), Mix(0xFF000000, selected ? HeaderSelected : Header, 0.18f));
    FillRect(c, SkRect::MakeXYWH(0.f, s.height() - 1.f, s.width(), 1.f), LaneSeparator);
}

/* ------------------------------------------- Drawing ------------------------------------------- */

Workspace::FolderStrip Workspace::folderStrip(const SkRect &rect) const noexcept
{
    FolderStrip strip;
    const float left { std::max(rect.left(), 0.f) + 2.f };
    strip.triangle = SkRect::MakeLTRB(left, rect.top(), left + 13.f, rect.top() + RegionNameStrip);

    if (rect.right() - left > 70.f)
        strip.menu = SkRect::MakeLTRB(rect.right() - 24.f, rect.top(), rect.right() - 7.f, rect.top() + RegionNameStrip);
    else
        strip.menu = SkRect::MakeEmpty();

    return strip;
}

void Workspace::drawWave(SkCanvas &c, const Source &source, double x0, int64_t from, int64_t to, float mid, float amp, SkColor color, float width)
{
    const double framesPerPx { double(m_session.project.sampleRate()) / m_session.pxPerSecond };
    from = std::max<int64_t>(0, from);
    to = std::min(to, source.frames);

    if (to <= from || framesPerPx <= 0.0)
        return;

    const double xa { x0 + double(from) / framesPerPx }, xb { x0 + double(to) / framesPerPx };
    const int first { int(std::floor(std::max(xa, 0.0))) }, last { int(std::ceil(std::min(xb, double(width)))) };
    std::vector<SkPoint> top, bottom;

    for (int px = first; px < last; px++)
    {
        const double f0 { (double(px) - x0) * framesPerPx };
        const int64_t s { std::max(from, int64_t(f0)) };
        const int64_t e { std::min(to, std::max(s + 1, int64_t(f0 + framesPerPx))) };

        if (s >= e)
            continue;

        float mn, mx;
        source.peak(s, e, mn, mx);
        top.push_back({ float(px), mid - std::clamp(mx, -1.f, 1.f) * amp - 0.5f });
        bottom.push_back({ float(px), mid - std::clamp(mn, -1.f, 1.f) * amp + 0.5f });
    }

    if (top.size() < 2)
        return;

    SkPathBuilder path;
    path.moveTo(top.front());

    for (size_t i = 1; i < top.size(); i++)
        path.lineTo(top[i]);

    for (size_t i = bottom.size(); i-- > 0; )
        path.lineTo(bottom[i]);

    path.close();
    SkPaint wave;
    wave.setAntiAlias(true);
    wave.setColor(color);
    c.drawPath(path.detach(), wave);
}

void Workspace::drawComp(SkCanvas &c, const Region &r, float top, float bottom, SkColor color, float width)
{
    const int64_t origin { r.position - r.offset };
    const float mid { (top + bottom) * 0.5f }, amp { (bottom - top) * 0.5f };
    const std::vector<CompSection> sections { r.playedSections() };

    for (size_t i = 0; i < sections.size(); i++)
    {
        const CompSection &s { sections[i] };
        const Take *take { r.take(s.take) };

        if (!take || !take->source)
            continue;

        // What the folder shows of it
        const int64_t a { std::max({ s.start, take->start, r.offset }) }, b { std::min({ s.end, take->end(), r.offset + r.length }) };

        if (b <= a)
            continue;

        drawWave(c, *take->source, m_session.frameToX(origin + take->start - take->offset),
                 take->offset + (a - take->start), take->offset + (b - take->start), mid, amp, color, width);

        // Where a section starts after another one: a line
        if (i > 0 && sections[i - 1].end == s.start && s.start > r.offset)
        {
            const float x { float(std::round(m_session.frameToX(origin + s.start))) };
            FillRect(c, SkRect::MakeLTRB(x, top, x + 1.f, bottom + 2.f), SkColorSetA(0xFF000000, 0x70));
        }
    }
}

void Workspace::drawTakeLanes(SkCanvas &c, const Track &track, float laneBottom, float width)
{
    const Project &p { m_session.project };
    const int lanes { p.takeLanes(track) };
    const float h { p.takeLaneHeight(track) };
    const SkFont font { Font(10.f, Weight::Medium) };

    // The lanes: darker than the track's
    for (int k = 0; k < lanes; k++)
    {
        const float y { laneBottom + float(k) * h };
        FillRect(c, SkRect::MakeXYWH(0.f, y, width, h - 1.f), SkColorSetA(0xFF000000, 0x30));
        FillRect(c, SkRect::MakeXYWH(0.f, y + h - 1.f, width, 1.f), LaneSeparator);
    }

    for (const Region &r : track.regions)
    {
        if (!r.takesOpen || !r.takeFolder())
            continue;

        const int64_t origin { r.position - r.offset };
        const SkColor base { ColorsRegion[(r.color >= 0 ? r.color : track.color) % ColorCount] }, pale { Pale(base) };
        const std::vector<CompSection> sections { r.playedSections() };

        for (size_t k = 0; k < r.takes.size(); k++)
        {
            const Take &take { r.takes[r.takes.size() - 1 - k] };
            const int64_t a { std::max(take.start, r.offset) }, b { std::min(take.end(), r.offset + r.length) };

            if (b <= a || !take.source)
                continue;

            const double x0d { m_session.frameToX(origin + a) }, x1d { m_session.frameToX(origin + b) };

            if (x1d < 0.0 || x0d > width)
                continue;

            const float y { laneBottom + float(k) * h };
            const float x0 { float(std::max(x0d, -8.0)) }, x1 { float(std::min(x1d, double(width) + 8.0)) };
            const SkRect rect { SkRect::MakeLTRB(x0, y + 1.f, std::max(x1, x0 + 2.f), y + h - 2.f) };
            const SkRRect rr { SkRRect::MakeRectXY(rect, 3.f, 3.f) };
            const float waveTop { rect.top() + TakeNameStrip }, waveBottom { rect.bottom() - 2.f };
            const float mid { (waveTop + waveBottom) * 0.5f }, amp { std::max(0.f, (waveBottom - waveTop) * 0.5f) };
            const double xSource { m_session.frameToX(origin + take.start - take.offset) };

            c.save();
            c.clipRRect(rr, true);

            // Gray, its waveform lighter, its name light
            FillRect(c, rect, TakeGray);
            drawWave(c, *take.source, xSource, take.offset + (a - take.start), take.offset + (b - take.start), mid, amp, TakeGrayWave, width);
            const float tx { std::max(rect.left(), 0.f) + 5.f };
            const std::string name { rect.width() > 24.f ? Elide(take.name, font, rect.right() - tx - 4.f) : std::string() };
            const float baseline { CenterBaseline(font, rect.top(), TakeNameStrip) };

            if (!name.empty())
                DrawText(c, name, tx, baseline, font, 0xFFE8E8E8);

            // What the comp plays of it: in color
            for (const CompSection &s : sections)
            {
                if (s.take != take.id)
                    continue;

                const int64_t sa { std::max(s.start, a) }, sb { std::min(s.end, b) };

                if (sb <= sa)
                    continue;

                const SkRect part { SkRect::MakeLTRB(float(std::max(m_session.frameToX(origin + sa), -8.0)), rect.top(),
                                                     float(std::min(m_session.frameToX(origin + sb), double(width) + 8.0)), rect.bottom()) };
                c.save();
                c.clipRect(part);
                FillRect(c, part, base);
                FillRect(c, SkRect::MakeLTRB(part.left(), part.top(), part.right(), part.top() + TakeNameStrip), pale);
                drawWave(c, *take.source, xSource, take.offset + (sa - take.start), take.offset + (sb - take.start), mid, amp, pale, width);

                // Its name dark on the pale strip
                if (!name.empty())
                    DrawText(c, name, tx, baseline, font, 0xFF10202E);

                c.restore();
            }

            c.restore();

            SkPaint border;
            border.setAntiAlias(true);
            border.setStyle(SkPaint::kStroke_Style);
            border.setStrokeWidth(1.f);
            border.setColor(RegionBorder);
            c.drawRRect(SkRRect::MakeRectXY(rect.makeInset(0.5f, 0.5f), 3.f, 3.f), border);
        }
    }
}

/* ----------------------------------------- Interaction ----------------------------------------- */

bool Workspace::takeAt(const SkPoint &p, TakeAt &at) const noexcept
{
    Lane lane;

    if (!laneAt(p.y(), lane) || lane.take < 0)
        return false;

    const Project &project { m_session.project };
    const Track &t { project.tracks()[size_t(lane.track)] };
    const int64_t frame { m_session.xToFrame(double(p.x())) };

    for (const Region &r : t.regions)
    {
        if (!r.takesOpen || size_t(lane.take) >= r.takes.size() || frame < r.position || frame >= r.end())
            continue;

        const Take &take { r.takes[r.takes.size() - 1 - size_t(lane.take)] };
        const int64_t origin { r.position - r.offset };
        const int64_t a { std::max(take.start, r.offset) }, b { std::min(take.end(), r.offset + r.length) };

        if (frame < origin + a || frame >= origin + b)
            continue;

        at.region = r.id;
        at.take = take.id;
        at.track = lane.track;
        at.rect = SkRect::MakeLTRB(float(m_session.frameToX(origin + a)), lane.top + 1.f, float(m_session.frameToX(origin + b)), lane.top + lane.height - 2.f);
        return true;
    }

    return false;
}

bool Workspace::folderPress(const CZPointerButtonEvent &e, const SkPoint &p, const Hit &hit, bool twice)
{
    Project &project { m_session.project };
    const Region *r { hit.regionId ? project.findRegion(hit.regionId) : nullptr };

    if (!r || !r->takeFolder() || e.button != BTN_LEFT)
        return false;

    if (twice)
    {
        project.setTakesOpen(r->id, !r->takesOpen);
        return true;
    }

    const double top { project.trackTop(hit.track) - m_session.scrollY };
    const SkRect rect { SkRect::MakeLTRB(float(m_session.frameToX(r->position)), float(top) + 1.f, float(m_session.frameToX(r->end())),
                                         float(top) + project.laneHeight(project.tracks()[size_t(hit.track)]) - 2.f) };
    const FolderStrip strip { folderStrip(rect) };

    if (strip.triangle.contains(p.x(), p.y()))
    {
        // Option-click: every selected folder (like Logic's)
        const bool open { !r->takesOpen };

        if (Alt() && r->selected)
        {
            for (const uint64_t id : project.selectedRegionIds())
                project.setTakesOpen(id, open);
        }
        else
            project.setTakesOpen(r->id, open);

        return true;
    }

    if (strip.menu.contains(p.x(), p.y()))
    {
        project.selectRegion(r->id);
        showTakeFolderMenu(r->id, strip.menu, &e);
        return true;
    }

    return false;
}

bool Workspace::updateCompCursor(const SkPoint &p)
{
    TakeAt at;

    if (!takeAt(p, at))
        return false;

    if (m_toolCursorShown)
    {
        ClearCursorImage();
        m_toolCursorShown = false;
    }

    showLoopPointer(false);
    CZCursorShape shape { CZCursorShape::Text };

    if (p.y() < at.rect.top() + TakeNameStrip)
        shape = CZCursorShape::Default;
    else if (const Region *r { m_session.project.findRegion(at.region) })
    {
        // On an edge of a part of this take in the comp: it can be dragged
        const int64_t origin { r->position - r->offset };

        for (const CompSection &s : r->playedSections())
            if (s.take == at.take && (std::abs(double(p.x()) - m_session.frameToX(origin + s.start)) <= 4.0 ||
                                      std::abs(double(p.x()) - m_session.frameToX(origin + s.end)) <= 4.0))
                shape = CZCursorShape::ResizeColumn;
    }

    setCursor(shape);
    return true;
}

void Workspace::compChange() noexcept
{
    if (m_compPushed)
        return;

    m_session.project.pushUndo("Quick Swipe Comping");
    m_compPushed = true;
}

bool Workspace::takePress(const CZPointerButtonEvent &e, const SkPoint &p)
{
    Lane lane;

    if (!laneAt(p.y(), lane) || lane.take < 0)
        return false;

    Project &project { m_session.project };
    TakeAt at;

    if (!takeAt(p, at))
    {
        // Between takes: nothing, but the selection goes
        if (e.button == BTN_LEFT)
            project.clearRegionSelection();

        return true;
    }

    m_session.focus = Session::Focus::Tracks;
    project.selectTrack(project.tracks()[size_t(at.track)].id);

    // Right-click: the folder's menu
    if (e.button == BTN_RIGHT)
    {
        project.selectRegion(at.region);
        showTakeFolderMenu(at.region, SkRect::MakeEmpty(), &e);
        return true;
    }

    // Quick Swipe Comping takes the Pointer and the Pencil (like Logic's); the other tools do nothing here
    if (e.button != BTN_LEFT || (m_tool != Tool::Pointer && m_tool != Tool::Pencil))
        return true;

    const Region *r { project.findRegion(at.region) };

    if (!r)
        return true;

    if (!r->selected)
        project.selectRegion(at.region);

    const int64_t origin { r->position - r->offset };
    const Take &take { *r->take(at.take) };
    m_compAt = at;
    m_compOrigin = r->playedSections();
    m_compPushed = false;
    m_compPress = p;
    m_compFrom = m_session.snapFrame(m_session.xToFrame(double(p.x())));

    // Its name strip (Logic's take header): a click puts the whole take in the comp, Shift-click takes it out
    if (p.y() < at.rect.top() + TakeNameStrip)
    {
        compChange();
        const int64_t a { origin + std::max(take.start, r->offset) }, b { origin + std::min(take.end(), r->offset + r->length) };

        if (Shift())
        {
            std::vector<CompSection> left;

            for (const CompSection &s : m_compOrigin)
                if (s.take != at.take)
                    left.push_back(s);

            project.setCompSections(at.region, left);
        }
        else
            project.swipeComp(at.region, at.take, a, b, &m_compOrigin);

        return true;
    }

    // An edge of a part of the comp on this take: dragged, it moves (the next part follows, not with Shift)
    for (size_t i = 0; i < m_compOrigin.size(); i++)
    {
        const CompSection &s { m_compOrigin[i] };

        if (s.take != at.take)
            continue;

        for (const bool end : { false, true })
        {
            const double x { m_session.frameToX(origin + (end ? s.end : s.start)) };

            if (std::abs(double(p.x()) - x) <= 4.0)
            {
                m_compDrag = CompDrag::Edge;
                m_compSection = i;
                m_compEnd = end;
                m_compAlone = Shift();
                grabPointer(true);
                return true;
            }
        }
    }

    // Shift-click in a part of the comp: out of it (silence there)
    if (Shift())
    {
        const int64_t f { m_session.xToFrame(double(p.x())) - origin };

        for (const CompSection &s : m_compOrigin)
            if (s.take == at.take && f >= s.start && f < s.end)
            {
                compChange();
                project.removeFromComp(at.region, origin + s.start, origin + s.end, &m_compOrigin);
                return true;
            }
    }

    m_compDrag = CompDrag::Pending;
    grabPointer(true);
    return true;
}

void Workspace::takeMove(const SkPoint &p)
{
    Project &project { m_session.project };
    const Region *r { project.findRegion(m_compAt.region) };
    const Take *take { r ? r->take(m_compAt.take) : nullptr };

    if (!take)
        return;

    const int64_t origin { r->position - r->offset };
    const int64_t frame { m_session.snapFrame(m_session.xToFrame(double(p.x()))) };

    if (m_compDrag == CompDrag::Pending)
    {
        if (std::abs(p.x() - m_compPress.x()) < 3.f)
            return;

        m_compDrag = CompDrag::Swipe;
    }

    compChange();

    if (m_compDrag == CompDrag::Swipe)
    {
        // From where it started to the pointer
        project.swipeComp(m_compAt.region, m_compAt.take, m_compFrom, frame, &m_compOrigin);
        m_helpTag = TagInfo { "Quick Swipe Comping", { { "Take", take->name }, { "Position", barsText(std::min(m_compFrom, frame), false) },
                                                       { "Length", barsText(std::abs(frame - m_compFrom), true) } } };
        m_helpAt = p;
        return;
    }

    if (m_compDrag != CompDrag::Edge || m_compSection >= m_compOrigin.size())
        return;

    // The edge, inside its take and the folder, a little way from the other edge
    const CompSection sec { m_compOrigin[m_compSection] };
    const int64_t minLength { std::max<int64_t>(64, int64_t(4.0 / m_session.pxPerSecond * project.sampleRate())) };
    const int64_t v { frame - origin };
    int64_t a { sec.start }, b { sec.end };

    if (m_compEnd)
        b = std::clamp(v, a + minLength, std::max(a + minLength, std::min(take->end(), r->offset + r->length)));
    else
        a = std::clamp(v, std::min(b - minLength, std::max(take->start, r->offset)), b - minLength);

    std::vector<CompSection> sections { Project::RemoveSections(m_compOrigin, sec.start, sec.end) };

    // The part next to it follows the edge back (no gap), as far as its take goes. Not with Shift
    if (!m_compAlone)
        for (CompSection &n : sections)
        {
            const Take *nt { r->take(n.take) };

            if (!nt)
                continue;

            if (m_compEnd && n.start == sec.end && b < sec.end)
                n.start = std::max(b, nt->start);
            else if (!m_compEnd && n.end == sec.start && a > sec.start)
                n.end = std::min(a, nt->end());
        }

    project.setCompSections(m_compAt.region, Project::SwipeSections(sections, sec.take, a, b));
    m_helpTag = TagInfo { "Comp Section", { { "Take", take->name }, { "Position", barsText(origin + a, false) }, { "Length", barsText(b - a, true) } } };
    m_helpAt = p;
}

void Workspace::takeRelease()
{
    Project &project { m_session.project };
    const CompDrag drag { m_compDrag };
    m_compDrag = CompDrag::None;
    grabPointer(false);
    m_helpTag.reset();

    if (drag != CompDrag::Pending)
    {
        m_compOrigin.clear();
        redraw();
        return;
    }

    // A click: the part of the comp there (or the gap) switches to this take
    const Region *r { project.findRegion(m_compAt.region) };
    const Take *take { r ? r->take(m_compAt.take) : nullptr };

    if (!take)
        return;

    const int64_t origin { r->position - r->offset };
    const int64_t f { m_session.xToFrame(double(m_compPress.x())) - origin };
    int64_t a { r->offset }, b { r->offset + r->length };
    bool already { false };

    for (const CompSection &s : m_compOrigin)
    {
        if (f >= s.start && f < s.end)
        {
            a = s.start;
            b = s.end;
            already = s.take == take->id;
            break;
        }

        if (s.end <= f)
            a = std::max(a, s.end);
        else if (s.start > f)
            b = std::min(b, s.start);
    }

    if (already)
        return;

    compChange();
    project.swipeComp(m_compAt.region, m_compAt.take, origin + a, origin + b, &m_compOrigin);
    m_compOrigin.clear();
}

// A menu item (every field set), and a divider
static MenuItem Item(const std::string &title, std::function<void()> run, bool enabled = true, bool checked = false)
{
    MenuItem item;
    item.title = title;
    item.run = std::move(run);
    item.enabled = enabled;
    item.checked = checked;
    return item;
}

static MenuItem MenuDivider() { return Item({}, {}); }

void Workspace::showTakeFolderMenu(uint64_t regionId, const SkRect &below, const CZInputEvent *event)
{
    Project &project { m_session.project };
    const Region *r { project.findRegion(regionId) };

    if (!r || !r->takeFolder())
        return;

    std::vector<MenuItem> items;
    Session &s { m_session };

    // Its takes (the newest first) and comps: the one checked plays
    for (size_t k = r->takes.size(); k-- > 0; )
    {
        const uint64_t take { r->takes[k].id };
        items.push_back(Item(r->takes[k].name, [&s, regionId, take]{ s.project.selectTake(regionId, take); }, true, r->activeComp < 0 && r->activeTake == take));
    }

    if (!r->comps.empty())
    {
        items.push_back(MenuDivider());

        for (size_t k = 0; k < r->comps.size(); k++)
            items.push_back(Item(r->comps[k].name, [&s, regionId, k]{ s.project.selectComp(regionId, int(k)); }, true, r->activeComp == int(k)));
    }

    const bool comp { r->activeComp >= 0 };
    const std::string what { comp ? "Comp" : "Take" };
    const std::string current { comp ? r->comps[size_t(r->activeComp)].name : r->take(r->activeTake) ? r->take(r->activeTake)->name : "" };
    const int activeComp { r->activeComp };
    const uint64_t activeTake { r->activeTake };

    items.push_back(MenuDivider());
    items.push_back(Item("Create New Comp", [&s, regionId]{ s.project.newComp(regionId); }));
    items.push_back(Item("Duplicate Comp", [&s, regionId]{ s.project.duplicateComp(regionId); }, comp));
    items.push_back(Item("Rename " + what + "…", [&s, regionId, comp, activeComp, activeTake, current, what]{
        if (s.askName)
            s.askName("Rename " + what, current, [&s, regionId, comp, activeComp, activeTake](const std::string &name){
                if (comp)
                    s.project.renameComp(regionId, activeComp, name);
                else
                    s.project.renameTake(regionId, activeTake, name);
            });
    }));
    items.push_back(Item("Delete " + what, [&s, regionId, comp, activeComp, activeTake]{
        if (comp)
            s.project.deleteComp(regionId, activeComp);
        else
            s.project.deleteTake(regionId, activeTake);
    }));
    items.push_back(Item("Delete All Other Comps", [&s, regionId]{ s.project.deleteOtherComps(regionId); }, comp && r->comps.size() > 1));
    items.push_back(MenuDivider());
    items.push_back(Item("Flatten", [&s, regionId]{ s.project.flattenTakeFolder(regionId); }));
    items.push_back(Item("Flatten and Merge", [&s, regionId]{
        std::string error;

        if (!s.project.mergeTakeFolder(regionId, error) && s.alert)
            s.alert("The take folder couldn't be merged", error);
    }));
    items.push_back(Item("Export Active " + what + " to New Track", [&s, regionId]{ s.project.exportActiveTake(regionId, false); }));
    items.push_back(Item("Move Active " + what + " to New Track", [&s, regionId]{ s.project.exportActiveTake(regionId, true); }));
    items.push_back(Item("Unpack to New Tracks", [&s, regionId]{ s.project.unpackTakeFolder(regionId); }));
    items.push_back(MenuDivider());
    items.push_back(Item(r->takesOpen ? "Close Take Folder" : "Open Take Folder", [&s, regionId, open = !r->takesOpen]{ s.project.setTakesOpen(regionId, open); }));

    if (!below.isEmpty())
    {
        const SkIRect wr { worldRect() };
        s.menuBelow = SkIRect::MakeLTRB(wr.x() + int(below.left()), wr.y() + int(below.top()), wr.x() + int(below.right()), wr.y() + int(below.bottom()));
    }

    if (s.showMenu)
        s.showMenu(items, event);
}
