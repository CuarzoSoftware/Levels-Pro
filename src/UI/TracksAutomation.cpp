// The Tracks area's automation (like Logic's): the automation rows of the track headers, the
// sub-lanes' headers, and the curves on the lanes, drawn and edited with the pointer.

#include <UI/TracksArea.h>
#include <UI/QuickHelp.h>
#include <CZ/AK/AKApp.h>
#include <CZ/Core/CZTime.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkRRect.h>
#include <algorithm>
#include <cmath>

using namespace CZ;

namespace LV
{

using namespace Theme;
using K = AutoTarget::Kind;

SkColor AutoColor(const AutoTarget &target, bool plays) noexcept
{
    if (!plays)
        return AutoDisabled;

    switch (target.kind)
    {
    case K::Volume: return AutoVolume;
    case K::Pan: return AutoPan;
    case K::Mute: return AutoMute;
    case K::Send: return AutoSend;
    case K::Plugin: return AutoPlugin;
    }

    return AutoPlugin;
}

static bool HasAutomation(const Track &t) noexcept
{
    return std::any_of(t.automation.begin(), t.automation.end(), [](const AutoLane &l){ return !l.points.empty(); });
}

// A popup of the automation row: a dark rounded box, its text and a small arrow on its right
static void DrawPopup(SkCanvas &c, const SkRect &r, SkColor fill, const std::string &text, SkColor color, bool arrow = true, float indent = 0.f)
{
    FillRRect(c, r, 3.f, fill);
    const SkFont font { Font(10.5f, Weight::Medium) };
    const float textRight { r.right() - (arrow ? 12.f : 5.f) }, textLeft { r.left() + 5.f + indent };
    DrawText(c, Elide(text, font, textRight - textLeft), textLeft, CenterBaseline(font, r.top(), r.height()), font, color);

    if (!arrow)
        return;

    const float cx { r.right() - 7.f }, cy { r.centerY() };
    SkPathBuilder tri;
    tri.moveTo(cx - 3.f, cy - 1.5f);
    tri.lineTo(cx + 3.f, cy - 1.5f);
    tri.lineTo(cx, cy + 2.f);
    tri.close();
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(SkColorSetA(color, 0xC0));
    c.drawPath(tri.detach(), p);
}

/* -------------------------------------------- Menus -------------------------------------------- */

void ShowAutoParamMenu(Session &session, uint64_t trackId, const AutoTarget &current, std::function<void(const AutoTarget &)> pick,
                       const CZInputEvent *event, bool trackLane)
{
    const Project &p { session.project };
    const Track *t { p.track(trackId) };

    if (!t || !session.showMenu)
        return;

    // Those with automation are marked (like Logic's)
    const auto title { [t, &p](const AutoTarget &target) {
        std::string name { p.autoName(*t, target) };

        if (target.kind == K::Plugin)
            name = name.substr(name.find(": ") == std::string::npos ? 0 : name.find(": ") + 2);

        return t->automates(target) ? name + "  •" : name;
    } };

    std::vector<MenuItem> items;
    const bool off { trackLane && t->autoDisplayOff };

    // The track's lane: no automation shown, or the next parameter that has some (⌃⇧Y, ⌃Y)
    if (trackLane)
    {
        Session *s { &session };
        items.push_back({ "Display Off", [s, trackId]{ s->project.setAutoDisplayOff(trackId, true); }, true, off });
        items.push_back({ "Cycle Through", [s]{ s->ask("auto-next"); }, HasAutomation(*t) });
        items.push_back({});
    }

    for (const AutoTarget target : { AutoTarget { K::Volume }, AutoTarget { K::Pan }, AutoTarget { K::Mute } })
        items.push_back({ title(target), [pick, target]{ pick(target); }, true, !off && current == target });

    if (!t->sends.empty())
        items.push_back({});

    for (const Send &s : t->sends)
    {
        const AutoTarget target { K::Send, s.id };
        items.push_back({ p.autoName(*t, target) + (t->automates(target) ? "  •" : ""), [pick, target]{ pick(target); }, true, !off && current == target });
    }

    // A plug-in: an item that opens the menu of its parameters
    std::vector<std::pair<std::string, uint64_t>> plugins;

    if (t->instrumentTrack() && t->instrument.instance)
        plugins.emplace_back(t->instrument.name, 0);

    for (const auto &slot : t->plugins)
        if (slot.instance)
            plugins.emplace_back(slot.name, slot.id);

    if (!plugins.empty())
        items.push_back({});

    for (const auto &[name, slotId] : plugins)
    {
        bool used { false }, here { !off && current.kind == K::Plugin && current.id == slotId };

        for (const auto &l : t->automation)
            used |= l.target.kind == K::Plugin && l.target.id == slotId && !l.points.empty();

        Session *s { &session };
        const uint64_t id { slotId };
        items.push_back({ name + (used ? "  •" : "") + "  ›", [s, trackId, id, current, pick]{
            const Project &p { s->project };
            const Track *t { p.track(trackId) };

            if (!t)
                return;

            std::vector<MenuItem> params;

            for (const AutoTarget &target : p.autoTargets(*t))
            {
                if (target.kind != K::Plugin || target.id != id)
                    continue;

                std::string name { p.autoName(*t, target) };
                name = name.substr(name.find(": ") == std::string::npos ? 0 : name.find(": ") + 2);
                params.push_back({ name + (t->automates(target) ? "  •" : ""), [pick, target]{ pick(target); }, true, current == target });
            }

            if (params.empty())
                params.push_back({ "No Parameters", nullptr, false });

            s->menuBelow.setEmpty();
            s->showMenu(params, nullptr);
        }, true, here });
    }

    session.showMenu(items, event);
}

/* ------------------------------------------- AutoRow ------------------------------------------- */

AutoRow::AutoRow(Session &session, uint64_t trackId, int sub, AKNode *parent) noexcept :
    Canvas(parent),
    m_session(session),
    m_id(trackId),
    m_sub(sub)
{
    if (m_sub >= 0)
    {
        layout().setFlexShrink(0.f);

        if (const Track *t { m_session.project.track(m_id) })
            layout().setHeight(m_session.project.laneHeight(*t));
    }

    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        const Parts r { parts(size()) };
        const SkPoint p { pointerPos() };

        if (r.chevron.contains(p.x(), p.y()))
            return { "Automation Lanes", "Shows or hides more lanes of automation below the track, each with a parameter of its own. "
                                         "Option-click: a lane for every parameter with automation." };

        if (r.mode.contains(p.x(), p.y()))
            return { "Automation Mode", "How the track's automation plays and records. Off: it's ignored. Read: it moves the controls. "
                                        "Touch: moving a control while playing records it, and letting go goes back to what was there. "
                                        "Latch: like Touch, but the last value stays until you stop. Write: records over everything as it plays." };

        if (m_hoverParam && r.power.contains(p.x(), p.y()))
            return { "Automation On/Off", "Turns this parameter's automation off (its curve turns gray and it doesn't play) or on again. Its points stay." };

        if (r.param.contains(p.x(), p.y()))
            return { "Automation Parameter", "What the lane shows: volume, pan, mute, a send or a plug-in's parameter. Those with automation are marked with a dot. "
                                             "Display Off (⌃⇧Y) shows none; Cycle Through (⌃Y) shows the next one with automation." };

        if (r.value.contains(p.x(), p.y()))
            return { "Automation Value", "The parameter's value now. Drag it up or down to move the whole curve (or the control, if there's no automation)." };

        if (m_sub >= 0 && r.remove.contains(p.x(), p.y()))
            return { "Remove Lane", "Hides this lane. Its automation stays." };

        if (m_sub >= 0 && r.add.contains(p.x(), p.y()))
            return { "Add Lane", "Shows one more lane, with a parameter that has automation if there's one not shown." };

        if (m_sub >= 0)
            return { "Automation Lane", "A lane of the track's automation. Drag its header up or down to move it among the others." };

        return { "Automation Lane", "A lane of the track's automation. Click a line to add a point, drag points to move them." };
    });
}

