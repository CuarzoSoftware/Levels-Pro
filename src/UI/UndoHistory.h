#ifndef LV_UNDOHISTORY_H
#define LV_UNDOHISTORY_H

#include <UI/PluginWindows.h>
#include <UI/Session.h>
#include <functional>

namespace LV
{

/**
 * @brief The steps of the undo history, like Logic's Undo History window: oldest at the top, each
 *        with what it did and when.
 *
 * [ Project Opened                           ]
 * [ Create Track                    10:41:02 ]
 * [ Move Regions                    10:41:15 ]  <- the last step done (highlighted)
 * [ Delete Region                   10:41:20 ]  <- undone (gray): redo does it again
 *
 * A click on a step undoes or redoes every step up to it, so it's the last one done. The first row,
 * the project as it was opened, undoes them all.
 */
class UndoHistoryView final : public CZ::AKCanvas
{
public:
    static constexpr float RowHeight { 22.f };

    UndoHistoryView(Session &session, CZ::AKNode *parent) noexcept;

    /// Shows the steps as they are now, the last one done in view.
    void sync() noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void pointerLeaveEvent(const CZ::CZPointerLeaveEvent &e) override;
    void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;

private:
    int rowAt(float y) const noexcept;
    Session &m_session;
    std::vector<Project::UndoStep> m_steps;
    size_t m_done { 0 };
    float m_scroll { 0.f };
    int m_hover { -1 };
    bool m_reveal { true };
};

/// The Undo History window (Edit › Undo History, ⌃⌥Z).
class UndoHistoryWindow final : public ToolWindow
{
public:
    explicit UndoHistoryWindow(Session &session) noexcept;
    void open() noexcept;

    /// Keys the window doesn't use itself (⌃Z, Space…): the main window's shortcuts.
    std::function<void(const CZ::CZKeyboardKeyEvent &e)> onOtherKey;

protected:
    void keyboardKeyEvent(const CZ::CZKeyboardKeyEvent &e) override;

private:
    Session &m_session;
    UndoHistoryView m_view;
    CZ::AKSolidColor m_line { Theme::Divider, &body };
    CZ::AKSolidColor m_bottom { Theme::PaneBar, &body };
    CZ::AKContainer m_spacer { YGFlexDirectionRow, false, &m_bottom };
    Button m_delete { "Delete Undo History", &m_bottom };
};

}

#endif
