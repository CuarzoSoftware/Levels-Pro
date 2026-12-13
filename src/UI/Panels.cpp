#include <UI/Panels.h>
#include <CZ/AK/Nodes/AKNode.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>

using namespace CZ;
using namespace LV::Theme;

namespace LV
{

static const SkRegion NoInput;

/// @p text broken into lines no wider than @p width (words longer than that are elided).
static std::vector<std::string> Wrap(const std::string &text, const SkFont &font, float width)
{
    std::vector<std::string> lines;
    std::string line, word;

    const auto flushWord { [&]{
        if (word.empty())
            return;

        const std::string candidate { line.empty() ? word : line + " " + word };

        if (TextWidth(candidate, font) <= width || line.empty())
            line = TextWidth(candidate, font) <= width ? candidate : Elide(word, font, width);
        else
        {
            lines.emplace_back(line);
            line = TextWidth(word, font) <= width ? word : Elide(word, font, width);
        }

        word.clear();
    } };

    for (const char ch : text)
    {
        if (ch == ' ' || ch == '\n')
        {
            flushWord();

            if (ch == '\n')
            {
                lines.emplace_back(line);
                line.clear();
            }
        }
        else
            word += ch;
    }

    flushWord();

    if (!line.empty())
        lines.emplace_back(line);

    return lines;
}

/* ------------------------------------------ LibraryView ---------------------------------------- */

LibraryView::LibraryView(Session &session, AKNode *parent) noexcept : AKSolidColor(PanelBackground, parent), m_session(session)
{
    layout().setWidth(LibraryWidth);
    layout().setFlexShrink(0.f);
    layout().setFlexDirection(YGFlexDirectionColumn);
    layout().setAlignItems(YGAlignStretch);

    m_header.layout().setHeight(PaneBarHeight);
    m_header.layout().setFlexShrink(0.f);
    m_header.layout().setAlignItems(YGAlignCenter);
    m_header.layout().setJustifyContent(YGJustifyCenter);
    m_header.layout().setGap(YGGutterColumn, 10.f);
    m_title.setFontSize(12.5f);
    m_title.setTextColor(TextSecondary);
    m_scope.setFontSize(12.5f);
    m_scope.setTextColor(Text);

    m_iconBox.layout().setHeight(150.f);
    m_iconBox.layout().setFlexShrink(0.f);
    m_iconBox.layout().setAlignItems(YGAlignCenter);
    m_iconBox.layout().setJustifyContent(YGJustifyCenter);
    m_icon.layout().setWidth(110.f);
    m_icon.layout().setHeight(110.f);
    m_trackName.setFontSize(11.5f);
    m_trackName.setTextColor(TextTertiary);
    m_trackName.layout().setAlignSelf(YGAlignCenter);
    m_trackName.layout().setMargin(YGEdgeBottom, 12.f);

    m_searchBox.layout().setFlexShrink(0.f);
    m_searchBox.layout().setPadding(YGEdgeHorizontal, 8.f);
    m_searchBox.layout().setPadding(YGEdgeBottom, 8.f);
    m_search.layout().setFlex(1.f);
    m_line.layout().setHeight(1.f);
    m_line.layout().setFlexShrink(0.f);
    m_browser.layout().setFlex(1.f);
    m_browser.layout().setMinHeight(0.f);

    m_grip.layout().setPosition(YGEdgeRight, 0.f);
    m_grip.layout().setPosition(YGEdgeTop, 0.f);
    m_grip.layout().setWidth(EdgeGrip::Thickness);
    m_grip.layout().setHeightPercent(100.f);
    m_grip.onBegin = [this]{ m_gripStart = layout().width().value; };
    m_grip.onDrag = [this](float dx){ layout().setWidth(std::clamp(m_gripStart + dx, LibraryMinWidth, LibraryMaxWidth)); };
    m_grip.onReset = [this]{ layout().setWidth(LibraryWidth); };
    QuickHelp::Set(&m_grip, "Library Width", "Drag to make the Library wider or narrower. Double-click: its usual width.");

    for (AKNode *node : std::initializer_list<AKNode*> { &m_title, &m_scope, &m_trackName })
        node->setInputRegion(&NoInput);

    QuickHelp::Set(this, "Library", "The sounds for the selected track: for a software instrument track, click a category, then a sound to load it. Audio tracks have none.");
    QuickHelp::Set(&m_search, "Search Sounds", "Type to find a sound by its name.");
    m_search.onTextChanged.subscribe(this, [this](const std::string &text){
        m_browser.query = text;
        m_browser.redraw();
    });

    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Selection | Project::Structure | Project::Plugins))
            sync();
    });

    sync();
}