const AutoTarget *AutoRow::target() const noexcept
{
    const Track *t { m_session.project.track(m_id) };

    if (!t)
        return nullptr;

    if (m_sub < 0)
        return &t->autoShown;

    return size_t(m_sub) < t->autoSubLanes.size() ? &t->autoSubLanes[size_t(m_sub)] : nullptr;
}

AutoRow::Parts AutoRow::parts(const SkSize &s) const noexcept
{
    Parts r;

    if (m_sub < 0)
    {
        const float w { s.width() }, h { s.height() };
        r.chevron = SkRect::MakeXYWH(0.f, 0.f, 14.f, h);
        r.mode = SkRect::MakeXYWH(16.f, 0.f, 50.f, h);
        r.value = SkRect::MakeLTRB(w - 60.f, 0.f, w, h);
        r.param = SkRect::MakeLTRB(70.f, 0.f, r.value.left() - 4.f, h);
        r.power = SkRect::MakeXYWH(r.param.left(), 0.f, 18.f, h);
        return r;
    }

    // A sub-lane's header: in line with the row of its track's header
    const float w { s.width() - 8.f };
    const float top { std::round((s.height() - Height) * 0.5f) };
    // Remove at its top left, add at its bottom left (like Logic's ⊗ and ⊕)
    r.remove = SkRect::MakeXYWH(10.f, 6.f, 16.f, 16.f);
    r.add = SkRect::MakeXYWH(10.f, s.height() - 22.f, 16.f, 16.f);
    r.value = SkRect::MakeLTRB(w - 60.f, top, w, top + Height);
    r.param = SkRect::MakeLTRB(78.f + 70.f, top, r.value.left() - 4.f, top + Height); // Under the track's popup
    r.power = SkRect::MakeXYWH(r.param.left(), top, 18.f, Height);
    return r;
}

SkIRect AutoRow::world(const SkRect &rect) const noexcept
{
    const SkIRect w { worldRect() };
    return SkIRect::MakeXYWH(w.x() + int(rect.left()), w.y() + int(rect.top()), int(rect.width()), int(rect.height()));
}

std::string AutoRow::valueText() const
{
    const Track *t { m_session.project.track(m_id) };
    const AutoTarget *target { this->target() };

    if (!t || !target || (m_sub < 0 && t->autoDisplayOff))
        return {};

    const float v { m_session.autoValueNow(*t, *target) };
    return v < 0.f ? std::string("—") : m_session.project.autoText(*t, *target, v);
}

void AutoRow::update() noexcept
{
    if (valueText() != m_shown)
        redraw();
}

void AutoRow::draw(SkCanvas &c, const SkSize &s)
{
    const Project &p { m_session.project };
    const Track *t { p.track(m_id) };
    const AutoTarget *target { this->target() };
    const Parts r { parts(s) };

    if (m_sub >= 0)
    {
        FillRect(c, SkRect::MakeWH(s.width(), s.height()), AutoSubLane);
        setOpaque();
        FillRect(c, SkRect::MakeXYWH(0.f, s.height() - 1.f, s.width(), 1.f), HeaderSeparator);

        // Remove (a filled ⊗) and add (⊕), while the pointer is over it
        if (m_hover)
        {
            SkPaint paint;
            paint.setAntiAlias(true);
            paint.setColor(0xFFE0E0E0);
            const SkPoint x { r.remove.centerX(), r.remove.centerY() };
            c.drawCircle(x.x(), x.y(), 6.5f, paint);
            paint.setColor(AutoSubLane);
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setStrokeWidth(1.5f);
            paint.setStrokeCap(SkPaint::kRound_Cap);
            c.drawLine(x.x() - 2.5f, x.y() - 2.5f, x.x() + 2.5f, x.y() + 2.5f, paint);
            c.drawLine(x.x() - 2.5f, x.y() + 2.5f, x.x() + 2.5f, x.y() - 2.5f, paint);

            const SkPoint a { r.add.centerX(), r.add.centerY() };
            paint.setColor(0xFFE0E0E0);
            paint.setStrokeWidth(1.2f);
            c.drawCircle(a.x(), a.y(), 6.5f, paint);
            c.drawLine(a.x() - 3.f, a.y(), a.x() + 3.f, a.y(), paint);
            c.drawLine(a.x(), a.y() - 3.f, a.x(), a.y() + 3.f, paint);
        }
    }

    if (!t || !target)
        return;

    const bool plays { t->autoMode != AutoMode::Off };

    if (m_sub < 0)
    {
        // The disclosure triangle: its sub-lanes
        const float cx { r.chevron.centerX() }, cy { r.chevron.centerY() };
        SkPathBuilder tri;

        if (t->autoSubLanesOpen)
        {
            tri.moveTo(cx - 4.f, cy - 2.f);
            tri.lineTo(cx + 4.f, cy - 2.f);
            tri.lineTo(cx, cy + 3.f);
        }
        else
        {
            tri.moveTo(cx - 2.f, cy - 4.f);
            tri.lineTo(cx + 3.f, cy);
            tri.lineTo(cx - 2.f, cy + 4.f);
        }

        tri.close();
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setColor(TextSecondary);
        c.drawPath(tri.detach(), paint);

        // The mode, in its color (Read: green text without automation, a green box with it)
        SkColor fill { AutoPopup }, text { Text };

        switch (t->autoMode)
        {
        case AutoMode::Off: text = TextSecondary; break;
        case AutoMode::Read:
            if (HasAutomation(*t))
                fill = AutoReadOn;
            else
                text = AutoReadText;
            break;
        case AutoMode::Touch: fill = AutoTouch; break;
        case AutoMode::Latch: fill = AutoLatch; break;
        case AutoMode::Write: fill = AutoWrite; break;
        }

        DrawPopup(c, r.mode, fill, AutoModeName(t->autoMode), text);
    }

    // Display Off: no parameter. Off: gray, its On/Off button showing (it shows on hover too, like Logic's)
    const AutoLane *lane { t->lane(*target) };
    const bool laneOff { lane && lane->off };

    if (m_sub < 0 && t->autoDisplayOff)
        DrawPopup(c, r.param, AutoPopup, "Display Off", TextSecondary);
    else if (m_hoverParam || laneOff)
    {
        DrawPopup(c, r.param, AutoPopup, p.autoName(*t, *target), AutoColor(*target, plays && !laneOff), true, r.power.width());
        DrawPlate(c, r.power, laneOff ? 0xFF4A4A4A : Accent, 3.f, false, true);

        // The power glyph
        SkPaint pen;
        pen.setAntiAlias(true);
        pen.setStyle(SkPaint::kStroke_Style);
        pen.setStrokeWidth(1.3f);
        pen.setStrokeCap(SkPaint::kRound_Cap);
        pen.setColor(laneOff ? TextSecondary : Text);
        const float cx { r.power.centerX() }, cy { r.power.centerY() + 0.5f };
        c.drawArc(SkRect::MakeXYWH(cx - 4.5f, cy - 4.5f, 9.f, 9.f), -60.f, 300.f, false, pen);
        c.drawLine(cx, cy - 6.f, cx, cy - 1.5f, pen);
    }
    else
        DrawPopup(c, r.param, AutoPopup, p.autoName(*t, *target), AutoColor(*target, plays));

    m_shown = valueText();
    FillRRect(c, r.value, 3.f, AutoPopup);
    const SkFont font { Font(10.5f, Weight::Medium) };
    DrawText(c, Elide(m_shown, font, r.value.width() - 8.f), r.value.right() - 5.f, CenterBaseline(font, r.value.top(), r.value.height()), font, Text, Align::Right);
}

