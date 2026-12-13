#ifndef LV_PANELS_H
#define LV_PANELS_H

#include <UI/MixerView.h>
#include <UI/QuickHelp.h>
#include <UI/Session.h>
#include <UI/RegionInspector.h>
#include <UI/FlexInspector.h>
#include <UI/GroupInspector.h>
#include <UI/Widgets/Controls.h>
#include <CZ/AK/Nodes/AKContainer.h>
#include <CZ/AK/Nodes/AKSolidColor.h>
#include <CZ/AK/Nodes/AKText.h>
#include <CZ/AK/Nodes/AKTextInput.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace LV
{

/**
 * @brief The Library, on the window's left: the sounds (patches) for the selected track.
 *
 * [ Library   All Sounds ]
 * [        (icon)        ]
 * [ Search Sounds        ]
 * [ categories | sounds  ]
 *
 * For a software instrument track, the sounds of the built-in instruments: a click on one loads it
 * on the track (as Logic's patches). Audio tracks have none.
 */
class LibraryView final : public CZ::AKSolidColor
{
public:
    LibraryView(Session &session, CZ::AKNode *parent) noexcept;
    void sync() noexcept;

private:
    /// The browser's two columns: categories on the left, the sounds of the chosen one on the right
    class Browser final : public Canvas
    {
    public:
        static constexpr float RowHeight { 24.f };
        Browser(Session &session, CZ::AKNode *parent) noexcept;
        std::string emptyText, query, category;
    protected:
        void draw(SkCanvas &c, const SkSize &size) override;
        void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
        void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;
    private:
        std::vector<std::string> categories() const;
        std::vector<const Patch*> sounds() const;
        Session &m_session;
        float m_scroll { 0.f };
    };

    Session &m_session;
    CZ::AKContainer m_header { YGFlexDirectionRow, false, this };
    CZ::AKText m_title { "Library", &m_header };
    CZ::AKText m_scope { "All Sounds", &m_header };
    CZ::AKContainer m_iconBox { YGFlexDirectionRow, false, this };
    TrackIcon m_icon { &m_iconBox };
    CZ::AKText m_trackName { "", this };
    CZ::AKContainer m_searchBox { YGFlexDirectionRow, false, this };
    CZ::AKTextInput m_search { "Search Sounds", &m_searchBox };
    CZ::AKSolidColor m_line { Theme::Divider, this };
    Browser m_browser { m_session, this };
    EdgeGrip m_grip { EdgeGrip::Horizontal, this }; // Its right edge: the width
    float m_gripStart { 0.f };
};

/// Quick Help's box: the name of what's under the pointer, and what it does.
class QuickHelpView final : public Canvas
{
public:
    explicit QuickHelpView(CZ::AKNode *parent) noexcept;
    void setHelp(const HelpText &help) noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;

private:
    HelpText m_help;
};

/**
 * @brief The Inspector, left of the Tracks area: Quick Help on top (when it's on), then the channel
 *        strips of the selected channel and of where it goes (the aux of its bus, or Stereo Out).
 *
 * [ Quick Help           ]
 * [ Track: Audio 1       ]
 * [ strip  |  Stereo Out ]
 */
class InspectorView final : public CZ::AKSolidColor
{
public:
    InspectorView(Session &session, CZ::AKNode *parent) noexcept;

    /// What's shown: Quick Help, the channel strips, or both.
    void setSections(bool quickHelp, bool strips) noexcept;
    void setHelp(const HelpText &help) noexcept { m_help.setHelp(help); }

private:
    void syncStrips() noexcept;
    Session &m_session;
    QuickHelpView m_help { this };
    CZ::AKSolidColor m_helpLine { Theme::Divider, this };
    CZ::AKContainer m_stripsBox { YGFlexDirectionColumn, false, this };
    RegionInspector m_region { m_session, &m_stripsBox };
    GroupInspector m_group { m_session, &m_stripsBox };
    FlexInspector m_flex { m_session, &m_stripsBox }; ///< The selected audio track's Flex mode and parameters
    CZ::AKSolidColor m_trackHeader { Theme::PanelHeader, &m_stripsBox };
    CZ::AKText m_trackTitle { "", &m_trackHeader };
    CZ::AKSolidColor m_headerLine { Theme::Divider, &m_stripsBox };
    CZ::AKContainer m_strips { YGFlexDirectionRow, true, &m_stripsBox }; // Clipped: short of room, the strips lose their top, not cover the Region inspector
    CZ::AKSolidColor m_trackSlot { Theme::Strip, &m_strips }; // Where the selected track's strip goes
    CZ::AKSolidColor m_stripsDivider { Theme::Divider, &m_strips };
    std::unique_ptr<ChannelStrip> m_track, m_dest; // The selected channel, and where it goes (an aux or Stereo Out)
    EdgeGrip m_widthGrip { EdgeGrip::Horizontal, this };  // Its right edge: the width (the strips share it)
    EdgeGrip m_helpGrip { EdgeGrip::Vertical, this };     // Quick Help's bottom edge: its height
    float m_gripStart { 0.f };
    void setHelpHeight(float height) noexcept;
};

/**
 * @brief The toolbar, under the control bar: buttons for frequent commands.
 *
 * Each button runs a command of the window (see MainWindow::command()).
 */
class Toolbar final : public CZ::AKSolidColor
{
public:
    struct Item
    {
        std::string command, label, help;
    };

    Toolbar(std::vector<Item> items, std::function<void(const std::string&)> run, CZ::AKNode *parent) noexcept;

    /// Greys out the buttons of the commands that can't run now, lights the ones that are on.
    void update(const std::function<bool(const std::string&)> &enabled, const std::function<bool(const std::string&)> &on) noexcept;

    /// Tooltips for the buttons whose command has a key (@p shortcut: a command's, "" if none).
    void setTips(const std::function<std::string(const std::string&)> &shortcut) noexcept;

private:
    std::vector<Item> m_items;
    std::vector<std::unique_ptr<Button>> m_buttons;
    std::vector<std::unique_ptr<CZ::AKContainer>> m_gaps;
    CZ::AKSolidColor m_line { Theme::ControlBarLine, this };
};

}

#endif