void LibraryView::sync() noexcept
{
    const Track *t { m_session.project.selectedTrack() };
    m_icon.setVisible(t != nullptr);

    if (t)
        m_icon.setColor(ColorsFull[t->color % ColorCount]);

    if (t)
        m_icon.setKind(TrackIcon::KindOf(*t));

    m_trackName.setText(t ? t->name : "No track selected");
    m_browser.emptyText = t ? (t->instrumentTrack() ? "" : "No sounds for audio tracks") : "Select a track to choose its sound";

    // The category of the track's sound comes up
    if (t && t->instrumentTrack())
        if (const Patch *patch { FindPatch(t->instrument.patch) }; patch && t->instrument.type != Instrument::Type::Clap)
            m_browser.category = patch->category;

    m_browser.redraw();
}

LibraryView::Browser::Browser(Session &session, AKNode *parent) noexcept : Canvas(parent), m_session(session)
{
    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        if (!emptyText.empty())
            return { "Library", emptyText + "." };

        return pointerPos().x() < size().width() * 0.5f ? HelpText { "Categories", "Click a category to list its sounds." }
                                                         : HelpText { "Sounds", "Click a sound to load it on the selected track. Its name becomes the track's, unless you renamed it." };
    });
}

std::vector<std::string> LibraryView::Browser::categories() const
{
    std::vector<std::string> list;

    for (const Patch &p : BuiltinPatches())
        if (std::find(list.begin(), list.end(), p.category) == list.end())
            list.push_back(p.category);

    return list;
}

static std::string LowerCase(std::string s)
{
    for (char &c : s)
        c = char(std::tolower(static_cast<unsigned char>(c)));

    return s;
}

std::vector<const Patch*> LibraryView::Browser::sounds() const
{
    std::vector<const Patch*> list;
    const std::string q { LowerCase(query) };

    // Searching lists the matches of every category
    for (const Patch &p : BuiltinPatches())
        if (q.empty() ? p.category == category : LowerCase(p.name).find(q) != std::string::npos || LowerCase(p.category).find(q) != std::string::npos)
            list.push_back(&p);

    return list;
}

void LibraryView::Browser::draw(SkCanvas &c, const SkSize &s)
{
    // Two columns, as in Logic: categories on the left, the sounds of the chosen one on the right
    const float half { std::round(s.width() * 0.5f) };
    FillRect(c, SkRect::MakeXYWH(half, 0.f, 1.f, s.height()), HeaderSeparator);
    const SkFont font { Font(12.f) };

    if (!emptyText.empty())
    {
        const auto lines { Wrap(emptyText, font, s.width() - 40.f) };
        float y { s.height() * 0.38f - float(lines.size()) * 8.f };

        for (const auto &line : lines)
        {
            FillRect(c, SkRect::MakeXYWH(s.width() * 0.5f - TextWidth(line, font) * 0.5f - 10.f, y - 13.f, TextWidth(line, font) + 20.f, 18.f), PanelBackground);
            DrawText(c, line, s.width() * 0.5f, y, font, TextTertiary, Align::Center);
            y += 16.f;
        }

        return;
    }

    const Track *t { m_session.project.selectedTrack() };
    const std::string current { t && t->instrument.type != Instrument::Type::Clap ? t->instrument.patch : "" };
    constexpr SkColor Chosen { 0xFF2F5FA8 }, ChosenDim { 0xFF4A4A4A };
    float y { 4.f };

    for (const std::string &cat : categories())
    {
        const SkRect row { SkRect::MakeXYWH(4.f, y, half - 8.f, RowHeight) };

        if (cat == category && query.empty())
            FillRRect(c, row, 4.f, ChosenDim);

        DrawText(c, Elide(cat, font, row.width() - 24.f), row.left() + 8.f, CenterBaseline(font, row.top(), row.height()), font, query.empty() ? Text : TextTertiary);
        DrawText(c, "›", row.right() - 8.f, CenterBaseline(font, row.top(), row.height()), font, TextTertiary, Align::Right);
        y += RowHeight;
    }

    c.save();
    c.clipRect(SkRect::MakeLTRB(half + 1.f, 0.f, s.width(), s.height()));
    const auto list { sounds() };
    const float content { 8.f + float(list.size()) * RowHeight };
    m_scroll = std::clamp(m_scroll, 0.f, std::max(0.f, content - s.height()));
    y = 4.f - m_scroll;

    for (const Patch *p : list)
    {
        const SkRect row { SkRect::MakeXYWH(half + 5.f, y, s.width() - half - 9.f, RowHeight) };

        if (p->name == current)
            FillRRect(c, row, 4.f, Chosen);

        DrawText(c, Elide(p->name, font, row.width() - 16.f), row.left() + 8.f, CenterBaseline(font, row.top(), row.height()), font, Text);
        y += RowHeight;
    }

    if (list.empty())
        DrawText(c, query.empty() ? "Choose a category" : "No sound matches", half + (s.width() - half) * 0.5f, 30.f, font, TextTertiary, Align::Center);

    c.restore();
}