void AutoRow::pointerEnterEvent(const CZPointerEnterEvent &e)
{
    Canvas::pointerEnterEvent(e);
    m_hover = true;
    redraw();
}

void AutoRow::pointerLeaveEvent(const CZPointerLeaveEvent &e)
{
    Canvas::pointerLeaveEvent(e);
    m_hover = false;
    m_hoverParam = false;
    redraw();
}

void AutoRow::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);
    Project &project { m_session.project };

    if (!e.pressed)
    {
        if (e.button == BTN_LEFT && m_reordering)
        {
            // Moved by as many lanes as it was dragged
            m_reordering = false;
            grabPointer(false);
            const Track *t { project.track(m_id) };
            const float step { t ? project.laneHeight(*t) : 1.f };
            const int by { int(std::lround((AKApp::Get()->pointer().pos().y() - m_reorderY) / std::max(1.f, step))) };

            if (t && by != 0)
            {
                const int to { std::clamp(m_sub + by, 0, int(t->autoSubLanes.size()) - 1) };
                Session *s { &m_session };
                const uint64_t id { m_id };
                const int from { m_sub };

                if (m_session.later)
                    m_session.later([s, id, from, to]{ s->project.moveAutoSubLane(id, size_t(from), size_t(to)); });
            }

            return;
        }

        if (e.button == BTN_LEFT && m_trimming)
        {
            m_trimming = false;
            grabPointer(false);

            if (m_trimmed && !m_trimValues.empty())
                project.commitAutomation(false);

            if (const AutoTarget *target { this->target() }; target && m_trimValues.empty())
                m_session.touchControl(m_id, *target, false);
        }

        return;
    }

    m_session.onGrab.notify();
    m_session.onEndEditing.notify();
    project.selectTrack(m_id);

    if (e.button != BTN_LEFT)
        return;

    const Parts r { parts(size()) };
    const SkPoint pt { pointerPos() };
    const Track *t { project.track(m_id) };
    const AutoTarget *target { this->target() };
    const uint64_t id { m_id };
    const int sub { m_sub };
    Session *s { &m_session };

    if (!t || !target)
        return;

    // What adds or removes lanes rebuilds the headers (this one too): later
    const auto later { [this](std::function<void()> fn){ if (m_session.later) m_session.later(std::move(fn)); } };

    if (m_sub < 0 && r.chevron.contains(pt.x(), pt.y()))
    {
        // Option: a lane for each parameter with automation (Logic's Reset Automation Subtracks)
        if (Alt())
        {
            later([s, id]{ s->project.showUsedAutoLanes(id); });
            return;
        }

        const bool open { !t->autoSubLanesOpen };
        later([s, id, open]{ s->project.setAutoSubLanesOpen(id, open); });
        return;
    }

    // The On/Off button over the parameter: the lane plays or not
    if (m_hoverParam && r.power.contains(pt.x(), pt.y()) && !(m_sub < 0 && t->autoDisplayOff))
    {
        if (const AutoLane *l { t->lane(*target) }; l && !l->points.empty())
        {
            const AutoTarget what { *target };
            const bool off { !l->off };
            later([s, id, what, off]{ s->project.setAutoLaneOff(id, what, off); });
        }

        return;
    }

    if (m_sub >= 0 && r.remove.contains(pt.x(), pt.y()))
    {
        later([s, id, sub]{ s->project.removeAutoSubLane(id, size_t(sub)); });
        return;
    }

    if (m_sub >= 0 && r.add.contains(pt.x(), pt.y()))
    {
        later([s, id]{ s->project.addAutoSubLane(id); });
        return;
    }

    if (m_sub < 0 && r.mode.contains(pt.x(), pt.y()))
    {
        std::vector<MenuItem> items;

        for (const AutoMode mode : { AutoMode::Off, AutoMode::Read, AutoMode::Touch, AutoMode::Latch, AutoMode::Write })
            items.push_back({ AutoModeName(mode), [s, id, mode]{ s->project.setAutoMode(id, mode); }, true, t->autoMode == mode });

        m_session.menuBelow = world(r.mode);

        if (m_session.showMenu)
            m_session.showMenu(items, &e);
        return;
    }

    if (r.param.contains(pt.x(), pt.y()))
    {
        m_session.menuBelow = world(r.param);
        ShowAutoParamMenu(m_session, m_id, *target, [s, id, sub](const AutoTarget &pick){
            if (sub < 0)
                s->project.showAutomation(id, pick);
            else
                s->project.setAutoSubLane(id, size_t(sub), pick);
        }, &e, m_sub < 0);
        return;
    }

    if (r.value.contains(pt.x(), pt.y()) && !(m_sub < 0 && t->autoDisplayOff))
    {
        // Moves the whole curve (Logic's trim), or the control if there's none
        m_trimming = true;
        m_trimmed = false;
        m_trimY = AKApp::Get()->pointer().pos().y();
        m_trimValues.clear();

        if (const AutoLane *l { t->lane(*target) }; l && !l->points.empty())
            for (const AutoPoint &p : l->points)
                m_trimValues.push_back(p.value);
        else
        {
            m_trimControl = m_session.autoValueNow(*t, *target);
            m_session.touchControl(m_id, *target, true);
        }

        grabPointer(true);
        return;
    }

    // Elsewhere on a sub-lane's header: dragged, it moves among the others
    if (m_sub >= 0)
    {
        m_reordering = true;
        m_reorderY = AKApp::Get()->pointer().pos().y();
        grabPointer(true);
    }
}

