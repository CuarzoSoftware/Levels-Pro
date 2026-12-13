#include <UI/UndoHistory.h>
#include <UI/QuickHelp.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <ctime>

using namespace CZ;
using namespace LV::Theme;

namespace LV
{

static const SkRegion NoInput;
static constexpr SkColor ListBackground { 0xFF2C2C2C }, RowHover { 0xFF3A3A3A }, RowDone { 0xFF2E5C8A };

// "10:41:02", in the local time
static std::string TimeText(std::chrono::system_clock::time_point time)
{
    const std::time_t t { std::chrono::system_clock::to_time_t(time) };
    std::tm local {};
    localtime_r(&t, &local);
    char text[16];
    std::strftime(text, sizeof(text), "%H:%M:%S", &local);
    return text;
}

/* ---------------------------------------- UndoHistoryView -------------------------------------- */

UndoHistoryView::UndoHistoryView(Session &session, AKNode *parent) noexcept : Canvas(parent), m_session(session)
{
    layout().setFlex(1.f);
    layout().setMinHeight(0.f);

    QuickHelp::Set(this, "Undo History", "The steps that can be undone, oldest first: the highlighted one was done last, those below it were undone (Redo does them again). Click a step to undo or redo every step up to it.");
}

void UndoHistoryView::sync() noexcept
{
    const Project &p { m_session.project };
    const size_t done { p.undoneTo() };
    m_steps = p.undoHistory();
    m_reveal |= done != m_done;
    m_done = done;
    redraw();
}

int UndoHistoryView::rowAt(float y) const noexcept
{
    const int row { int((y + m_scroll) / RowHeight) };
    return y >= 0.f && row >= 0 && row <= int(m_steps.size()) ? row : -1;
}

void UndoHistoryView::draw(SkCanvas &c, const SkSize &s)
{
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), ListBackground);
    setOpaque();
    const SkFont font { Font(12.f) }, time { Font(11.f) };
    const int rows { int(m_steps.size()) + 1 }; // The project as it was, then the steps

    // The last step done in view (the first time, and after an undo or redo)
    if (m_reveal && s.height() > 0.f)
    {
        const float top { float(m_done) * RowHeight };

        if (top < m_scroll)
            m_scroll = top;
        else if (top + RowHeight > m_scroll + s.height())
            m_scroll = top + RowHeight - s.height();

        m_reveal = false;
    }

    m_scroll = std::clamp(m_scroll, 0.f, std::max(0.f, float(rows) * RowHeight - s.height()));

    for (int i = std::max(0, int(m_scroll / RowHeight)); i < rows; i++)
    {
        const float y { float(i) * RowHeight - m_scroll };

        if (y > s.height())
            break;

        const SkRect row { SkRect::MakeXYWH(4.f, y + 1.f, s.width() - 8.f, RowHeight - 2.f) };
        const bool current { size_t(i) == m_done }, undone { size_t(i) > m_done };

        if (current)
            FillRRect(c, row, 4.f, RowDone);
        else if (i == m_hover)
            FillRRect(c, row, 4.f, RowHover);

        const SkColor ink { current ? Text : undone ? TextTertiary : TextSecondary };
        const float baseline { CenterBaseline(font, y, RowHeight) };

        if (i == 0)
        {
            const std::string first { m_session.project.path().empty() ? "New Project" : "Project Opened" };
            DrawText(c, first, 14.f, baseline, font, ink);
            continue;
        }

        const Project::UndoStep &step { m_steps[size_t(i - 1)] };
        const std::string when { TimeText(step.time) };
        const float timeWidth { TextWidth(when, time) };
        DrawText(c, Elide(step.name, font, s.width() - timeWidth - 44.f), 14.f, baseline, font, ink);
        DrawText(c, when, s.width() - 14.f, CenterBaseline(time, y, RowHeight), time, current ? Text : TextTertiary, Align::Right);
    }
}

void UndoHistoryView::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT || !e.pressed)
        return;

    if (const int row { rowAt(pointerPos().y()) }; row >= 0)
        m_session.project.undoTo(size_t(row));
}

void UndoHistoryView::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    Canvas::pointerMoveEvent(e);

    if (const int row { rowAt(pointerPos().y()) }; row != m_hover)
    {
        m_hover = row;
        redraw();
    }
}

void UndoHistoryView::pointerLeaveEvent(const CZPointerLeaveEvent &e)
{
    Canvas::pointerLeaveEvent(e);
    m_hover = -1;
    redraw();
}

void UndoHistoryView::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    Canvas::pointerScrollEvent(e);
    const float speed { e.source == CZPointerScrollEvent::Wheel || e.source == CZPointerScrollEvent::WheelLegacy ? 4.f : 1.5f };

    if (e.hasY)
        m_scroll = std::max(0.f, m_scroll + e.axes.y() * speed);

    m_hover = rowAt(pointerPos().y());
    redraw();
}

/* --------------------------------------- UndoHistoryWindow ------------------------------------- */

UndoHistoryWindow::UndoHistoryWindow(Session &session) noexcept :
    ToolWindow("Undo History", 360, 440),
    m_session(session),
    m_view(session, &body)
{
    setMinSize(SkISize::Make(260, 200));
    setKeyboardFocusable(true);

    m_line.layout().setHeight(1.f);
    m_line.layout().setFlexShrink(0.f);
    m_bottom.layout().setFlexDirection(YGFlexDirectionRow);
    m_bottom.layout().setAlignItems(YGAlignCenter);
    m_bottom.layout().setHeight(36.f);
    m_bottom.layout().setFlexShrink(0.f);
    m_bottom.layout().setPadding(YGEdgeHorizontal, 10.f);
    m_spacer.layout().setFlex(1.f);
    m_spacer.setInputRegion(&NoInput);
    m_delete.layout().setWidth(140.f);
    m_delete.layout().setHeight(22.f);
    m_delete.setColors(PaneBarButton, Accent);
    m_delete.setFont(11.5f, Weight::Regular);
    m_delete.onClick.subscribe(this, [this]{ m_session.project.clearUndoHistory(); });
    QuickHelp::Set(&m_delete, "Delete Undo History", "Forgets every step: nothing can be undone or redone afterwards.");
    onMappedChanged.subscribe(this, [this]{ m_view.sync(); });

    // Every change may be a new step, an undo or a redo (listed only while it's shown)
    m_session.project.onChanged.subscribe(this, [this](uint32_t){
        if (mapped())
            m_view.sync();
    });
}

void UndoHistoryWindow::open() noexcept
{
    setMapped(true);
    setKeyboardFocus(true);
    m_view.sync();
}

void UndoHistoryWindow::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    ToolWindow::keyboardKeyEvent(e);

    if (e.isPressed && e.code == KEY_ESC)
    {
        setMapped(false);
        return;
    }

    if (onOtherKey)
        onOtherKey(e);
}

}