void LibraryView::Browser::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);

    if (!e.pressed || e.button != BTN_LEFT || !emptyText.empty())
        return;

    const SkPoint p { pointerPos() };
    const float half { std::round(size().width() * 0.5f) };

    if (p.x() < half)
    {
        const auto list { categories() };
        const int row { int((p.y() - 4.f) / RowHeight) };

        if (row >= 0 && row < int(list.size()))
        {
            category = list[size_t(row)];
            m_scroll = 0.f;
            redraw();
        }

        return;
    }

    const auto list { sounds() };
    const int row { int((p.y() + m_scroll - 4.f) / RowHeight) };
    const Track *t { m_session.project.selectedTrack() };

    if (row >= 0 && row < int(list.size()) && t && t->instrumentTrack())
        m_session.project.setPatch(t->id, *list[size_t(row)]);
}

void LibraryView::Browser::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    Canvas::pointerScrollEvent(e);
    const float speed { e.source == CZPointerScrollEvent::Wheel || e.source == CZPointerScrollEvent::WheelLegacy ? 4.f : 1.5f };
    m_scroll = std::max(0.f, m_scroll + (e.hasY ? e.axes.y() * speed : 0.f));
    redraw();
}

/* ----------------------------------------- QuickHelpView --------------------------------------- */

QuickHelpView::QuickHelpView(AKNode *parent) noexcept : Canvas(parent)
{
    layout().setHeight(QuickHelpHeight);
    layout().setFlexShrink(0.f);
}

void QuickHelpView::setHelp(const HelpText &help) noexcept
{
    if (help == m_help)
        return;

    m_help = help;
    redraw();
}

void QuickHelpView::draw(SkCanvas &c, const SkSize &s)
{
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), QuickHelpBackground);
    setOpaque();
    const SkFont caption { Font(10.f, Weight::Semibold) }, title { Font(12.f, Weight::Semibold) }, body { Font(11.f) };
    constexpr float Pad { 10.f };
    DrawText(c, "QUICK HELP", Pad, 16.f, caption, TextTertiary);

    if (m_help.title.empty() && m_help.text.empty())
    {
        const auto lines { Wrap("Move the pointer over anything to see what it does.", body, s.width() - 2 * Pad) };
        float y { 40.f };

        for (const auto &line : lines)
        {
            DrawText(c, line, Pad, y, body, TextTertiary);
            y += 15.f;
        }

        return;
    }

    DrawText(c, Elide(m_help.title, title, s.width() - 2 * Pad), Pad, 38.f, title, Text);
    float y { 56.f };

    for (const auto &line : Wrap(m_help.text, body, s.width() - 2 * Pad))
    {
        // The last line that fits ends with an ellipsis if there's more
        if (y + 15.f > s.height() - 4.f)
        {
            DrawText(c, Elide(line + "…", body, s.width() - 2 * Pad), Pad, y, body, TextSecondary);
            break;
        }

        DrawText(c, line, Pad, y, body, TextSecondary);
        y += 15.f;
    }
}

/* ----------------------------------------- InspectorView --------------------------------------- */