void AutoRow::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    Canvas::pointerMoveEvent(e);

    // The On/Off button shows while the pointer is over the parameter (of a lane with points)
    {
        const SkPoint p { pointerPos() };
        const Track *t { m_session.project.track(m_id) };
        const AutoTarget *target { this->target() };
        const bool over { t && target && t->automates(*target) && parts(size()).param.contains(p.x(), p.y()) && !m_trimming };

        if (over != m_hoverParam)
        {
            m_hoverParam = over;
            redraw();
        }
    }

    if (!m_trimming)
        return;

    Project &project { m_session.project };
    const AutoTarget *target { this->target() };

    if (!target)
        return;

    const AutoTarget t { *target };
    const float delta { (m_trimY - AKApp::Get()->pointer().pos().y()) / (Shift() || Ctrl() ? 600.f : 150.f) };

    if (m_trimValues.empty())
    {
        project.setAutoControlValue(m_id, t, m_trimControl + delta);
        redraw();
        return;
    }

    AutoLane *l { project.track(m_id) ? project.track(m_id)->lane(t) : nullptr };

    if (!l || l->points.size() != m_trimValues.size())
        return;

    if (!m_trimmed)
    {
        project.pushUndo();
        m_trimmed = true;
        l = project.track(m_id)->lane(t);
    }

    for (size_t i = 0; i < m_trimValues.size(); i++)
        l->points[i].value = std::clamp(m_trimValues[i] + delta, 0.f, 1.f);

    project.changed(Project::Automation);
}

/* ---------------------------------------- The lanes -------------------------------------------- */

const AutoTarget *Workspace::laneTarget(const Track &track, int sub) const noexcept
{
    if (sub < 0)
        return &track.autoShown;

    return size_t(sub) < track.autoSubLanes.size() ? &track.autoSubLanes[size_t(sub)] : nullptr;
}

// The curve's room in a lane: a track's lane below its regions' name strip
static void CurveRoom(const Workspace::Lane &lane, float &top, float &bottom) noexcept
{
    top = lane.top + (lane.sub < 0 ? RegionNameStrip + 4.f : 6.f);
    bottom = lane.top + lane.height - 6.f;
}

float Workspace::valueY(float value, const Lane &lane) const noexcept
{
    float top, bottom;
    CurveRoom(lane, top, bottom);
    return bottom - std::clamp(value, 0.f, 1.f) * (bottom - top);
}

float Workspace::yValue(float y, const Lane &lane) const noexcept
{
    float top, bottom;
    CurveRoom(lane, top, bottom);
    return std::clamp((bottom - y) / std::max(1.f, bottom - top), 0.f, 1.f);
}

float Workspace::quantize(const Track &track, const AutoTarget &target, float value) const
{
    value = std::clamp(value, 0.f, 1.f);

    if (target.kind == K::Mute)
        return value >= 0.5f ? 1.f : 0.f;

    int index;
    const ParamSource *source { m_session.project.autoSource(track, target, &index) };

    if (source && index >= 0)
        if (const PluginParam &p { source->params()[size_t(index)] }; p.stepped && p.max > p.min)
        {
            const double steps { p.max - p.min };
            return float(std::round(double(value) * steps) / steps);
        }

    return value;
}

std::vector<AutoPoint> Workspace::displayPoints(const Track &track, const AutoTarget &target) const
{
    const AutoLane *l { track.lane(target) };
    std::vector<AutoPoint> points;

    if (l)
        points = l->points;

    // What's being written replaces what was there, up to where it got
    for (const auto &pass : m_session.autoPasses())
        if (pass.trackId == track.id && pass.target == target && !pass.points.empty())
        {
            const int64_t from { pass.from }, to { std::max(pass.points.back().frame, m_session.playhead()) };
            std::erase_if(points, [from, to](const AutoPoint &p){ return p.frame >= from && p.frame <= to; });
            std::vector<AutoPoint> written { pass.points };
            written.push_back({ to, pass.value });

            for (auto &p : written)
                p.selected = false;

            points.insert(std::upper_bound(points.begin(), points.end(), from, [](int64_t f, const AutoPoint &p){ return f < p.frame; }),
                          written.begin(), written.end());
        }

    return points;
}

