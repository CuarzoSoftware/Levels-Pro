#ifndef LV_PLUGINWINDOWS_H
#define LV_PLUGINWINDOWS_H

#include <UI/Session.h>
#include <UI/MenuGuard.h>
#include <CZ/Core/CZTimer.h>
#include <CZ/Marco/Roles/MMenu.h>
#include <UI/Widgets/Controls.h>
#include <CZ/AK/Nodes/AKContainer.h>
#include <CZ/AK/Nodes/AKSolidColor.h>
#include <CZ/AK/Nodes/AKText.h>
#include <CZ/AK/Nodes/AKTextInput.h>
#include <CZ/AK/Nodes/AKWindowButtonGroup.h>
#include <CZ/Marco/Roles/MToplevel.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct clap_plugin_kay_ui;

namespace LV
{

/// A small window with the app's own title bar (window buttons, centered title): the base of the
/// plug-in windows. Its content goes in `body`.
class ToolWindow : public CZ::MToplevel
{
public:
    ToolWindow(const std::string &title, int width, int height) noexcept;
    ~ToolWindow() noexcept;
    void setWindowTitle(const std::string &title) noexcept;

    /// Shows it or, if it's already open (maybe behind the main window), brings it to the front.
    void present() noexcept;

    /// If a field has the keyboard: its Escape undoes what was typed, it doesn't close the window.
    bool typing() noexcept;

    CZ::AKSolidColor titleBar { Theme::ControlBar, this };
    CZ::AKWindowButtonGroup windowButtons { &titleBar };
    CZ::AKContainer titleBox { YGFlexDirectionRow, false, &titleBar };
    CZ::AKText titleText { "", &titleBox };
    CZ::AKContainer titleRight { YGFlexDirectionRow, false, &titleBar };
    CZ::AKSolidColor titleLine { Theme::Divider, this };
    CZ::AKContainer body { YGFlexDirectionColumn, true, this };
};

/**
 * @brief Asks for a name (Save Setting As…, the Library's Save…), like Logic's save sheets.
 *
 * [ Save Setting As                ]
 * [ Name of the setting:           ]
 * [ [Warm Room                   ] ]
 * [                 Cancel   Save  ]
 */
class NameDialog final : public ToolWindow
{
public:
    NameDialog() noexcept;

    /**
     * @brief Shows it, with @p name selected.
     *
     * @p onSave gets the name typed: what it returns is shown if it's not empty (an error, the
     * dialog stays), else the dialog closes.
     */
    void open(const std::string &title, const std::string &prompt, const std::string &name,
              std::function<std::string(const std::string &name)> onSave) noexcept;

private:
    void save() noexcept;
    CZ::AKContainer m_box { YGFlexDirectionColumn, true, &body };
    CZ::AKText m_prompt { "", &m_box };
    CZ::AKTextInput m_name { "Name", &m_box };
    CZ::AKText m_error { "", &m_box };
    CZ::AKContainer m_buttons { YGFlexDirectionRow, false, &m_box };
    CZ::AKContainer m_spacer { YGFlexDirectionRow, false, &m_buttons };
    Button m_cancel { "Cancel", &m_buttons };
    Button m_save { "Save", &m_buttons };
    std::function<std::string(const std::string &name)> m_onSave;
};

/// The rows of the plug-in picker: name on the left, vendor on the right. Drawn and scrolled by
/// itself (hundreds of plug-ins are common: a node for each would be a waste).
class PickerList final : public CZ::AKCanvas
{
public:
    static constexpr float RowHeight { 26.f };
    explicit PickerList(CZ::AKNode *parent) noexcept;

    /// What to show, and what to say instead when there's nothing.
    void setRows(std::vector<const PluginInfo*> rows, const std::string &emptyText) noexcept;
    const PluginInfo *first() const noexcept { return m_rows.empty() ? nullptr : m_rows.front(); }
    std::function<void(const PluginInfo&)> onPick;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void pointerLeaveEvent(const CZ::CZPointerLeaveEvent &e) override;
    void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;

private:
    int rowAt(float y) const noexcept;
    std::vector<const PluginInfo*> m_rows;
    std::string m_emptyText;
    float m_scroll { 0.f };
    int m_hover { -1 };
};

/**
 * @brief The plug-in picker: a search field over the list of audio effects installed.
 *
 * [ Search                    ]
 * [ Dragonfly Hall Reverb   Michael Willis ]
 * [ …                                      ]
 *
 * Enter picks the first one listed, Escape closes it.
 */
class PluginPicker final : public ToolWindow
{
public:
    PluginPicker() noexcept;

    /// The plug-ins to choose from (kept by the caller, which must outlive the window), or
    /// @p scanning while they're still being looked for.
    void setPlugins(const std::vector<PluginInfo> *plugins, bool scanning) noexcept;

    /// Shows it, empty and ready to type. @p onPick is called with the plug-in chosen (the window closes itself).
    void open(std::function<void(const PluginInfo&)> onPick) noexcept;

private:
    void filter() noexcept;
    const std::vector<PluginInfo> *m_plugins { nullptr };
    bool m_scanning { true };
    std::function<void(const PluginInfo&)> m_onPick;
    CZ::AKContainer m_searchBox { YGFlexDirectionRow, false, &body };
    CZ::AKTextInput m_search { "Search", &m_searchBox };
    PickerList m_list { &body };
};

/// The parameters of a plug-in or an instrument as rows of sliders: name, slider, value. Like the
/// picker's list, one node draws and scrolls them all.
class ParamList final : public CZ::AKCanvas
{
public:
    static constexpr float RowHeight { 26.f }, HeaderHeight { 28.f };
    ParamList(std::shared_ptr<ParamSource> plugin, CZ::AKNode *parent) noexcept;

