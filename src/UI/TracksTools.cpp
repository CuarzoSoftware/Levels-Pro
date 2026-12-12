// The Tracks area's tools (Logic's Tool menu): what each does in the workspace, their cursors, the
// marquee selection, fades drawn on regions, and the help tags shown while dragging.

#include <UI/TracksArea.h>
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

namespace
{

// Tools that edit automation on the lanes that show it (the others act on the regions under it)
bool AutomationTool(Tool tool)
{
    return tool == Tool::Pointer || tool == Tool::Pencil || tool == Tool::Eraser || tool == Tool::AutoSelect || tool == Tool::AutoCurve;
}

}

Tool Workspace::currentTool() const noexcept
{
    return Ctrl() && !Shift() ? m_session.cmdTool : m_session.leftTool;
}

std::string Workspace::barsText(int64_t frames, bool length) const
{
    const Project &p { m_session.project };
    const auto &st { p.state() };
    const int64_t beat { Ppq * 4 / std::max(1, st.sigDen) }, bar { beat * st.sigNum }, division { Ppq / 4 };
    int64_t tick { p.framesToTicks(frames) };
    const bool negative { tick < 0 };
    tick = std::abs(tick);
    const int64_t bars { tick / bar };
    tick -= bars * bar;
    const int64_t beats { tick / beat };
    tick -= beats * beat;
    const int64_t divs { tick / division };
    tick -= divs * division;
    const int64_t first { length ? 0 : 1 };
    return std::string(negative ? "-" : "") + std::to_string(bars + first) + " " + std::to_string(beats + first) + " " +
           std::to_string(divs + first) + " " + std::to_string(tick + first);
}

void Workspace::drawHelpTag(SkCanvas &c, const SkSize &s, const TagInfo &tag, const SkPoint &at)
{
    const SkFont title { Font(10.5f, Weight::Semibold) }, label { Font(10.5f) }, bold { Font(10.5f, Weight::Semibold) };
    constexpr float Pad { 7.f }, Line { 15.f };
    float column { 0.f }, values { 0.f };

    for (const auto &[name, value] : tag.rows)
    {
        column = std::max(column, TextWidth(name + ":", label) + 8.f);
        values = std::max(values, TextWidth(value, bold));
    }

    const float width { std::max(TextWidth(tag.title, title), column + values) + Pad * 2.f };
    const float height { Line * float(tag.rows.size() + (tag.title.empty() ? 0 : 1)) + Pad * 2.f - 3.f };

    // Below and right of the pointer, inside the view
    float x { std::clamp(at.x() + 14.f, 4.f, std::max(4.f, s.width() - width - 4.f)) };
    float y { at.y() + 20.f };

    if (y + height > s.height() - 4.f)
        y = at.y() - height - 12.f;

    y = std::max(y, 4.f);
    const SkRect box { SkRect::MakeXYWH(x, y, width, height) };
    FillRRect(c, box.makeOffset(0.f, 1.f), 5.f, 0x70000000);
    FillRRect(c, box.makeOutset(1.f, 1.f), 5.5f, HelpTagBorder);
    FillRRect(c, box, 5.f, HelpTag);
    float ty { box.top() + Pad + 9.f };

    if (!tag.title.empty())
    {
        DrawText(c, tag.title, box.left() + Pad, ty, title, 0xFFF0F0F0);
        ty += Line;
    }

    for (const auto &[name, value] : tag.rows)
    {
        DrawText(c, name + ":", box.left() + Pad, ty, label, TextSecondary);
        DrawText(c, value, box.left() + Pad + column, ty, bold, name == "Position" ? HelpTagPosition : 0xFFF0F0F0);
        ty += Line;
    }
}

/* -------------------------------------------- Cursor ------------------------------------------- */