void Workspace::drawAutomation(SkCanvas &c, const Track &track, const AutoTarget &target, const Lane &lane, float width, bool ghosts)
{
    const Project &p { m_session.project };
    const AutoLane *own { track.lane(target) };
    const bool trackPlays { track.autoMode != AutoMode::Off && !(track.mute && target.kind != K::Mute) };
    const bool plays { trackPlays && !(own && own->off) };
    const SkColor color { AutoColor(target, plays) };
    const bool stepped { p.autoStepped(track, target) };
    float top, bottom;
    CurveRoom(lane, top, bottom);

    c.save();
    c.clipRect(SkRect::MakeLTRB(0.f, lane.top, width, lane.top + lane.height - 1.f));

    // Faint, the other parameters with automation that no lane shows (like Logic's)
    if (ghosts)
        for (const AutoLane &l : track.automation)
        {
            if (l.points.empty() || l.target == target ||
                std::find(track.autoSubLanes.begin(), track.autoSubLanes.end(), l.target) != track.autoSubLanes.end())
                continue;

            SkPathBuilder ghost;
            const auto at { [&](const AutoPoint &pt){ return SkPoint::Make(float(m_session.frameToX(pt.frame)), valueY(pt.value, lane)); } };
            ghost.moveTo(0.f, valueY(l.points.front().value, lane));

            for (const AutoPoint &pt : l.points)
                ghost.lineTo(at(pt));

            ghost.lineTo(width, valueY(l.points.back().value, lane));
            SkPaint paint;
            paint.setAntiAlias(true);
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setStrokeWidth(1.f);
            paint.setColor(SkColorSetA(AutoColor(l.target, trackPlays && !l.off), 0x40));
            c.drawPath(ghost.detach(), paint);
        }

    const std::vector<AutoPoint> points { displayPoints(track, target) };
    const SkFont labelFont { Font(9.5f, Weight::Bold) };

    // No points: a gray line where the control is, and its value
    if (points.empty())
    {
        const float v { m_session.autoValueNow(track, target) };

        if (v >= 0.f)
        {
            const float y { std::round(valueY(v, lane)) + 0.5f };
            FillRect(c, SkRect::MakeLTRB(0.f, y - 0.5f, width, y + 0.5f), AutoEmptyLine);

            // Its value at the project's start (drawn in tiles: at the view's left, each would have it)
            DrawText(c, p.autoText(track, target, v), float(m_session.frameToX(0)) + 6.f, y - 4.f, labelFont, SkColorSetA(AutoDisabled, 0xB0));
        }

        c.restore();
        return;
    }

    // The curve: before the first point its value, after the last one its value, thinner
    const double x0 { m_session.frameToX(0) };
    SkPathBuilder line, fill, after;
    const auto xOf { [&](int64_t frame){ return float(std::clamp(m_session.frameToX(frame), -16.0, double(width) + 16.0)); } };

    const float firstY { valueY(points.front().value, lane) };
    line.moveTo(float(std::max(x0, -16.0)), firstY);
    line.lineTo(xOf(points.front().frame), firstY);

    // The segments between selected points are drawn white over it
    SkPathBuilder selectedSegments;

    for (size_t i = 0; i + 1 < points.size(); i++)
    {
        const AutoPoint &a { points[i] }, &b { points[i + 1] };
        const float ax { xOf(a.frame) }, bx { xOf(b.frame) };
        const float ay { valueY(a.value, lane) }, by { valueY(b.value, lane) };

        const bool step { stepped || a.step };

        if (bx < -16.f || ax > width + 16.f)
        {
            line.lineTo(bx, step ? ay : by);

            if (step)
                line.lineTo(bx, by);

            continue;
        }

        SkPathBuilder &seg { line };
        const bool white { a.selected && b.selected };

        if (step)
        {
            if (white)
                selectedSegments.moveTo(ax, ay);

            seg.lineTo(bx, ay);
            seg.lineTo(bx, by);

            if (white)
            {
                selectedSegments.lineTo(bx, ay);
                selectedSegments.lineTo(bx, by);
            }

            continue;
        }

        // The part in view: where the segment crosses the view's ends (just outside it), its value
        // there. Clamping its points' x alone would tilt it (it's drawn in tiles, whose ends are
        // in view)
        const double xa { m_session.frameToX(a.frame) }, xb { m_session.frameToX(b.frame) };
        const double t0 { xb > xa && xa < -16.0 ? (-16.0 - xa) / (xb - xa) : 0.0 };
        const double t1 { xb > xa && xb > double(width) + 16.0 ? (double(width) + 16.0 - xa) / (xb - xa) : 1.0 };
        const bool curved { std::abs(a.curve) > 1e-3f };
        const auto at { [&](double t) {
            const float shape { curved ? AutoBend(float(t), a.curve) : float(t) };
            return SkPoint::Make(float(xa + (xb - xa) * t), valueY(a.value + (b.value - a.value) * shape, lane));
        } };

        const SkPoint start { at(t0) };
        seg.lineTo(start);

        if (white)
            selectedSegments.moveTo(start);

        // A curve: a vertex every few pixels
        const float shown { float((xb - xa) * (t1 - t0)) };
        const int steps { curved && shown > 2.f ? std::clamp(int(shown / 3.f), 4, 256) : 1 };

        for (int k = 1; k <= steps; k++)
        {
            const SkPoint q { at(t0 + (t1 - t0) * double(k) / double(steps)) };
            seg.lineTo(q);

            if (white)
                selectedSegments.lineTo(q);
        }

        // Past the view: on to the next point (out of view)
        if (t1 < 1.0)
        {
            seg.lineTo(bx, by);

            if (white)
                selectedSegments.lineTo(bx, by);
        }
    }

    const float lastX { xOf(points.back().frame) }, lastY { valueY(points.back().value, lane) };

    // The fill under it: from the bottom (pan: from the center)
    {
        const float base { target.kind == K::Pan ? valueY(0.5f, lane) : bottom };
        SkPath path { line.snapshot() };
        SkPathBuilder area { path };
        area.lineTo(width + 16.f, lastY);
        area.lineTo(width + 16.f, base);
        area.lineTo(float(std::max(x0, -16.0)), base);
        area.close();
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setColor(SkColorSetA(color, plays ? 0x1C : 0x10));
        c.drawPath(area.detach(), paint);
    }

    SkPaint stroke;
    stroke.setAntiAlias(true);
    stroke.setStyle(SkPaint::kStroke_Style);
    stroke.setStrokeJoin(SkPaint::kRound_Join);
    stroke.setStrokeWidth(1.5f);
    stroke.setColor(color);
    c.drawPath(line.detach(), stroke);

    if (selectedSegments.countPoints() > 0)
    {
        stroke.setColor(0xFFFFFFFF);
        c.drawPath(selectedSegments.detach(), stroke);
    }

    // After the last point: thinner and dimmer
    if (lastX < width)
    {
        stroke.setStrokeWidth(1.f);
        stroke.setColor(SkColorSetA(color, 0x8C));
        after.moveTo(lastX, lastY);
        after.lineTo(width + 16.f, lastY);
        c.drawPath(after.detach(), stroke);
    }

    // The line through the point under the pointer (or dragged)
    const bool hoverHere { m_hoverTrack == track.id && m_hoverTarget == target && m_hoverLane.sub == lane.sub };

    if (hoverHere && m_hoverPoint >= 0 && size_t(m_hoverPoint) < points.size())
    {
        const float hx { std::round(xOf(points[size_t(m_hoverPoint)].frame)) + 0.5f };
        FillRect(c, SkRect::MakeLTRB(hx - 0.5f, lane.top, hx + 0.5f, lane.top + lane.height - 1.f), SkColorSetA(color, 0x70));
    }

    // The points, and their values beside them where there's room (above peaks, below dips)
    float lastLabelRight { -1e9f };
    SkPaint dot, ring;
    dot.setAntiAlias(true);
    ring.setAntiAlias(true);
    ring.setColor(0xD0101010);
    const bool labels { lane.height >= 44.f };

    for (size_t i = 0; i < points.size(); i++)
    {
        const AutoPoint &pt { points[i] };
        const float x { xOf(pt.frame) }, y { valueY(pt.value, lane) };

        if (x < -40.f || x > width + 40.f)
            continue;

        const float r { pt.selected ? 3.f : 2.3f };
        c.drawCircle(x, y, r + 1.f, ring);
        dot.setColor(pt.selected ? 0xFFFFFFFF : color);
        c.drawCircle(x, y, r, dot);

        if (!labels)
            continue;

        // Only where the value changes (a hold's second point says nothing new)
        const float prev { i > 0 ? points[i - 1].value : -1.f }, next { i + 1 < points.size() ? points[i + 1].value : -1.f };

        if (i > 0 && std::abs(prev - pt.value) < 1e-4f)
            continue;

        const std::string text { p.autoText(track, target, pt.value) };
        const float w { TextWidth(text, labelFont) };
        const float lx { x + 5.f };

        if (lx < lastLabelRight + 4.f)
            continue;

        const bool dip { (prev >= 0.f && prev > pt.value) || (prev < 0.f && next > pt.value) };
        float ly { dip ? y + 13.f : y - 6.f };
        ly = std::clamp(ly, lane.top + 10.f, lane.top + lane.height - 4.f);
        DrawText(c, text, lx, ly, labelFont, pt.selected ? 0xFFFFFFFF : color);
        lastLabelRight = lx + w;
    }

    // The range being selected
    if (m_autoDrag == AutoDrag::Range && m_autoTrack == track.id && m_autoTarget == target && m_autoLane.sub == lane.sub)
    {
        const float rx0 { xOf(std::min(m_rangeFrom, m_rangeTo)) }, rx1 { xOf(std::max(m_rangeFrom, m_rangeTo)) };
        FillRect(c, SkRect::MakeLTRB(rx0, lane.top, std::max(rx1, rx0 + 1.f), lane.top + lane.height - 1.f), 0x30FFFFFF);
    }

    c.restore();
}

