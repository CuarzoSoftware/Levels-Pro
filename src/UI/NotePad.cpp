#include <UI/NotePad.h>
#include <UI/QuickHelp.h>
#include <CZ/AK/AKApp.h>
#include <CZ/Core/Events/CZLayoutEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <linux/input-event-codes.h>
#include <algorithm>

using namespace CZ;
using namespace LV::Theme;

namespace LV
{

static constexpr float PadX { 12.f }, PadY { 10.f }, NotePadWidth { 260.f }, NotePadMinWidth { 200.f }, NotePadMaxWidth { 520.f };

/* --------------------------------------------- Page -------------------------------------------- */

NotePadView::Page::Page(NotePadView &pad, AKNode *parent) noexcept : AKContainer(YGFlexDirectionColumn, true, parent)
{
    layout().setFlex(1.f);
    layout().setMinHeight(0.f);

    for (AKNode *node : std::initializer_list<AKNode*> { &editor, &placeholder })
    {
        node->layout().setPositionType(YGPositionTypeAbsolute);
        node->layout().setPosition(YGEdgeLeft, PadX);
        node->layout().setPosition(YGEdgeTop, PadY);
    }

    editor.setEditable(true);
    editor.setMultiline(true);
    editor.setFontSize(12.5f);
    editor.setTextColor(CZAdaptiveColor(Text));
    placeholder.setFontSize(12.5f);
    placeholder.setTextColor(CZAdaptiveColor(TextTertiary));
    placeholder.setPassive();

    editor.onTextChanged.subscribe(this, [this, &pad]{
        pad.edited();
        revealCaret();
    });
    editor.onSelectionChanged.subscribe(this, [this]{ revealCaret(); });
}

void NotePadView::Page::fit() noexcept
{
    const float width { std::max(40.f, SkIntToScalar(worldRect().width()) - PadX * 2.f) };

    if (editor.wrapWidth() != width)
        editor.setWrapWidth(width);

    // At least as tall as the page: a click anywhere on it lands in the text
    editor.layout().setMinHeight(std::max(0.f, SkIntToScalar(worldRect().height()) - PadY * 2.f));
    placeholder.layout().setWidth(width);
}

void NotePadView::Page::setScroll(float y) noexcept
{
    const float content { SkIntToScalar(editor.worldRect().height()) + PadY * 2.f };
    y = std::clamp(y, 0.f, std::max(0.f, content - SkIntToScalar(worldRect().height())));

    if (y == m_scroll)
        return;

    m_scroll = y;
    editor.layout().setPosition(YGEdgeTop, PadY - y);
}

void NotePadView::Page::revealCaret() noexcept
{
    const SkRect caret { editor.caretRect(editor.caret()) };
    const float height { SkIntToScalar(worldRect().height()) };

    if (height <= 0.f)
        return;

    // In the page's coordinates, with the scroll as it is
    const float top { caret.top() + PadY - m_scroll }, bottom { caret.bottom() + PadY - m_scroll };

    if (bottom > height - PadY)
        setScroll(m_scroll + bottom - (height - PadY));
    else if (top < PadY)
        setScroll(m_scroll + top - PadY);
}

void NotePadView::Page::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKContainer::pointerButtonEvent(e);

    // Below the text: the caret goes to its end
    if (e.pressed && e.button == BTN_LEFT && !editor.hasKeyboardFocus())
    {
        editor.setKeyboardFocus(true);
        editor.setCaret(editor.text().size());
    }
}

void NotePadView::Page::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    AKContainer::pointerScrollEvent(e);
    const float speed { e.source == CZPointerScrollEvent::Wheel || e.source == CZPointerScrollEvent::WheelLegacy ? 4.f : 1.5f };

    if (e.hasY)
        setScroll(m_scroll + e.axes.y() * speed);
}

void NotePadView::Page::layoutEvent(const CZLayoutEvent &e)
{
    AKContainer::layoutEvent(e);
    fit();
    setScroll(m_scroll);
}

/* ------------------------------------------ NotePadView ---------------------------------------- */