void Workspace::updateCursor(const SkPoint &p)
{
    const Tool tool { currentTool() };

    // Take lanes: Quick Swipe Comping's pointers
    if ((tool == Tool::Pointer || tool == Tool::Pencil) && updateCompCursor(p))
        return;

    AutoHit h;
    const bool onAuto { m_session.project.autoView() && autoLaneAt(p, h) };

    // The Pointer's shapes: resize at the edges, the Loop pointer on the name strip's right edge
    if (tool == Tool::Pointer || (onAuto && !AutomationTool(tool)) || ((tool == Tool::AutoSelect || tool == Tool::AutoCurve) && !onAuto))
    {
        if (m_toolCursorShown)
        {
            ClearCursorImage();
            m_toolCursorShown = false;
        }

        if (onAuto)
        {
            setCursor(CZCursorShape::Default);
            showLoopPointer(false);
            return;
        }

        const Hit hit { hitTest(p) };
#ifdef LV_CURSOR_IMAGE
        constexpr CZCursorShape LoopShape { CZCursorShape::Default }; // Replaced by the Loop pointer's image
#else
        constexpr CZCursorShape LoopShape { CZCursorShape::Alias };   // A Marco without cursor images: the closest shape
#endif
        setCursor(hit.part == Part::Left || hit.part == Part::Right ? CZCursorShape::ResizeColumn : hit.part == Part::Loop ? LoopShape : CZCursorShape::Default);
        showLoopPointer(hit.part == Part::Loop);
        return;
    }

    showLoopPointer(false);
    setCursor(ToolCursorShape(tool));
    ShowToolCursor(tool);
    m_toolCursorShown = true;

    // The Gain tool shows the gain of the region under it
    const Hit hit { hitTest(p) };
    const Region *r { hit.regionId ? m_session.project.findRegion(hit.regionId) : nullptr };
    const bool gainTag { tool == Tool::Gain && r && !r->midi };

    if (gainTag || (m_helpTag && m_toolDrag == ToolDrag::None && m_drag == Drag::None))
    {
        if (gainTag)
        {
            char text[32];
            snprintf(text, sizeof(text), "%+.1f dB", double(r->gainDb));
            m_helpTag = TagInfo { "Gain", { { "Region", r->name }, { "Gain", text } } };
            m_helpAt = p;
        }
        else
            m_helpTag.reset();

        redraw();
    }
}

/* -------------------------------------------- Press -------------------------------------------- */