void Workspace::drawAutoHelpTag(SkCanvas &c, const SkSize &s)
{
    // While a point or a segment is dragged: where it is and its value (like Logic's help tag)
    if (m_autoDrag != AutoDrag::Points && m_autoDrag != AutoDrag::Segment && m_autoDrag != AutoDrag::Bend)
        return;

    const Project &p { m_session.project };
    const Track *t { p.track(m_autoTrack) };
    const AutoLane *l { t ? t->lane(m_autoTarget) : nullptr };

    if (!l || m_autoGrab < 0 || size_t(m_autoGrab) >= l->points.size())
        return;

    const AutoPoint &pt { l->points[size_t(m_autoGrab)] };
    const auto &st { p.state() };
    const int64_t ppq { Ppq };
    const int64_t beat { ppq * 4 / std::max(1, st.sigDen) }, bar { beat * st.sigNum }, division { ppq / 4 };
    int64_t tick { std::max<int64_t>(0, p.framesToTicks(pt.frame)) };
    const int64_t bars { tick / bar };
    tick -= bars * bar;
    const int64_t beats { tick / beat };
    tick -= beats * beat;
    const int64_t divs { tick / division };
    tick -= divs * division;
    const std::string position { std::to_string(bars + 1) + " " + std::to_string(beats + 1) + " " + std::to_string(divs + 1) + " " + std::to_string(tick + 1) };

    std::string name { p.autoName(*t, m_autoTarget) };
    std::string value { p.autoText(*t, m_autoTarget, pt.value) };

    if (m_autoDrag == AutoDrag::Bend)
    {
        name = "Curve";
        value = std::to_string(int(std::lround(pt.curve * 100.f)));
    }

    const SkFont label { Font(10.5f) }, bold { Font(10.5f, Weight::Semibold) };
    constexpr float Pad { 7.f }, Line { 15.f };
    const float column { std::max(TextWidth("Position:", label), TextWidth(name + ":", label)) + 8.f };
    const float width { column + std::max(TextWidth(position, bold), TextWidth(value, bold)) + Pad * 2.f };
    const float height { Line * 2.f + Pad * 2.f - 3.f };

    // Below the lane, at the point (above it if there's no room)
    const float px { float(m_session.frameToX(pt.frame)) };
    float x { std::clamp(px - width * 0.5f, 4.f, s.width() - width - 4.f) };
    float y { m_autoLane.top + m_autoLane.height + 4.f };

    if (y + height > s.height() - 4.f)
        y = m_autoLane.top - height - 4.f;

    x = std::max(x, 4.f);
    y = std::max(y, 4.f);
    const SkRect box { SkRect::MakeXYWH(x, y, width, height) };
    FillRRect(c, box.makeOffset(0.f, 1.f), 5.f, 0x70000000);
    FillRRect(c, box.makeOutset(1.f, 1.f), 5.5f, HelpTagBorder);
    FillRRect(c, box, 5.f, HelpTag);
    float ty { box.top() + Pad + 9.f };
    DrawText(c, "Position:", box.left() + Pad, ty, label, TextSecondary);
    DrawText(c, position, box.left() + Pad + column, ty, bold, HelpTagPosition);
    ty += Line;
    DrawText(c, name + ":", box.left() + Pad, ty, label, TextSecondary);
    DrawText(c, value, box.left() + Pad + column, ty, bold, 0xFFF0F0F0);
}

/* ------------------------------------------ Editing -------------------------------------------- */

bool Workspace::autoLaneAt(const SkPoint &p, AutoHit &hit) const noexcept
{
    const Project &project { m_session.project };

    if (!project.autoView() || !laneAt(p.y(), hit.lane) || hit.lane.take >= 0)
        return false;

    // A track's lane: its regions' name strip stays theirs
    if (hit.lane.sub < 0 && p.y() < hit.lane.top + 1.f + RegionNameStrip)
        return false;

    const Track &t { project.tracks()[size_t(hit.lane.track)] };
    const AutoTarget *target { laneTarget(t, hit.lane.sub) };

    // Display Off: the track's lane is its regions'
    if (!target || (hit.lane.sub < 0 && t.autoDisplayOff))
        return false;

    hit.target = *target;
    return true;
}

void Workspace::autoHitTest(const SkPoint &p, AutoHit &hit) const
{
    const Track &t { m_session.project.tracks()[size_t(hit.lane.track)] };
    const std::vector<AutoPoint> points { displayPoints(t, hit.target) };
    hit.point = hit.segment = -1;
    hit.onLine = false;

    if (points.empty())
        return;

    // The closest point within reach
    float best { 7.f * 7.f };

    for (size_t i = 0; i < points.size(); i++)
    {
        const float dx { float(m_session.frameToX(points[i].frame)) - p.x() }, dy { valueY(points[i].value, hit.lane) - p.y() };

        if (dx * dx + dy * dy <= best)
        {
            best = dx * dx + dy * dy;
            hit.point = int(i);
        }
    }

    if (hit.point >= 0)
        return;

    // On the line: the curve's height where the pointer is
    const int64_t frame { m_session.xToFrame(p.x()) };
    const float v { AutoValueAt(points, frame, m_session.project.autoStepped(t, hit.target), nullptr) };
    hit.onLine = std::abs(valueY(v, hit.lane) - p.y()) <= 4.f;

    if (frame >= points.front().frame && frame < points.back().frame)
    {
        const auto it { std::upper_bound(points.begin(), points.end(), frame, [](int64_t f, const AutoPoint &q){ return f < q.frame; }) };
        hit.segment = int(it - points.begin()) - 1;
    }
}