NotePadView::NotePadView(Session &session, AKNode *parent) noexcept : AKSolidColor(PanelBackground, parent), m_session(session)
{
    layout().setWidth(NotePadWidth);
    layout().setFlexShrink(0.f);
    layout().setFlexDirection(YGFlexDirectionColumn);

    // The tabs: Project and Track, joined (Logic's)
    m_header.layout().setFlexDirection(YGFlexDirectionRow);
    m_header.layout().setHeight(PaneBarHeight);
    m_header.layout().setFlexShrink(0.f);
    m_header.layout().setAlignItems(YGAlignCenter);
    m_header.layout().setJustifyContent(YGJustifyCenter);

    for (Button *b : { &m_projectTab, &m_trackTab })
    {
        b->layout().setWidth(72.f);
        b->layout().setHeight(20.f);
        b->setColors(PaneBarButton, Accent);
        b->setFont(11.5f, Weight::Medium);
    }

    m_projectTab.setJoin(false, true);
    m_trackTab.setJoin(true, false);
    m_projectTab.onClick.subscribe(this, [this]{ setTab(Tab::Project); });
    m_trackTab.onClick.subscribe(this, [this]{ setTab(Tab::Track); });
    m_headerLine.layout().setHeight(1.f);
    m_headerLine.layout().setFlexShrink(0.f);

    m_titleBox.layout().setFlexShrink(0.f);
    m_titleBox.layout().setPadding(YGEdgeHorizontal, PadX);
    m_titleBox.layout().setPadding(YGEdgeTop, 8.f);
    m_title.setFontSize(11.5f);
    m_title.setTextColor(CZAdaptiveColor(TextSecondary));
    m_title.setTruncates(true);
    m_title.layout().setFlexShrink(1.f);
    m_title.setPassive();

    // Its left edge: the width
    m_grip.layout().setPositionType(YGPositionTypeAbsolute);
    m_grip.layout().setPosition(YGEdgeLeft, 0.f);
    m_grip.layout().setPosition(YGEdgeTop, 0.f);
    m_grip.layout().setWidth(AKDragHandle::Thickness);
    m_grip.layout().setHeightPercent(100.f);
    m_grip.onBegin.subscribe(this, [this]{ m_gripStart = layout().width().value; });
    m_grip.onDrag.subscribe(this, [this](float dx){ layout().setWidth(std::clamp(m_gripStart - dx, NotePadMinWidth, NotePadMaxWidth)); });
    m_grip.onReset.subscribe(this, [this]{ layout().setWidth(NotePadWidth); });

    QuickHelp::Set(this, "Note Pad", "Notes about the project (Project) or about the selected track (Track), saved with the project. Click and type; Return starts a new line.");
    QuickHelp::Set(&m_projectTab, "Project Notes", "Notes about the whole project: one page per project.");
    QuickHelp::Set(&m_trackTab, "Track Notes", "Notes about the selected track: each track has its own page.");
    QuickHelp::Set(&m_grip, "Note Pad Width", "Drag to make the Note Pad wider or narrower. Double-click: its usual width.");

    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Selection | Project::Structure | Project::NotePad | Project::Meta))
            sync();
    });

    setTab(Tab::Project);
}

void NotePadView::setTab(Tab tab) noexcept
{
    m_tab = tab;
    m_projectTab.setOn(tab == Tab::Project);
    m_trackTab.setOn(tab == Tab::Track);
    m_shownTrack = ~0ull; // The page is shown again from its start
    sync();
}

void NotePadView::sync() noexcept
{
    Project &p { m_session.project };
    const Track *t { p.selectedTrack() };
    const uint64_t shown { m_tab == Tab::Track && t ? t->id : 0 };
    std::string text, title;

    if (m_tab == Tab::Project)
    {
        text = p.state().notes;
        title = p.name();
    }
    else if (t)
    {
        text = t->notes;
        title = t->name;
    }
    else
        title = "No track selected";

    m_title.setText(title);
    m_page.editor.setEditable(m_tab == Tab::Project || t);
    m_page.placeholder.setText(m_tab == Tab::Project ? "Notes about the project" : t ? "Notes about " + t->name : "");
    m_page.placeholder.setVisible(text.empty());

    // Another page: the caret goes to its start, the text field forgets what it could undo
    if (shown != m_shownTrack || text != m_page.editor.text())
    {
        const bool other { shown != m_shownTrack };
        m_shownTrack = shown;
        m_syncing = true;
        m_page.editor.setText(text);
        m_syncing = false;

        if (other)
        {
            m_page.editor.setCaret(0);
            m_page.setScroll(0.f);
        }
    }
}

void NotePadView::edited() noexcept
{
    m_page.placeholder.setVisible(m_page.editor.text().empty());

    if (m_syncing)
        return;

    Project &p { m_session.project };
    m_syncing = true;

    if (m_tab == Tab::Project)
        p.setNotes(m_page.editor.text());
    else if (m_shownTrack)
        p.setTrackNotes(m_shownTrack, m_page.editor.text());

    m_syncing = false;
}

void NotePadView::layoutEvent(const CZLayoutEvent &e)
{
    AKSolidColor::layoutEvent(e);
    m_page.fit();
}

}