bool Workspace::toolPress(const CZPointerButtonEvent &e, const SkPoint &p, const Hit &hit)
{
    CZ_UNUSED(e)
    Project &project { m_session.project };
    const auto &tracks { project.tracks() };
    const Track *laneTrack { hit.track >= 0 && hit.track < int(tracks.size()) ? &tracks[size_t(hit.track)] : nullptr };
    const Region *r { hit.regionId ? project.findRegion(hit.regionId) : nullptr };
    const int64_t frame { std::max<int64_t>(0, m_session.xToFrame(p.x())) };
    const auto &marquee { m_session.marquee };
    const bool inMarquee { !marquee.empty() && laneTrack && frame >= marquee.from && frame < marquee.to &&
                           std::find(marquee.tracks.begin(), marquee.tracks.end(), laneTrack->id) != marquee.tracks.end() };

    // The regions a click acts on: the selected ones if it's one of them, else that one
    const auto targets { [&]{
        if (r && r->selected)
            return project.selectedRegionIds();

        return r ? std::vector<uint64_t> { r->id } : std::vector<uint64_t> {};
    } };

    m_toolPress = m_toolNow = p;
    m_toolRegion = hit.regionId;
    m_toolTrack = hit.track;
    m_toolAlt = Alt();
    m_toolIds.clear();
    m_toolOrigins.clear();
    m_toolValue = 0;

    const auto begin { [this](ToolDrag drag) {
        m_toolDrag = drag;
        grabPointer(true);
        return true;
    } };

    switch (m_tool)
    {
    case Tool::Pointer:
    case Tool::AutoSelect:
    case Tool::AutoCurve:
        // In the marquee: its regions are split at its edges, and what's inside it is selected
        if (inMarquee && m_tool == Tool::Pointer)
        {
            const std::vector<uint64_t> inside { project.splitRange(marquee.tracks, marquee.from, marquee.to) };
            project.clearRegionSelection();

            for (const uint64_t id : inside)
                project.selectRegion(id, true);
        }

        m_session.setMarquee({});
        return false;

    case Tool::Pencil:
        m_session.setMarquee({});

        if (r)
            return false;

        // An empty MIDI region, a bar long, where it's clicked (on a software instrument track)
        if (laneTrack && laneTrack->instrumentTrack())
            project.addMidiRegion(laneTrack->id, m_session.snapFrame(frame), int64_t(std::llround(project.framesPerBar())));

        return true;

    case Tool::Eraser:
        m_session.setMarquee({});

        if (r)
            project.deleteRegions(targets());
        else
            project.clearRegionSelection();

        return true;

    case Tool::Text:
        if (!r || !laneTrack)
            return true;

        project.selectRegion(r->id);

        if (onRenameRegion)
        {
            const float y { float(project.trackTop(hit.track) - m_session.scrollY) };
            const float x0 { float(std::max(m_session.frameToX(r->position), 0.0)) }, x1 { float(m_session.frameToX(r->end())) };
            onRenameRegion(r->id, SkRect::MakeLTRB(x0, y + 1.f, std::max(x1, x0 + 120.f), y + 1.f + RegionNameStrip));
        }

        return true;

    case Tool::Scissors:
        if (inMarquee)
        {
            project.splitRange(marquee.tracks, marquee.from, marquee.to);
            m_session.setMarquee({});
            return true;
        }

        m_session.setMarquee({});

        if (!r)
            return true;

        if (!r->selected)
            project.selectRegion(r->id, Shift());

        m_toolIds = project.selectedRegionIds();
        return begin(ToolDrag::Scissors);

    case Tool::Join:
        m_session.setMarquee({});

        if (!r)
            return true;

        if (r->selected && project.selectedRegionIds().size() > 1)
        {
            std::string error;

            if (!project.joinRegions(project.selectedRegionIds(), error) && m_session.alert)
                m_session.alert("The regions can't be joined", error);
        }
        else
            project.selectRegion(r->id, Shift());

        return true;

    case Tool::Solo:
        if (!r)
            return true;

        // Heard alone from where it's pressed, while it's held
        project.selectRegion(r->id);
        m_soloReturn = m_session.playhead();
        project.setSoloRegion(r->id);
        m_session.locate(std::clamp(m_session.snapFrame(frame), r->position, r->end() - 1));
        m_session.play();
        return begin(ToolDrag::Solo);

    case Tool::Mute:
    {
        if (inMarquee)
        {
            project.pushUndo();
            const std::vector<uint64_t> inside { project.splitRange(marquee.tracks, marquee.from, marquee.to, false) };
            project.editRegions(inside, [](Track &, Region &region){ region.muted = !region.muted; }, false);
            m_session.setMarquee({});
            return true;
        }

        if (!r)
            return true;

        // The clicked one's new state goes for all of them
        const bool mute { !r->muted };
        project.editRegions(targets(), [mute](Track &, Region &region){ region.muted = mute; });
        return true;
    }

    case Tool::Zoom:
        return begin(ToolDrag::Zoom);

    case Tool::Fade:
    {
        m_session.setMarquee({});

        if (!laneTrack || laneTrack->instrumentTrack() || laneTrack->aux())
            return true;

        // On a fade: Option-click removes it, a drag bends it
        if (r && !r->midi)
        {
            const bool inFadeIn { r->fadeIn > 0 && frame < r->position + r->fadeIn };
            const bool inFadeOut { r->fadeOut > 0 && frame >= r->end() - r->fadeOut };

            if (inFadeIn || inFadeOut)
            {
                if (m_toolAlt)
                {
                    project.editRegions({ r->id }, [inFadeIn](Track &, Region &region){
                        if (inFadeIn)
                            region.fadeIn = 0;
                        else
                        {
                            region.fadeOut = 0;
                            region.fadeOutType = FadeType::Out;
                        }
                    });
                    return true;
                }

                m_toolValue = inFadeIn ? 1 : -1;
                m_toolIds = { r->id };
                m_toolOrigins = { *r };
                return begin(ToolDrag::FadeCurve);
            }
        }

        // A range: what it covers of the track's regions' ends fades (begun when it moves)
        for (const Region &region : laneTrack->regions)
            m_toolOrigins.push_back(region);

        return begin(ToolDrag::Fade);
    }

    case Tool::Gain:
        m_session.setMarquee({});

        if (!r || r->midi)
            return true;

        if (m_toolAlt)
        {
            project.editRegions(targets(), [](Track &, Region &region){ region.gainDb = 0.f; });
            return true;
        }

        m_toolIds = targets();

        for (const uint64_t id : m_toolIds)
            if (const Region *o { project.findRegion(id) })
                m_toolOrigins.push_back(*o);

        return begin(ToolDrag::Gain);

    case Tool::Marquee:
    {
        // Shift: from the marquee there is to here
        const int64_t at { m_session.snapFrame(frame) };

        if (!(Shift() && !marquee.empty()))
            m_toolValue = at;
        else
            m_toolValue = std::abs(at - marquee.from) > std::abs(at - marquee.to) ? marquee.from : marquee.to;

        project.clearRegionSelection();
        return begin(ToolDrag::Marquee);
    }

    case Tool::Slip:
    case Tool::Rotate:
        m_session.setMarquee({});

        if (!r || (m_tool == Tool::Rotate && !r->midi))
            return true;

        if (!r->selected)
            project.selectRegion(r->id);

        m_toolIds = targets();
        return begin(m_tool == Tool::Slip ? ToolDrag::Slip : ToolDrag::Rotate);

    case Tool::Count:
        break;
    }

    return false;
}

