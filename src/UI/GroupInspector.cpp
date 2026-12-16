#include <UI/GroupInspector.h>
#include <UI/QuickHelp.h>
#include <UI/Theme.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>

using namespace LV;
using namespace LV::Theme;
using namespace CZ;

static constexpr float TitleHeight { 24.f }, RowHeight { 18.f }, BottomPad { 6.f };

GroupInspector::GroupInspector(Session &session, AKNode *parent) noexcept : AKCanvas(parent), m_session(session)
{
    layout().setFlexShrink(0.f);
    layout().setHeight(0.f);
    setVisible(false);

    m_rows = {
        { "Groups Active" },
        { "On", &Group::on },
        { "Name", nullptr, true },
        { "Settings", nullptr, false, true },
        { "Editing (Selection)", &Group::editing },
        { "Automation Mode", &Group::automation },
        { "Volume", &Group::volume },
        { "Mute", &Group::mute },
        { "Pan", &Group::pan },
        { "Solo", &Group::solo },
        { "Record", &Group::record },
        { "Sends", &Group::sends },
    };

    m_name.setVisible(false);
    m_name.layout().setPositionType(YGPositionTypeAbsolute);
    m_name.layout().setHeight(18.f);
    m_name.onSubmit.subscribe(this, [this](const std::string &){ endRename(true); });
    m_name.onCancel.subscribe(this, [this]{ endRename(false); });
    m_session.onEndEditing.subscribe(this, [this]{ endRename(true); });

    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Selection | Project::MixerCh | Project::Structure))
            rebuild();
    });
    m_session.onGroupShown.subscribe(this, [this]{ rebuild(); });

    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        const int row { rowAt(pointerPos().y()) };

        if (row < 0)
            return { "Group Settings", "The Mixer group's settings: what changing one of its channels changes in the others. Click the title to fold it." };

        static const std::vector<std::pair<std::string, std::string>> Texts {
            { "Groups Active", "Turns all groups on or off (⇧G). Hold G (the Group Clutch) to change a channel by itself." },
            { "On", "Turns this group on or off." },
            { "Name", "The group's name. Click to change it." },
            { "Editing (Selection)", "Selecting a region selects the regions of the group's other tracks in the same range." },
            { "Automation Mode", "Setting a channel's automation mode sets the others'." },
            { "Volume", "Moving a fader moves the others by as many decibels." },
            { "Mute", "Muting a channel mutes the others." },
            { "Pan", "Turning a pan knob turns the others by as much." },
            { "Solo", "Soloing a channel solos the others." },
            { "Record", "Arming a track arms the others." },
            { "Sends", "Changing a send's level changes the same send of the others by as much." },
        };

        const Row &r { m_rows[size_t(row)] };

        for (const auto &[label, text] : Texts)
            if (r.label == label)
                return { r.label, text };

        return { r.label, "" };
    });

    rebuild();
}

const Group *GroupInspector::shown() const noexcept
{
    Project &p { m_session.project };

    if (m_session.shownGroup)
        if (const Group *g { p.group(m_session.shownGroup) })
            return g;

    const Track *t { p.selectedTrack() };
    return t && !t->groups.empty() ? p.group(t->groups.front()) : nullptr;
}

int GroupInspector::rowAt(float y) const noexcept
{
    if (y < TitleHeight || !m_open)
        return -1;

    const int row { int((y - TitleHeight - 3.f) / RowHeight) };
    return row >= 0 && size_t(row) < m_rows.size() ? row : -1;
}

void GroupInspector::rebuild() noexcept
{
    // A group opened, then the selected track changed to one outside it: its own first group
    if (m_session.shownGroup)
    {
        const Track *t { m_session.project.selectedTrack() };

        if (!m_session.project.group(m_session.shownGroup) ||
            (t && !t->groups.empty() && std::ranges::find(t->groups, m_session.shownGroup) == t->groups.end()))
            m_session.shownGroup = 0;
    }

    const Group *g { shown() };
    const float height { !g ? 0.f : TitleHeight + (m_open ? float(m_rows.size()) * RowHeight + BottomPad + 3.f : 0.f) };
    setVisible(g != nullptr);

    if (!g)
        endRename(false);

    if (layout().height().value != height)
        layout().setHeight(height);

    redraw();
}

