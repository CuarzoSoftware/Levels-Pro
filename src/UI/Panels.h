#ifndef LV_PANELS_H
#define LV_PANELS_H

#include <UI/MixerView.h>
#include <UI/QuickHelp.h>
#include <UI/Session.h>
#include <UI/RegionInspector.h>
#include <UI/FlexInspector.h>
#include <UI/GroupInspector.h>
#include <UI/Widgets/Controls.h>
#include <CZ/AK/Nodes/AKDragHandle.h>
#include <CZ/AK/Nodes/AKContainer.h>
#include <CZ/AK/Nodes/AKSolidColor.h>
#include <CZ/AK/Nodes/AKText.h>
#include <CZ/AK/Nodes/AKTextInput.h>
#include <filesystem>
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
 * [     [Delete] [Save…] ]
 *
 * For a software instrument track, the sounds of the built-in instruments: a click on one loads it
 * on the track (as Logic's patches). Like Logic's, it also has:
 *
 * - **Drummer**: the drummers, by genre. Clicking one (or dragging it onto the Tracks area) makes
 *   the track a Drummer track, its kit's outputs in a summing stack (Project::makeDrummerTrack()).
 * - **User Patches**: those saved with Save… (the track's instrument and inserts), for audio
 *   tracks too (their inserts).
 * - With a Drummer region selected: the drummers on the left and their presets on the right (the
 *   built-in ones, then the user's), which load on the selected Drummer regions; Save… saves the
 *   region's settings as a preset.
 */
class LibraryView final : public CZ::AKSolidColor
{
public:
    LibraryView(Session &session, CZ::AKNode *parent) noexcept;
    void sync() noexcept;

    /// A drummer clicked: make @p trackId (0: a new track) a Drummer track.
    std::function<void(uint64_t trackId, const std::string &drummerId)> onMakeDrummer;

    /// A drummer dragged out of the Library and let go at @p pos (the window's coordinates).
    std::function<void(const std::string &drummerId, const SkPoint &pos)> onDropDrummer;

    /// Asks for a name (Save…): see NameDialog::open().
    std::function<void(const std::string &title, const std::string &prompt, const std::string &name,
                       std::function<std::string(const std::string &name)> onSave)> askName;

    /// Something went wrong: tell the user.
    std::function<void(const std::string &title, const std::string &message)> onError;

private:
    /// The browser's two columns: categories on the left, the sounds of the chosen one on the right
    class Browser final : public CZ::AKCanvas
    {
    public:
        static constexpr float RowHeight { 24.f };
        Browser(LibraryView &library, Session &session, CZ::AKNode *parent) noexcept;
        std::string emptyText, query, category;

        /// The user's preset or patch clicked last (what Delete deletes), empty if none.
        std::filesystem::path chosenFile;

        /// A row of the right column.
        struct Entry
        {
            std::string name {}, detail {}; ///< Its name, and what's after it (a drummer's genre)
            std::function<void()> run {};   ///< Clicked
            bool chosen { false };      ///< What the track (or region) has
            std::string drummer {};     ///< A drummer: it can be dragged
            std::filesystem::path file {}; ///< The user's: Delete deletes it
            bool header { false };      ///< A title between groups ("User Presets")
        };

        /// The selected track's Drummer region chosen (the first selected), null if none.
        const Region *drummerRegion() const noexcept;

    protected:
        void draw(SkCanvas &c, const SkSize &size) override;
        void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
        void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
        void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;
    private:
        std::vector<std::string> categories() const;
        std::vector<Entry> entries() const;
        LibraryView &m_library;
        Session &m_session;
        float m_scroll { 0.f };
        std::string m_pressDrummer; // A drummer pressed: dragged past a few pixels, it's dropped somewhere
        SkPoint m_pressPos;
        bool m_dragging { false };
    };

    void save() noexcept;
    void remove() noexcept;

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
    Browser m_browser { *this, m_session, this };
    CZ::AKSolidColor m_footerLine { Theme::Divider, this };
    CZ::AKContainer m_footer { YGFlexDirectionRow, false, this };
    CZ::AKContainer m_footerSpacer { YGFlexDirectionRow, false, &m_footer };
    Button m_delete { "Delete", &m_footer };
    Button m_save { "Save\u2026", &m_footer };
    CZ::AKDragHandle m_grip { CZ::AKDragHandle::Axis::Horizontal, this }; // Its right edge: the width
    float m_gripStart { 0.f };
    std::string m_mode; // What it lists: "instrument", "audio" or "drummer" (a Drummer region's presets)
};

/// Quick Help's box: the name of what's under the pointer, and what it does.
class QuickHelpView final : public CZ::AKCanvas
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
    CZ::AKDragHandle m_widthGrip { CZ::AKDragHandle::Axis::Horizontal, this };  // Its right edge: the width (the strips share it)
    CZ::AKDragHandle m_helpGrip { CZ::AKDragHandle::Axis::Vertical, this };     // Quick Help's bottom edge: its height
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