/* --------------------------------------------- Drag -------------------------------------------- */

void Workspace::toolMove(const SkPoint &p)
{
    Project &project { m_session.project };
    m_toolNow = p;
    m_helpAt = p;
    const int64_t frame { std::max<int64_t>(0, m_session.xToFrame(p.x())) };
    const int64_t pressFrame { std::max<int64_t>(0, m_session.xToFrame(m_toolPress.x())) };
    const bool moved { std::abs(p.x() - m_toolPress.x()) >= 3.f || std::abs(p.y() - m_toolPress.y()) >= 3.f };
    const int64_t delta { int64_t(std::llround(double(p.x() - m_toolPress.x()) / m_session.pxPerSecond * project.sampleRate())) };

    switch (m_toolDrag)
    {
    case ToolDrag::Scissors:
    {
        // Where it will cut
        const int64_t at { m_session.snapFrame(frame) };
        m_helpTag = TagInfo { m_toolAlt ? "Split Into Equal Parts" : "Split", { { "Position", barsText(at, false) } } };
        redraw();
        return;
    }

    case ToolDrag::Zoom:
    case ToolDrag::Marquee:
    {
        if (m_toolDrag == ToolDrag::Marquee)
        {
            const int64_t at { m_session.snapFrame(frame) };
            const int64_t from { std::min(m_toolValue, at) }, to { std::max(m_toolValue, at) };
            const int t0 { std::clamp(std::min(trackAt(m_toolPress.y()), trackAt(p.y())), 0, int(project.tracks().size()) - 1) };
            const int t1 { std::clamp(std::max(trackAt(m_toolPress.y()), trackAt(p.y())), 0, int(project.tracks().size()) - 1) };
            Session::Marquee m;
            m.from = from;
            m.to = to;

            for (int i = t0; i <= t1 && i >= 0; i++)
                m.tracks.push_back(project.tracks()[size_t(i)].id);

            m_session.setMarquee(std::move(m));
            m_helpTag = TagInfo { "Marquee", { { "Position", barsText(from, false) }, { "Length", barsText(to - from, true) } } };
        }

        redraw();
        return;
    }

    case ToolDrag::Fade:
    {
        if (!moved || m_toolTrack < 0 || size_t(m_toolTrack) >= project.tracks().size())
            return;

        // The track's regions as they were, then the range's fades on them
        const int64_t a { std::min(pressFrame, frame) }, b { std::max(pressFrame, frame) };
        const uint64_t trackId { project.tracks()[size_t(m_toolTrack)].id };

        if (m_toolIds.empty())
        {
            project.pushUndo();
            m_toolIds = { trackId };
        }

        Track *t { project.track(trackId) };

        if (!t)
            return;

        for (Region &region : t->regions)
            for (const Region &o : m_toolOrigins)
                if (o.id == region.id)
                {
                    region.fadeIn = o.fadeIn;
                    region.fadeOut = o.fadeOut;
                    region.fadeOutType = o.fadeOutType;
                }

        std::string what { "Fade" };
        int64_t length { 0 };

        for (size_t i = 0; i < t->regions.size(); i++)
        {
            Region &region { t->regions[i] };

            if (region.midi)
                continue;

            const bool coversStart { a <= region.position && b > region.position };
            const bool coversEnd { a < region.end() && b >= region.end() };
            Region *next { i + 1 < t->regions.size() ? &t->regions[i + 1] : nullptr };

            // Over a region's end and the next one's start (touching): a crossfade
            if (coversEnd && next && std::abs(next->position - region.end()) <= 64 && b > next->position)
            {
                region.fadeOut = std::min(b - a, region.length + next->length);
                region.fadeOutType = region.fadeOutType == FadeType::Out ? FadeType::Crossfade : region.fadeOutType;
                next->fadeIn = 0;
                what = "Crossfade";
                length = region.fadeOut;
                i++;
                continue;
            }

            if (coversStart)
            {
                region.fadeIn = std::min(b - region.position, region.length);
                what = "Fade In";
                length = region.fadeIn;
            }

            if (coversEnd)
            {
                region.fadeOut = std::min(region.end() - a, region.length);
                region.fadeOutType = FadeType::Out;
                what = "Fade Out";
                length = region.fadeOut;
            }
        }

        char ms[32];
        snprintf(ms, sizeof(ms), "%.0f ms", double(length) * 1000.0 / project.sampleRate());
        m_helpTag = TagInfo { what, { { "Length", ms } } };
        project.changed(Project::Regions);
        return;
    }

    case ToolDrag::FadeCurve:
    {
        if (!moved || m_toolOrigins.empty())
            return;

        if (m_toolValue == 1 || m_toolValue == -1)
        {
            project.pushUndo();
            m_toolValue *= 2;
        }

        // Up: convex (louder sooner), down: concave
        const Region &o { m_toolOrigins.front() };
        const bool in { m_toolValue > 0 };
        const int curve { std::clamp((in ? o.fadeInCurve : o.fadeOutCurve) + int(std::lround((m_toolPress.y() - p.y()) * 1.2f)), -99, 99) };
        project.editRegions(m_toolIds, [in, curve](Track &, Region &region){ (in ? region.fadeInCurve : region.fadeOutCurve) = curve; }, false);
        m_helpTag = TagInfo { in ? "Fade In" : "Fade Out", { { "Curve", std::to_string(curve) } } };
        return;
    }

    case ToolDrag::Gain:
    {
        if (!moved && m_toolValue == 0)
            return;

        if (m_toolValue == 0)
        {
            project.pushUndo();
            m_toolValue = 1;
        }

        // Up: louder, 0.1 dB a point (Shift: finer)
        const float db { (m_toolPress.y() - p.y()) * (Shift() ? 0.02f : 0.1f) };

        for (const Region &o : m_toolOrigins)
            project.editRegions({ o.id }, [&o, db](Track &, Region &region){
                region.gainDb = std::clamp(std::round((o.gainDb + db) * 10.f) / 10.f, MinGainDb, 24.f); }, false);

        if (const Region *r { project.findRegion(m_toolRegion) })
        {
            char text[32];
            snprintf(text, sizeof(text), "%+.1f dB", double(r->gainDb));
            m_helpTag = TagInfo { "Gain", { { "Region", r->name }, { "Gain", text } } };
        }

        return;
    }

    case ToolDrag::Slip:
    case ToolDrag::Rotate:
    {
        // By the grid's steps (Snap off or Control: freely)
        const double step { m_session.snap && !Ctrl() ? m_session.gridStep() : 1.0 };
        const int64_t snapped { int64_t(std::llround(std::round(double(delta) / step) * step)) };

        if (snapped == m_toolValue)
            return;

        if (m_toolOrigins.empty())
        {
            project.pushUndo();

            for (const uint64_t id : m_toolIds)
                if (const Region *o { project.findRegion(id) })
                    m_toolOrigins.push_back(*o);
        }

        // From where they were
        for (const Region &o : m_toolOrigins)
            project.editRegions({ o.id }, [&o](Track &, Region &region){ region.offset = o.offset; region.notes = o.notes; }, false);

        if (m_toolDrag == ToolDrag::Slip)
            project.slipRegions(m_toolIds, snapped);
        else
            project.rotateRegions(m_toolIds, project.framesToTicks(snapped));

        m_toolValue = snapped;
        m_helpTag = TagInfo { m_toolDrag == ToolDrag::Slip ? "Slip" : "Rotate", { { "Delta", barsText(snapped, true) } } };
        return;
    }

    case ToolDrag::Solo:
    case ToolDrag::Pending:
    case ToolDrag::None:
        return;
    }
}