void GroupInspector::draw(SkCanvas &c, const SkSize &s)
{
    const Group *g { shown() };

    if (!g)
        return;

    FillRect(c, SkRect::MakeWH(s.width(), s.height()), PanelBackground);
    setOpaque();
    FillRect(c, SkRect::MakeWH(s.width(), TitleHeight), PanelHeader);
    FillRect(c, SkRect::MakeXYWH(0.f, s.height() - 1.f, s.width(), 1.f), Divider);

    SkPaint tp;
    tp.setAntiAlias(true);
    tp.setColor(TextSecondary);
    SkPathBuilder tri;

    if (m_open)
    {
        tri.moveTo(10.f, 9.f);
        tri.lineTo(17.f, 9.f);
        tri.lineTo(13.5f, 14.f);
    }
    else
    {
        tri.moveTo(11.f, 8.f);
        tri.lineTo(16.f, 11.5f);
        tri.lineTo(11.f, 15.f);
    }

    tri.close();
    c.drawPath(tri.detach(), tp);

    const SkFont title { Font(12.f) }, label { Font(10.5f) }, value { Font(10.5f, Weight::Medium) };
    const std::string text { "Group " + std::to_string(g->id) + (g->name.empty() ? "" : ": " + g->name) };
    DrawText(c, Elide(text, title, s.width() - 30.f), 22.f, CenterBaseline(title, 0.f, TitleHeight), title, Text);

    if (!m_open)
        return;

    // Like Logic's: a checkbox, then its label (the settings indented under their heading)
    const bool active { m_session.project.groupsActive() };
    bool inSettings { false };

    for (size_t i = 0; i < m_rows.size(); i++)
    {
        const Row &row { m_rows[size_t(i)] };
        const float top { TitleHeight + 3.f + float(i) * RowHeight };
        const float base { CenterBaseline(label, top, RowHeight) };

        if (row.heading)
        {
            DrawText(c, row.label + ":", 12.f, base, label, TextSecondary);
            inSettings = true;
            continue;
        }

        if (row.name)
        {
            const float w { DrawText(c, "Name:", 12.f, base, label, TextSecondary) };

            if (m_renaming != g->id)
                DrawText(c, Elide(g->name.empty() ? "(none)" : g->name, value, s.width() - w - 24.f), 18.f + w, base, value,
                         g->name.empty() ? TextSecondary : Text);
            continue;
        }

        const float x { inSettings ? 20.f : 12.f };
        const bool on { row.setting ? g->*row.setting : active };
        // The links of an inactive group are shown dimmed
        const bool dim { row.setting && row.setting != &Group::on && (!active || !g->on) };
        const SkRect box { SkRect::MakeXYWH(x, top + 3.5f, 11.f, 11.f) };
        FillRRect(c, box, 2.5f, on ? (dim ? 0xFF3F5F86 : Accent) : 0xFF5A5A5A);

        if (on)
        {
            SkPathBuilder mark;
            mark.moveTo(box.left() + 2.5f, box.centerY());
            mark.lineTo(box.left() + 4.8f, box.bottom() - 2.8f);
            mark.lineTo(box.right() - 2.3f, box.top() + 2.6f);
            SkPaint mp;
            mp.setAntiAlias(true);
            mp.setStyle(SkPaint::kStroke_Style);
            mp.setStrokeWidth(1.6f);
            mp.setStrokeCap(SkPaint::kRound_Cap);
            mp.setColor(dim ? 0xFFB0B0B0 : SK_ColorWHITE);
            c.drawPath(mark.detach(), mp);
        }

        DrawText(c, Elide(row.label, label, s.width() - box.right() - 12.f), box.right() + 6.f, base, label, dim ? TextSecondary : Text);
    }
}

void GroupInspector::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT || !e.pressed)
        return;

    m_session.onEndEditing.notify();
    const Group *g { shown() };
    const SkPoint p { pointerPos() };

    if (!g)
        return;

    if (p.y() < TitleHeight)
    {
        m_open = !m_open;
        rebuild();
        return;
    }

    const int index { rowAt(p.y()) };

    if (index < 0)
        return;

    const Row &row { m_rows[size_t(index)] };
    Project &project { m_session.project };

    if (row.heading)
        return;

    if (row.name)
    {
        m_renaming = g->id;
        m_name.layout().setPosition(YGEdgeLeft, 46.f);
        m_name.layout().setPosition(YGEdgeTop, TitleHeight + 3.f + float(index) * RowHeight);
        m_name.layout().setWidth(std::max(80.f, float(worldRect().width()) - 54.f));
        m_name.setVisible(true);
        m_name.setText(g->name);
        m_name.editor.selectAll();
        m_name.focus();
        redraw();
        return;
    }

    if (!row.setting)
    {
        project.setGroupsActive(!project.groupsActive());
        return;
    }

    Group changed { *g };
    changed.*row.setting = !(changed.*row.setting);
    project.setGroupSettings(changed);
}

void GroupInspector::endRename(bool apply) noexcept
{
    if (!m_renaming)
        return;

    const int id { std::exchange(m_renaming, 0) };
    const std::string name { m_name.text() };
    m_name.editor.setKeyboardFocus(false);
    m_name.setVisible(false);

    if (const Group *g { m_session.project.group(id) }; apply && g && g->name != name)
    {
        Group changed { *g };
        changed.name = name;
        m_session.project.setGroupSettings(changed);
    }

    redraw();
}