InspectorView::InspectorView(Session &session, AKNode *parent) noexcept : AKSolidColor(PanelBackground, parent), m_session(session)
{
    layout().setWidth(InspectorWidth);
    layout().setFlexShrink(0.f);
    layout().setFlexDirection(YGFlexDirectionColumn);

    m_helpLine.layout().setHeight(1.f);
    m_helpLine.layout().setFlexShrink(0.f);
    m_stripsBox.layout().setFlex(1.f);
    m_stripsBox.layout().setMinHeight(0.f);
    m_trackHeader.layout().setFlexDirection(YGFlexDirectionRow);
    m_trackHeader.layout().setAlignItems(YGAlignCenter);
    m_trackHeader.layout().setHeight(26.f);
    m_trackHeader.layout().setFlexShrink(0.f);
    m_trackHeader.layout().setPadding(YGEdgeHorizontal, 10.f);
    m_trackTitle.setFontSize(12.f);
    m_trackTitle.setTextColor(Text);
    m_trackTitle.setTruncates(true);
    m_trackTitle.layout().setFlexShrink(1.f);
    m_trackTitle.setInputRegion(&NoInput);
    m_headerLine.layout().setHeight(1.f);
    m_headerLine.layout().setFlexShrink(0.f);
    m_strips.layout().setFlex(1.f);
    m_strips.layout().setMinHeight(0.f);
    // The strips share the width
    m_trackSlot.layout().setFlexGrow(1.f);
    m_trackSlot.layout().setFlexBasis(0.f);

    m_widthGrip.layout().setPosition(YGEdgeRight, 0.f);
    m_widthGrip.layout().setPosition(YGEdgeTop, 0.f);
    m_widthGrip.layout().setWidth(EdgeGrip::Thickness);
    m_widthGrip.layout().setHeightPercent(100.f);
    m_widthGrip.onBegin = [this]{ m_gripStart = layout().width().value; };
    m_widthGrip.onDrag = [this](float dx){ layout().setWidth(std::clamp(m_gripStart + dx, InspectorWidth, InspectorMaxWidth)); };
    m_widthGrip.onReset = [this]{ layout().setWidth(InspectorWidth); };
    QuickHelp::Set(&m_widthGrip, "Inspector Width", "Drag to make the Inspector's channel strips wider or narrower. Double-click: their usual width.");

    m_helpGrip.layout().setPosition(YGEdgeLeft, 0.f);
    m_helpGrip.layout().setWidthPercent(100.f);
    m_helpGrip.layout().setHeight(EdgeGrip::Thickness);
    m_helpGrip.onBegin = [this]{ m_gripStart = m_help.layout().height().value; };
    m_helpGrip.onDrag = [this](float dy){ setHelpHeight(m_gripStart + dy); };
    m_helpGrip.onReset = [this]{ setHelpHeight(QuickHelpHeight); };
    QuickHelp::Set(&m_helpGrip, "Quick Help Height", "Drag to make Quick Help taller or shorter. Double-click: its usual height.");
    setHelpHeight(QuickHelpHeight);
    m_stripsDivider.layout().setWidth(1.f);
    m_stripsDivider.layout().setFlexShrink(0.f);

    QuickHelp::Set(&m_trackHeader, "Track Inspector", "The selected track. Below, its channel strip and, at its right, where it goes: Stereo Out or an aux. "
                                         "Click one of its sends to see the aux it feeds there instead.");

    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Structure | Project::Selection | Project::Routing))
            syncStrips();

        if (changes & (Project::Structure | Project::MixerCh | Project::Selection | Project::Plugins | Project::Routing | Project::Automation))
            for (auto *strip : { m_track.get(), m_dest.get() })
                if (strip)
                    strip->sync();
    });

    m_session.onShownSendChanged.subscribe(this, [this]{ syncStrips(); });

    m_session.onTick.subscribe(this, [this]{
        if (!visible() || !m_stripsBox.visible())
            return;

        for (auto *strip : { m_track.get(), m_dest.get() })
            if (strip)
                strip->updateLevel();
    });

    syncStrips();
}

void InspectorView::setHelpHeight(float height) noexcept
{
    height = std::clamp(height, QuickHelpMinHeight, QuickHelpMaxHeight);
    m_help.layout().setHeight(height);
    m_helpGrip.layout().setPosition(YGEdgeTop, height - EdgeGrip::Thickness * 0.5f);
}