void Workspace::toolRelease()
{
    Project &project { m_session.project };
    const ToolDrag drag { m_toolDrag };
    m_toolDrag = ToolDrag::None;
    grabPointer(false);
    m_helpTag.reset();
    const int64_t frame { std::max<int64_t>(0, m_session.xToFrame(m_toolNow.x())) };

    switch (drag)
    {
    case ToolDrag::Scissors:
    {
        const Region *r { project.findRegion(m_toolRegion) };

        if (!r)
            break;

        const int64_t at { m_session.snapFrame(frame) };
        std::vector<int64_t> frames { at };

        // Option: equal parts, as long as from the region's start to where it's clicked
        if (m_toolAlt && at > r->position)
        {
            const int64_t piece { at - r->position };
            int64_t last { 0 };

            for (const uint64_t id : m_toolIds)
                if (const Region *o { project.findRegion(id) })
                    last = std::max(last, o->end());

            for (int64_t f = at + piece; f < last && frames.size() < 4096; f += piece)
                frames.push_back(f);
        }

        // Each selected region at the same position (the clicked one's)
        project.splitRegions(m_toolIds, frames);
        break;
    }

    case ToolDrag::Zoom:
    {
        const float dx { std::abs(m_toolNow.x() - m_toolPress.x()) };

        // A click: back to where it was zoomed from (else zoom out)
        if (dx < 4.f)
        {
            if (!m_zoomBack.empty())
            {
                const ZoomBack z { m_zoomBack.back() };
                m_zoomBack.pop_back();
                m_session.setZoom(z.pxPerSecond, 0.0);
                m_session.scrollX = z.scrollX;
                m_session.onViewChanged.notify();
            }
            else
                m_session.setZoom(m_session.pxPerSecond / 2.0, m_toolPress.x());

            break;
        }

        // The range dragged over fills the view
        const int64_t a { std::max<int64_t>(0, m_session.xToFrame(std::min(m_toolNow.x(), m_toolPress.x()))) };
        const int64_t b { m_session.xToFrame(std::max(m_toolNow.x(), m_toolPress.x())) };
        const double width { double(size().width()) };

        if (b <= a || width <= 0.0)
            break;

        m_zoomBack.push_back({ m_session.pxPerSecond, m_session.scrollX });
        const double seconds { double(b - a) / project.sampleRate() };
        m_session.setZoom(width / seconds, 0.0);
        m_session.scrollX = std::max(0.0, double(a) / project.sampleRate() * m_session.pxPerSecond);
        m_session.onViewChanged.notify();
        break;
    }

    case ToolDrag::Marquee:
        // A click without a drag: none
        if (std::abs(m_toolNow.x() - m_toolPress.x()) < 3.f && !Shift())
            m_session.setMarquee({});

        break;

    case ToolDrag::Fade:
    case ToolDrag::FadeCurve:
    case ToolDrag::Gain:
    case ToolDrag::Slip:
    case ToolDrag::Rotate:
        project.changed(Project::Regions);
        break;

    case ToolDrag::Solo:
        m_session.stop();
        project.setSoloRegion(0);
        m_session.locate(m_soloReturn);
        break;

    case ToolDrag::Pending:
    case ToolDrag::None:
        break;
    }

    m_toolIds.clear();
    m_toolOrigins.clear();
    redraw();
}