    /// Shows another one's parameters.
    void setSource(std::shared_ptr<ParamSource> source) noexcept { m_plugin = std::move(source); rebuild(); }

    /// Lists the plug-in's parameters again.
    void rebuild() noexcept;

    /// Reads the values again (the plug-in may have moved them) and redraws if any changed.
    void refresh() noexcept;

    /// The height all the rows take.
    float contentHeight() const noexcept { return m_contentHeight; }

    /// A parameter taken hold of (Begin), moved to a value, let go (End): automation records it.
    enum class Edit { Begin, Value, End };
    std::function<void(Edit edit, const PluginParam &param, double value)> onEdit;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;

private:
    struct Row
    {
        bool header { false };
        std::string title;      // A header's text
        size_t param { 0 };     // Index into the plug-in's parameters
        float y { 0.f };
        double value { 0.0 };
        uint64_t editedMs { 0 }; // When it was last moved here: its value isn't read back right away
    };

    int rowAt(float y) const noexcept;
    SkRect sliderRect(const Row &row, float width) const noexcept;
    void setFromPointer(Row &row) noexcept;

    std::shared_ptr<ParamSource> m_plugin;
    std::vector<Row> m_rows;
    float m_contentHeight { 0.f }, m_scroll { 0.f };
    int m_dragging { -1 };
};

/**
 * @brief A plug-in's window, or a software instrument's (slotId 0).
 *
 * Plug-ins with AudioBox's kay-ui CLAP extension show their own user interface, made with Kay, under
 * Levels Pro's bar; [Controls] switches to their parameters, drawn by Levels Pro like those of every
 * other plug-in (interfaces of their own through CLAP's gui extension need X11, which Cuarzo doesn't have).
 *
 * Its bar has Logic's Settings menu: settings saved by the user (Presets.h) to load (◀ ▶ step
 * through them), save, copy and paste, and the one new instances of the plug-in start with.
 *
 * [ (o)(o)(o)        Dragonfly Room Reverb - Audio 1           ]
 * [ [Bypass] ‹ › [Warm Room ⌄]        48 parameters [Controls] ]
 * [ Dry Level     (=====o-----------)               80.0 %   ]
 * [ …                                                        ]
 */
class PluginWindow final : public ToolWindow
{
public:
    /// @param slotId The insert's slot, or 0 for the track's instrument.
    PluginWindow(Session &session, uint64_t trackId, uint64_t slotId) noexcept;
    uint64_t trackId() const noexcept { return m_trackId; }
    uint64_t slotId() const noexcept { return m_slotId; }

    ~PluginWindow() noexcept;

    /// The title and the bypass button as the project has them now.
    void sync() noexcept;

    /// The keys pressed and released while it has the keyboard that aren't the plug-in's: the
    /// app's (Space plays, Return goes to the beginning, Musical Typing plays...), as in Logic.
    std::function<void(const CZ::CZKeyboardKeyEvent &e)> onOtherKey;

protected:
    void keyboardKeyEvent(const CZ::CZKeyboardKeyEvent &e) override;

private:
    // The plug-in's own user interface (kay-ui), in m_editor
    bool createEditor() noexcept;
    void destroyEditor() noexcept;
    void showEditor(bool show) noexcept;
    void fitEditor(uint32_t width, uint32_t height, bool resizable) noexcept;

    // Its Settings menu, like Logic's
    void syncSetting() noexcept;
    void showSettingsMenu() noexcept;
    void stepSetting(int delta) noexcept;
    void loadSetting(const std::string &name, const std::filesystem::path &path) noexcept;
    void saveSettingAs() noexcept;
    void later(std::function<void()> fn) noexcept;

    Session &m_session;
    uint64_t m_trackId, m_slotId;
    std::shared_ptr<ParamSource> m_plugin;
    std::shared_ptr<PluginInstance> m_editorPlugin; // The plug-in whose interface is in m_editor
    const clap_plugin_kay_ui *m_kayUi { nullptr };
    uint32_t m_generation { 0 };
    int m_ticks { 0 };
    CZ::AKSolidColor m_bar { Theme::PaneBar, &body };
    Button m_bypass { "Bypass", &m_bar };
    Button m_prev { "\u2039", &m_bar };
    Button m_next { "\u203A", &m_bar };
    Button m_setting { "Default", &m_bar };
    CZ::AKContainer m_barSpacer { YGFlexDirectionRow, false, &m_bar };
    CZ::AKText m_count { "", &m_bar };
    Button m_controls { "Controls", &m_bar };
    CZ::AKSolidColor m_barLine { Theme::Divider, &body };
    ParamList m_list;
    CZ::AKContainer m_editor { YGFlexDirectionColumn, true, &body };

    std::string m_settingsId;                 // What its settings are saved under (Project::settingsIdOf())
    std::string m_settingName { "Default" };  // The setting loaded last (or saved)
    std::filesystem::path m_settingPath;      // Its file, empty if it's not one of the user's
    CZ::AKContainer m_anchor { YGFlexDirectionRow, false, this };
    CZ::MMenu m_menu;
    MenuGuard m_menuGuard { m_menu };
    std::function<void()> m_pending; // Run by the timer, out of the event that asked for it
    CZ::CZTimer m_timer;
    std::unique_ptr<NameDialog> m_nameDialog;
};

}

#endif