void InspectorView::setSections(bool quickHelp, bool strips) noexcept
{
    m_helpGrip.setVisible(quickHelp);
    m_help.setVisible(quickHelp);
    m_helpLine.setVisible(quickHelp && strips);
    m_stripsBox.setVisible(strips);
    setVisible(quickHelp || strips);
}

void InspectorView::syncStrips() noexcept
{
    const Track *t { m_session.project.selectedTrack() };
    m_trackTitle.setText(!t ? "No Track Selected" : (t->aux() ? "Aux: " : "Track: ") + t->name);

    if (m_track && (!t || m_track->trackId() != t->id))
        m_track.reset();

    if (t && !m_track)
    {
        m_track = std::make_unique<ChannelStrip>(m_session, t->id, &m_trackSlot, true);
        m_track->layout().setFlex(1.f); // As tall as the other
    }

    // At the right: the aux of the send clicked on, or where the track goes: the aux playing its
    // bus, or Stereo Out (like Logic's)
    const uint64_t sendAux { t ? m_session.shownSendAux() : 0 };
    const uint64_t dest { sendAux ? sendAux : t ? m_session.project.destination(t->id) : 0 };

    if (!m_dest || m_dest->trackId() != dest)
    {
        m_dest = std::make_unique<ChannelStrip>(m_session, dest, &m_strips, true);
        m_dest->layout().setFlexGrow(1.f);
        m_dest->layout().setFlexBasis(0.f);
    }
}

/* -------------------------------------------- Toolbar ------------------------------------------ */

Toolbar::Toolbar(std::vector<Item> items, std::function<void(const std::string&)> run, AKNode *parent) noexcept :
    AKSolidColor(Theme::ControlBar, parent),
    m_items(std::move(items))
{
    userCaps.add(UCWindowMove);
    layout().setFlexDirection(YGFlexDirectionRow);
    layout().setAlignItems(YGAlignCenter);
    layout().setHeight(ToolbarHeight);
    layout().setFlexShrink(0.f);
    layout().setPadding(YGEdgeHorizontal, 12.f);
    layout().setPadding(YGEdgeBottom, 1.f);
    layout().setGap(YGGutterColumn, 4.f);

    const SkFont font { Font(11.5f) };

    for (const Item &item : m_items)
    {
        // An empty command: a little more space between groups
        if (item.command.empty())
        {
            auto gap { std::make_unique<AKContainer>(YGFlexDirectionRow, false, this) };
            gap->layout().setWidth(10.f);
            m_gaps.emplace_back(std::move(gap));
            m_buttons.emplace_back(nullptr);
            continue;
        }

        auto b { std::make_unique<Button>(item.label, this) };
        b->layout().setWidth(std::ceil(TextWidth(item.label, font)) + 20.f);
        b->layout().setHeight(22.f);
        b->layout().setFlexShrink(0.f);
        b->setRadius(5.f);
        b->setFont(11.5f, Weight::Regular);
        b->setColors(Plate, PlateActive);
        b->onClick.subscribe(this, [run, command = item.command]{ run(command); });
        QuickHelp::Set(b.get(), item.label, item.help);
        m_buttons.emplace_back(std::move(b));
    }

    m_line.setInputRegion(&NoInput);
    m_line.layout().setPositionType(YGPositionTypeAbsolute);
    m_line.layout().setPosition(YGEdgeLeft, 0.f);
    m_line.layout().setPosition(YGEdgeBottom, 0.f);
    m_line.layout().setWidthPercent(100.f);
    m_line.layout().setHeight(1.f);
}

void Toolbar::setTips(const std::function<std::string(const std::string&)> &shortcut) noexcept
{
    for (size_t i = 0; i < m_items.size() && i < m_buttons.size(); i++)
        if (m_buttons[i])
            if (const std::string key { shortcut(m_items[i].command) }; !key.empty())
                QuickHelp::SetTip(m_buttons[i].get(), m_items[i].label, key);
}

void Toolbar::update(const std::function<bool(const std::string&)> &enabled, const std::function<bool(const std::string&)> &on) noexcept
{
    for (size_t i = 0; i < m_items.size(); i++)
        if (m_buttons[i])
        {
            m_buttons[i]->setEnabled(enabled(m_items[i].command));
            m_buttons[i]->setOn(on(m_items[i].command));
        }
}

}