/* -------------------------------------------- Draw --------------------------------------------- */

void Workspace::drawFades(SkCanvas &c, const Region &r, const SkRect &rect, double x0, double x1)
{
    if (r.midi || (r.fadeIn <= 0 && r.fadeOut <= 0))
        return;

    const double pxPerFrame { (x1 - x0) / double(std::max<int64_t>(1, r.length)) };
    const float top { rect.top() + RegionNameStrip }, bottom { rect.bottom() };

    // Above the fade's curve (what it takes away) darker, the curve a light line
    const auto fade { [&](bool in) {
        const int64_t frames { in ? r.fadeIn : r.fadeOut };
        const float a { float(in ? x0 : x1 - double(frames) * pxPerFrame) }, b { float(in ? x0 + double(frames) * pxPerFrame : x1) };

        if (b - a < 1.f)
            return;

        const MixRegion::Shape shape { in || r.fadeOutType == FadeType::Out ? MixRegion::Shape::Curve :
                                       r.fadeOutType == FadeType::EqualPower ? MixRegion::Shape::EqualPower :
                                       r.fadeOutType == FadeType::SCurve ? MixRegion::Shape::SCurve : MixRegion::Shape::Linear };
        const float curve { float(in ? r.fadeInCurve : r.fadeOutCurve) / 99.f };
        const int steps { std::clamp(int((b - a) / 2.f), 2, 200) };
        SkPathBuilder line, shade;
        shade.moveTo(a, top);

        for (int k = 0; k <= steps; k++)
        {
            const float t { float(k) / float(steps) };
            const float g { FadeGain(in ? t : 1.f - t, shape, curve) };
            const SkPoint q { a + (b - a) * t, bottom - (bottom - top) * g };

            if (k == 0)
                line.moveTo(q);
            else
                line.lineTo(q);

            shade.lineTo(q);
        }

        shade.lineTo(b, top);
        shade.close();
        SkPaint dark;
        dark.setAntiAlias(true);
        dark.setColor(0x70000000);
        c.drawPath(shade.detach(), dark);
        SkPaint stroke;
        stroke.setAntiAlias(true);
        stroke.setStyle(SkPaint::kStroke_Style);
        stroke.setStrokeWidth(1.f);
        stroke.setColor(0xE0FFFFFF);
        c.drawPath(line.detach(), stroke);
    } };

    if (r.fadeIn > 0)
        fade(true);

    if (r.fadeOut > 0)
        fade(false);
}