bool Workspace::autoPress(const CZPointerButtonEvent &e, const SkPoint &p)
{
    AutoHit hit;

    if (e.button != BTN_LEFT || !autoLaneAt(p, hit))
        return false;

    Project &project { m_session.project };
    const Track &track { project.tracks()[size_t(hit.lane.track)] };
    const uint64_t trackId { track.id };
    project.selectTrack(trackId);
    project.clearRegionSelection();
    m_session.focus = Session::Focus::Tracks;

    // While its points are written they can't be edited
    for (const auto &pass : m_session.autoPasses())
        if (pass.trackId == trackId && pass.target == hit.target)
            return true;

    autoHitTest(p, hit);
    const bool twice { doubleClick() };
    const int64_t frame { m_session.snapAutoFrame(std::max<int64_t>(0, m_session.xToFrame(p.x()))) };
    const float value { quantize(track, hit.target, yValue(p.y(), hit.lane)) };
    const AutoTarget target { hit.target };

    m_autoTrack = trackId;
    m_autoTarget = target;
    m_autoLane = hit.lane;
    m_autoPress = p;
    m_autoGrab = -1;

    const auto select { [&](int index, bool add) {
        AutoLane *l { project.autoLane(trackId, target) };

        if (!add)
            project.clearAutoSelection();

        if (l && index >= 0 && size_t(index) < l->points.size())
            l->points[size_t(index)].selected = add ? !l->points[size_t(index)].selected : true;

        project.onChanged.notify(Project::Automation | Project::Selection);
    } };

    m_forceBend = false;
    const AutoLane *current { track.lane(target) };
    const bool hasPoints { current && !current->points.empty() };

    // The Eraser: deletes the point clicked
    if (m_tool == Tool::Eraser)
    {
        if (hit.point >= 0 && hasPoints && size_t(hit.point) < current->points.size())
        {
            project.pushUndo();
            AutoLane *l { project.autoLane(trackId, target) };
            l->points.erase(l->points.begin() + hit.point);
            project.commitAutomation();
            m_hoverPoint = -1;
        }

        return true;
    }

    // The Pencil: draws points where it goes (what was there goes)
    if (m_tool == Tool::Pencil)
    {
        project.pushUndo();
        AutoLane *l { project.autoLane(trackId, target) };
        project.clearAutoSelection();
        std::erase_if(l->points, [frame](const AutoPoint &pt){ return pt.frame == frame; });
        l->points.push_back({ frame, value });
        std::stable_sort(l->points.begin(), l->points.end(), [](const AutoPoint &a, const AutoPoint &b){ return a.frame < b.frame; });
        m_drawLast = frame;
        m_autoDrag = AutoDrag::Draw;
        project.changed(Project::Automation);
        grabPointer(true);
        return true;
    }

    // The Automation Curve tool: a drag on the line bends it, Option-click makes it stepped (or back)
    if (m_tool == Tool::AutoCurve)
    {
        // Anywhere over the segment (Logic's tool takes it without aiming at the line)
        if (hit.segment < 0 || !hasPoints || size_t(hit.segment) + 1 >= current->points.size())
            return true;

        if (Alt())
        {
            project.pushUndo();
            AutoLane *l { project.autoLane(trackId, target) };
            l->points[size_t(hit.segment)].step = !l->points[size_t(hit.segment)].step;
            project.commitAutomation();
            return true;
        }

        m_forceBend = true;
        m_autoGrab = hit.segment;
        m_autoDrag = AutoDrag::PendingLine;
        grabPointer(true);
        return true;
    }

    // The Automation Select tool: selects, never adds (a click on the line selects its segment)
    if (m_tool == Tool::AutoSelect && hasPoints && hit.point < 0 && hit.onLine && hit.segment >= 0 &&
        size_t(hit.segment) + 1 < current->points.size())
    {
        if (!Shift())
            project.clearAutoSelection();

        AutoLane *l { project.autoLane(trackId, target) };
        l->points[size_t(hit.segment)].selected = true;
        l->points[size_t(hit.segment) + 1].selected = true;
        project.onChanged.notify(Project::Automation | Project::Selection);
        return true;
    }

    // A double click: on a point deletes it, elsewhere adds one
    if (twice && m_tool == Tool::Pointer)
    {
        project.pushUndo();
        AutoLane *l { project.autoLane(trackId, target) };

        if (hit.point >= 0 && size_t(hit.point) < l->points.size())
            l->points.erase(l->points.begin() + hit.point);
        else if (hit.point < 0)
        {
            for (auto &pt : l->points)
                pt.selected = false;

            l->points.push_back({ frame, value, 0.f, true });
        }

        project.commitAutomation();
        m_hoverPoint = -1;
        return true;
    }

    if (hit.point >= 0)
    {
        const AutoLane *l { track.lane(target) };
        const bool wasSelected { l && size_t(hit.point) < l->points.size() && l->points[size_t(hit.point)].selected };

        if (Shift())
            select(hit.point, true);
        else if (!wasSelected)
            select(hit.point, false);

        m_autoGrab = hit.point;
        m_autoDrag = AutoDrag::PendingPoint;
        grabPointer(true);
        return true;
    }

    const AutoLane *l { track.lane(target) };

    // An empty lane: a point where it was clicked, and one at the project's start with its value
    // (it holds until there), like Logic's
    if ((!l || l->points.empty()) && m_tool == Tool::AutoSelect)
        return true;

    if (!l || l->points.empty())
    {
        project.pushUndo();
        AutoLane *lane { project.autoLane(trackId, target) };
        project.clearAutoSelection();

        if (frame > 0)
            lane->points.push_back({ 0, value });

        lane->points.push_back({ frame, value, 0.f, true });
        project.commitAutomation();
        return true;
    }

    if (hit.onLine && m_tool == Tool::Pointer)
    {
        // On the line: a click adds a point there, a drag moves the segment (Control-Shift: bends it)
        m_autoGrab = hit.segment;
        m_autoDrag = AutoDrag::PendingLine;
        grabPointer(true);
        return true;
    }

    // Off the line: a drag selects the points in a range (Shift: adds them)
    if (!Shift())
        project.clearAutoSelection();

    m_autoWasSelected.clear();

    for (const AutoPoint &pt : l->points)
        m_autoWasSelected.push_back(pt.selected);

    m_rangeFrom = m_rangeTo = frame;
    m_autoDrag = AutoDrag::PendingRange;
    grabPointer(true);
    return true;
}

