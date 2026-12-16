#ifndef LV_NOTEPAD_H
#define LV_NOTEPAD_H

#include <UI/Session.h>
#include <UI/Widgets/Controls.h>
#include <CZ/AK/Nodes/AKDragHandle.h>
#include <CZ/AK/Nodes/AKContainer.h>
#include <CZ/AK/Nodes/AKCoreTextEditor.h>
#include <CZ/AK/Nodes/AKSolidColor.h>
#include <CZ/AK/Nodes/AKText.h>

namespace LV
{

/**
 * @brief The Note Pad, on the window's right (Logic's, View › Show Note Pad, ⌃⌥P): notes about the
 *        project, or about the selected track, typed in place and saved with the project.
 *
 * [ [ Project | Track ] ]
 * [ Audio 1             ]
 * [ Take 3 is the one:  ]
 * [ keep the ending…    ]
 *
 * Typing isn't an undo step (the text field has its own undo, ⌃Z while typing).
 */
class NotePadView final : public CZ::AKSolidColor
{
public:
    NotePadView(Session &session, CZ::AKNode *parent) noexcept;

    enum class Tab { Project, Track };
    void setTab(Tab tab) noexcept;
    Tab tab() const noexcept { return m_tab; }

    /// Shows the notes as they are (another project, another track selected).
    void sync() noexcept;

protected:
    void layoutEvent(const CZ::CZLayoutEvent &e) override;

private:
    /// The text, scrolled up and down inside it (Enter makes a new line).
    class Page final : public CZ::AKContainer
    {
    public:
        explicit Page(NotePadView &pad, CZ::AKNode *parent) noexcept;
        CZ::AKCoreTextEditor editor { "", this };
        CZ::AKText placeholder { "", this };
        void setScroll(float y) noexcept;
        void revealCaret() noexcept;
        void fit() noexcept; ///< The text as wide as the page, at least as tall
    protected:
        void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
        void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;
        void layoutEvent(const CZ::CZLayoutEvent &e) override;
    private:
        float m_scroll { 0.f };
    };

    void edited() noexcept;
    Session &m_session;
    Tab m_tab { Tab::Project };
    bool m_syncing { false };
    uint64_t m_shownTrack { 0 };

    CZ::AKSolidColor m_header { Theme::PaneBar, this };
    Button m_projectTab { "Project", &m_header };
    Button m_trackTab { "Track", &m_header };
    CZ::AKSolidColor m_headerLine { Theme::Divider, this };
    CZ::AKContainer m_titleBox { YGFlexDirectionRow, false, this };
    CZ::AKText m_title { "", &m_titleBox };
    Page m_page { *this, this };
    CZ::AKDragHandle m_grip { CZ::AKDragHandle::Axis::Horizontal, this }; // Its left edge: the width
    float m_gripStart { 0.f };
};

}

#endif