void Workspace::drawToolOverlay(SkCanvas &c, const SkSize &s)
{
    const Project &p { m_session.project };

    // The marquee: what it covers of each of its tracks' lanes, lighter, outlined
    if (const auto &m { m_session.marquee }; !m.empty())
    {
        const float x0 { float(m_session.frameToX(m.from)) }, x1 { float(m_session.frameToX(m.to)) };

        for (const uint64_t id : m.tracks)
        {
            const int i { p.trackIndex(id) };

            if (i < 0)
                continue;

            const float y { float(p.trackTop(i) - m_session.scrollY) }, h { p.laneHeight(p.tracks()[size_t(i)]) };
            const SkRect box { SkRect::MakeLTRB(x0, y + 1.f, std::max(x1, x0 + 1.f), y + h - 2.f) };
            FillRect(c, box, 0x40FFFFFF);
            SkPaint outline;
            outline.setStyle(SkPaint::kStroke_Style);
            outline.setColor(0xD0FFFFFF);
            outline.setStrokeWidth(1.f);
            c.drawRect(box.makeInset(0.5f, 0.5f), outline);
        }
    }

    // The Zoom tool's rectangle
    if (m_toolDrag == ToolDrag::Zoom)
    {
        const SkRect box { SkRect::MakeLTRB(std::min(m_toolPress.x(), m_toolNow.x()), std::min(m_toolPress.y(), m_toolNow.y()),
                                            std::max(m_toolPress.x(), m_toolNow.x()), std::max(m_toolPress.y(), m_toolNow.y())) };
        FillRect(c, box, 0x30FFFFFF);
        SkPaint outline;
        outline.setStyle(SkPaint::kStroke_Style);
        outline.setColor(0xE0FFFFFF);
        c.drawRect(box, outline);
    }

    // The Scissors' line, where it will cut
    if (m_toolDrag == ToolDrag::Scissors)
    {
        const int64_t at { m_session.snapFrame(std::max<int64_t>(0, m_session.xToFrame(m_toolNow.x()))) };
        const float x { float(std::round(m_session.frameToX(at))) };

        for (const uint64_t id : m_toolIds)
        {
            Track *t {};

            if (const Region *r { const_cast<Project&>(p).findRegion(id, &t) }; r && at > r->position && at < r->end())
            {
                const int i { p.trackIndex(t->id) };
                const float y { float(p.trackTop(i) - m_session.scrollY) };
                FillRect(c, SkRect::MakeXYWH(x, y + 1.f, 1.f, p.laneHeight(*t) - 3.f), 0xF0FFFFFF);
            }
        }
    }

    // The Gain tool: a yellow line across the regions it changes, at their gain's height
    if (m_toolDrag == ToolDrag::Gain || (m_helpTag && m_helpTag->title == "Gain"))
        for (const uint64_t id : m_toolDrag == ToolDrag::Gain ? m_toolIds : std::vector<uint64_t> { hitTest(m_helpAt).regionId })
        {
            Track *t {};
            const Region *r { const_cast<Project&>(p).findRegion(id, &t) };

            if (!r || r->midi)
                continue;

            const int i { p.trackIndex(t->id) };
            const float y { float(p.trackTop(i) - m_session.scrollY) }, h { p.laneHeight(*t) };
            const float top { y + 1.f + RegionNameStrip }, bottom { y + h - 2.f };
            const float g { std::clamp(DbToGain(r->gainDb) / DbToGain(24.f), 0.f, 1.f) };
            const float ly { bottom - (bottom - top) * std::sqrt(g) };
            FillRect(c, SkRect::MakeLTRB(float(m_session.frameToX(r->position)), ly, float(m_session.frameToX(r->end())), ly + 1.5f), 0xFFE8C547);
        }

    if (m_helpTag)
        drawHelpTag(c, s, *m_helpTag, m_helpAt);
}