void Workspace::autoMove(const SkPoint &p)
{
    Project &project { m_session.project };

    if (m_autoDrag == AutoDrag::None)
    {
        // Hover: the line through the point under the pointer
        AutoHit hit;
        int point { -1 };
        uint64_t trackId { 0 };

        if (autoLaneAt(p, hit))
        {
            autoHitTest(p, hit);
            point = hit.point;
            trackId = project.tracks()[size_t(hit.lane.track)].id;
        }

        if (point != m_hoverPoint || trackId != m_hoverTrack || !(hit.target == m_hoverTarget) || hit.lane.sub != m_hoverLane.sub)
        {
            m_hoverPoint = point;
            m_hoverTrack = trackId;
            m_hoverTarget = hit.target;
            m_hoverLane = hit.lane;
            redraw();
        }

        return;
    }

    Track *track { project.track(m_autoTrack) };

    if (!track)
        return;

    const float dx { p.x() - m_autoPress.x() }, dy { p.y() - m_autoPress.y() };
    const bool moved { std::abs(dx) >= 3.f || std::abs(dy) >= 3.f };

    const auto lane { [&]{ Track *t { project.track(m_autoTrack) }; return t ? t->lane(m_autoTarget) : nullptr; } };

    switch (m_autoDrag)
    {
    case AutoDrag::PendingPoint:
    {
        if (!moved)
            return;

        project.pushUndo();
        AutoLane *l { lane() };

        if (!l)
            return;

        m_autoOrigins.clear();

        for (size_t i = 0; i < l->points.size(); i++)
            if (l->points[i].selected)
                m_autoOrigins.push_back({ i, l->points[i].frame, l->points[i].value });

        m_autoDrag = AutoDrag::Points;
        [[fallthrough]];
    }
    case AutoDrag::Points:
    {
        AutoLane *l { lane() };

        if (!l || m_autoOrigins.empty())
            return;

        // Control: finer (values only)
        const float fine { Ctrl() ? 0.15f : 1.f };
        int64_t shift { int64_t(std::llround(double(dx) / m_session.pxPerSecond * project.sampleRate())) };

        // The grabbed point snaps (Snap Automation), the others keep their distance to it
        for (const AutoOrigin &o : m_autoOrigins)
            if (int(o.index) == m_autoGrab && shift != 0)
                shift = m_session.snapAutoFrame(o.frame + shift) - o.frame;

        // Not past the points that don't move (the order stays)
        for (const AutoOrigin &o : m_autoOrigins)
        {
            for (size_t j = o.index; j-- > 0; )
                if (!l->points[j].selected)
                {
                    shift = std::max(shift, l->points[j].frame - o.frame);
                    break;
                }

            for (size_t j = o.index + 1; j < l->points.size(); j++)
                if (!l->points[j].selected)
                {
                    shift = std::min(shift, l->points[j].frame - o.frame);
                    break;
                }

            shift = std::max(shift, -o.frame);
        }

        float top, bottom;
        CurveRoom(m_autoLane, top, bottom);
        const float dv { -dy / std::max(1.f, bottom - top) * fine };

        for (const AutoOrigin &o : m_autoOrigins)
            if (o.index < l->points.size())
            {
                l->points[o.index].frame = o.frame + shift;
                l->points[o.index].value = quantize(*track, m_autoTarget, o.value + dv);
            }

        m_hoverPoint = m_autoGrab;
        project.changed(Project::Automation);
        return;
    }
    case AutoDrag::PendingLine:
    {
        if (!moved)
            return;

        AutoLane *l { lane() };

        if (!l || m_autoGrab < 0 || size_t(m_autoGrab) + 1 >= l->points.size())
        {
            m_autoDrag = AutoDrag::None;
            grabPointer(false);
            return;
        }

        project.pushUndo();
        l = lane();
        const size_t i { size_t(m_autoGrab) };
        m_autoOrigins = { { i, l->points[i].frame, l->points[i].value }, { i + 1, l->points[i + 1].frame, l->points[i + 1].value } };
        m_bendOrigin = l->points[i].curve;
        m_autoDrag = (m_forceBend || (Ctrl() && Shift())) && !project.autoStepped(*track, m_autoTarget) ? AutoDrag::Bend : AutoDrag::Segment;
        [[fallthrough]];
    }
    case AutoDrag::Segment:
    case AutoDrag::Bend:
    {
        AutoLane *l { lane() };

        if (!l || m_autoOrigins.size() != 2 || m_autoOrigins[1].index >= l->points.size())
            return;

        float top, bottom;
        CurveRoom(m_autoLane, top, bottom);
        const float dv { -dy / std::max(1.f, bottom - top) * (Ctrl() && m_autoDrag == AutoDrag::Segment ? 0.15f : 1.f) };

        if (m_autoDrag == AutoDrag::Bend)
        {
            // Dragged up, the middle of the segment goes up
            const AutoOrigin &a { m_autoOrigins[0] }, &b { m_autoOrigins[1] };
            const float sign { b.value >= a.value ? -1.f : 1.f };
            l->points[a.index].curve = std::clamp(m_bendOrigin + sign * dv, -1.f, 1.f);
            m_autoGrab = int(a.index);
        }
        else
            for (const AutoOrigin &o : m_autoOrigins)
                l->points[o.index].value = quantize(*track, m_autoTarget, o.value + dv);

        project.changed(Project::Automation);
        return;
    }
    case AutoDrag::PendingRange:
        if (!moved)
            return;

        m_autoDrag = AutoDrag::Range;
        [[fallthrough]];
    case AutoDrag::Range:
    {
        AutoLane *l { lane() };
        m_rangeTo = std::max<int64_t>(0, m_session.xToFrame(p.x()));

        if (!l)
            return;

        const int64_t a { std::min(m_rangeFrom, m_rangeTo) }, b { std::max(m_rangeFrom, m_rangeTo) };

        for (size_t i = 0; i < l->points.size(); i++)
            l->points[i].selected = (i < m_autoWasSelected.size() && m_autoWasSelected[i]) || (l->points[i].frame >= a && l->points[i].frame <= b);

        project.onChanged.notify(Project::Automation | Project::Selection);
        return;
    }
    case AutoDrag::Draw:
    {
        // Each point drawn replaces what was between it and the last one
        AutoLane *l { lane() };

        if (!l)
            return;

        const int64_t frame { m_session.snapAutoFrame(std::max<int64_t>(0, m_session.xToFrame(p.x()))) };
        const float value { quantize(*track, m_autoTarget, yValue(p.y(), m_autoLane)) };
        const int64_t a { std::min(frame, m_drawLast) }, b { std::max(frame, m_drawLast) };
        std::erase_if(l->points, [a, b, last = m_drawLast](const AutoPoint &pt){ return pt.frame >= a && pt.frame <= b && pt.frame != last; });
        l->points.push_back({ frame, value });
        std::stable_sort(l->points.begin(), l->points.end(), [](const AutoPoint &x, const AutoPoint &y){ return x.frame < y.frame; });
        m_drawLast = frame;
        project.changed(Project::Automation);
        return;
    }
    case AutoDrag::None:
        return;
    }
}

void Workspace::autoRelease()
{
    Project &project { m_session.project };
    const AutoDrag drag { m_autoDrag };
    m_autoDrag = AutoDrag::None;
    grabPointer(false);

    switch (drag)
    {
    case AutoDrag::PendingLine:
    {
        // A click on the line: a point there, on it
        Track *t { project.track(m_autoTrack) };
        const AutoLane *l { t ? t->lane(m_autoTarget) : nullptr };

        if (!l || l->points.empty())
            break;

        const int64_t frame { m_session.snapAutoFrame(std::max<int64_t>(0, m_session.xToFrame(m_autoPress.x()))) };
        const float value { AutoValueAt(l->points, frame, project.autoStepped(*t, m_autoTarget), nullptr) };
        project.pushUndo();
        project.clearAutoSelection();
        AutoLane *lane { project.autoLane(m_autoTrack, m_autoTarget) };
        lane->points.push_back({ frame, value, 0.f, true });

        // The segment it splits keeps its bend on both sides
        project.commitAutomation();
        break;
    }
    case AutoDrag::Points:
    case AutoDrag::Segment:
    case AutoDrag::Bend:
    case AutoDrag::Draw:
        project.commitAutomation();
        break;
    case AutoDrag::Range:
        redraw();
        break;
    default:
        break;
    }

    m_autoOrigins.clear();
    m_autoWasSelected.clear();
    redraw();
}

}
