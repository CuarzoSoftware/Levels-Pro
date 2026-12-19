#ifndef LV_MAINWINDOW_H
#define LV_MAINWINDOW_H

#include <UI/ControlBar.h>
#include <CZ/AK/Nodes/AKDragHandle.h>
#include <CZ/Marco/MFileChooser.h>
#include <UI/MenuGuard.h>
#include <UI/MixerView.h>
#include <UI/MusicalTyping.h>
#include <UI/NewTrackDialog.h>
#include <UI/ProjectChooser.h>
#include <UI/Panels.h>
#include <UI/PianoRoll.h>
#include <UI/PluginWindows.h>
#include <UI/Session.h>
#include <UI/SettingsWindow.h>
#include <UI/ProjectSettings.h>
#include <UI/Tuner.h>
#include <UI/UndoHistory.h>
#include <UI/MixerWindow.h>
#include <UI/NotePad.h>
#include <UI/TracksArea.h>
#include <UI/Tools.h>
#include <UI/Worker.h>
#include <CZ/AK/Nodes/AKWindowButtonGroup.h>
#include <CZ/Marco/MCommands.h>
#include <CZ/Marco/Roles/MDialog.h>
#include <CZ/Marco/Roles/MMenu.h>
#include <CZ/Marco/Roles/MToplevel.h>
#include <CZ/Marco/MDNDOffer.h>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace LV
{

/// The bar between the Tracks area and the Mixer: dragged up and down, it resizes the Mixer.
class Splitter final : public CZ::AKCanvas
{
public:
    explicit Splitter(CZ::AKNode *parent) noexcept;
    CZ::AKDragHandle handle { CZ::AKDragHandle::Axis::Vertical, this }; ///< All of it

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
};

/**
 * @brief The project's window: title bar, control bar, the Tracks area and, below it, the Mixer.
 *
 * [ (o)(o)(o)                 Song - Tracks                          ]
 * [ control bar: mixer | transport | LCD | master volume              ]
 * [ Tracks area                                                       ]
 * [ ================== (drag to resize) ============================= ]
 * [ Mixer, or the Piano Roll (one of them at a time, as in Logic)      ]
 *
 * It also owns what isn't a view: the commands (each with its shortcut, used by the keyboard, the
 * global menu bar and the context menus), the file dialogs and the loading of files.
 */
class MainWindow final : public CZ::MToplevel
{
public:
    MainWindow() noexcept;
    ~MainWindow() noexcept;

    Session session;

    /// Opens a project file, in place of the project there is (its changes are lost, see confirmDiscard()).
    void openProject(const std::filesystem::path &path);
    void addRecent(const std::filesystem::path &path);

    /**
     * @brief What the app is launched for, by this process or another: it opens a project in place
     *        of the one there is (asking about its changes first), or imports audio and MIDI files in
     *        it, each on a track of its own. Without files it just comes forward, or, while it isn't
     *        shown (at startup), the Project Chooser is.
     */
    void handle(const CZ::MAppRequest &request);

    /// Adds audio files as regions, one after another, on the track @p trackId (0: a new track for
    /// each file) starting at @p frame. @p atEnd: new tracks go below the last one (dropped files,
    /// where their preview showed them), else after the selected one.
    void importFiles(const std::vector<std::filesystem::path> &files, uint64_t trackId, int64_t frame, bool atEnd = false);
    /// Standard MIDI Files (those of @p files, all with @p all) as new instrument tracks at @p frame. The rest are left in @p files.
    void importMidiFiles(std::vector<std::filesystem::path> &files, int64_t frame, bool all = false);

    /// Runs a command by its id ("save", "split"…). Returns false if there's no such command or it's disabled.
    bool command(const std::string &id);

    /**
     * @brief Shows the Project Chooser (what the app shows when it starts without a project to
     *        open, and File › New…). This window is shown once a project is chosen; cancelled while
     *        it isn't shown (at startup), the app quits.
     */
    void showProjectChooser(ProjectChooser::Section section = ProjectChooser::Section::NewProject);

protected:
    void keyboardKeyEvent(const CZ::CZKeyboardKeyEvent &e) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;

private:
    void addCommands();
    void setChecked(const std::string &id, std::function<bool()> checked, bool radio = false) { auto *c { m_commands.find(id) }; c->checked = std::move(checked); c->radio = radio; }
    void buildMenuBar();
    void updateMenuBar();
    void showMenu(const std::vector<std::string> &ids, const CZ::CZInputEvent *event);

    /// Commands as menu items (their titles, enabled or not).
    std::vector<MenuItem> commandItems(const std::vector<std::string> &ids);

    /// The shortcut menu of a region (@p region) or of the workspace (session.workspaceTarget's track).
    std::vector<std::string> contextMenu(bool region);

    /// The Tool menu of a tool: at the pointer, or below the button that asks for it. A key chooses
    /// a tool while it's open (T: the Pointer).
    void showToolMenu(ToolSlot slot, const CZ::CZInputEvent *event);
    std::vector<MenuItem> toolItems(ToolSlot slot);
    void showToolKeys(ToolSlot slot); ///< The next menu shown takes the tools' keys, for @p slot
    std::function<bool(uint32_t code, bool shift)> m_menuKeys; ///< For the next menu shown

    /// A menu of anything (MenuItem, Session.h). At the pointer, or below session.menuBelow (then cleared).
    void showItems(const std::vector<MenuItem> &items, const CZ::CZInputEvent *event);

    /// The window's menu emptied for another one, false if the click that asked for it only closes
    /// the one open (see MenuGuard). Then fill m_menu and openMenu().
    bool beginMenu() noexcept;
    /// Opens m_menu where it was asked for: at the pointer, or below session.menuBelow (then cleared).
    void openMenu(const CZ::CZInputEvent *event);

    /// The input or output menu of session.ioTarget's slot.
    void showIOMenu(const CZ::CZInputEvent *event);

    /// The menu of session.sendTarget's send (or, for a new one, the buses).
    void showSendMenu(const CZ::CZInputEvent *event);

    /// The selected tracks' color and icon (Track › Color, Track › Icon; the Inspector strip's icon)
    void showTrackColorMenu(const CZ::CZInputEvent *event);
    void showTrackIconMenu(const CZ::CZInputEvent *event);
    std::vector<MenuItem> trackColorItems();
    std::vector<MenuItem> trackIconItems();

    /// The buses, as items: those used (with the aux playing each) and a few free ones. @p current checked; @p exclude disabled.
    std::vector<MenuItem> busItems(int current, int exclude, std::function<void(int)> choose);
    void updateTitle();
    void setMixerShown(bool shown);
    void setEditorShown(bool shown);
    void setPanels(bool library, bool inspector, bool quickHelp, bool toolbar);
    void setNotePadShown(bool shown);
    bool m_notePadShown { false };
    void openUndoHistory();
    void openMixerWindow();
    void toggleTuner();

    /*
     * Screensets (Logic's): layouts of the window, saved with the project and recalled with the
     * number keys. A change to the layout goes into the screenset shown, unless it's locked.
     */
    Screenset currentLayout() const;
    void storeScreenset();                     ///< The layout as it is, into the screenset shown
    void recallScreenset(int number);          ///< A new number: a new screenset, as the layout is
    void applyScreenset(const Screenset &set);
    void showCurrentScreenset();               ///< After a project was opened
    void askName(const std::string &title, const std::string &name, std::function<void(const std::string&)> then);
    static std::string ScreensetName(int number) { return "Screenset " + std::to_string(number); }
    bool m_applyingScreenset { false };
    void updateToolbar();
    bool m_libraryShown { false }, m_inspectorShown { false }, m_quickHelpShown { false }, m_toolbarShown { false };
    void alert(const std::string &title, const std::string &message);
    void addTrack();
    void openNewTrackDialog();

    /// Makes @p trackId (0: a new track) a Drummer track, with AudioBox Drums (Multi-Output) if it's installed.
    void makeDrummer(uint64_t trackId, const std::string &drummerId);
    void createTracks(const NewTrackChoice &choice);
    void toggleMusicalTyping();
    void record();
    void openSettings(SettingsView::Pane pane);
    void openProjectSettings(ProjectSettingsView::Pane pane);

    /// The command a key press is the shortcut of, if any, run.
    void shortcut(const CZ::CZKeyboardKeyEvent &e);

    /// A key pressed or released in this window, or one another window passes on (a plug-in's):
    /// Musical Typing's first, else a shortcut.
    void appKey(const CZ::CZKeyboardKeyEvent &e);

    /// The menu of session.instrumentTarget's instrument slot: its window, the patches, the CLAP instruments.
    void showInstrumentMenu(const CZ::CZInputEvent *event);
    void openInstrumentWindow(uint64_t trackId);
    void nudgeZoom(double factor);

    /// Runs @p then right away, or after asking what to do with the unsaved changes (not if cancelled).
    void confirmDiscard(std::function<void()> then);
    void newProject();
    /// A project from a template of the Project Chooser, with its Details (Empty Project: the Create New Track dialog opens).
    void newProject(const NewProjectChoice &choice);
    void chooseProject();
    /// This window shown (after the Project Chooser), or brought to the front.
    void showWindow();
    void save(std::function<void()> then = {});
    void saveAs(std::function<void()> then = {});
    void chooseImport();
    void chooseMidiImport();
    void bounce();
    void close();
    void handleDrop(CZ::MDNDOffer &offer, const SkPoint &pos);

    /*
     * Files dragged over the window: read when they come in, measured off the main thread (MIDI
     * files: their tracks), and shown where they would land as the pointer moves (Logic's outline
     * of the regions to come).
     */
    struct DropFile
    {
        std::filesystem::path path;
        bool midi { false }, known { false };
        std::vector<std::string> names; ///< A region each (a MIDI file: each of its tracks with notes)
        std::vector<int64_t> lengths;   ///< Audio: frames at the project's rate. MIDI: ticks, whole bars
        double tempo { 120.0 };         ///< MIDI: the file's (a project without regions takes it)
    };

    void dragEntered(CZ::MDNDOffer &offer);
    void updateDropPreview(const SkPoint &pos);
    void endDropPreview();

    /// Where files dropped at @p pos go: the track (-1: none) and the frame.
    void dropTarget(const SkPoint &pos, int &trackIndex, int64_t &frame);
    std::vector<DropFile> m_dropFiles;
    uint32_t m_dropSerial { 0 };
    SkPoint m_dropPos;
    Worker m_dropProbe;

    /* Plug-ins */
    void scanPlugins();
    /**
     * @brief The plug-in menu (Logic's Audio FX menu), to add an insert to a channel (at @p index:
     *        past the end, after the others), or put another in place of @p replaceSlot.
     *
     * The CLAP effects grouped by type (PluginInfo::category()), each type by vendor when there are
     * several, with a search field on top: typing lists the ones whose name or vendor match
     * instead (Return picks the first one). At the pointer, or below session.menuBelow.
     */
    void pickPlugin(uint64_t trackId, uint64_t replaceSlot = 0, size_t index = SIZE_MAX, const CZ::CZInputEvent *event = nullptr);
    void openPluginWindow(uint64_t trackId, uint64_t slotId);
    void togglePluginWindows();
    void closeOrphanPluginWindows();

    /* Title bar */
    CZ::AKSolidColor m_titleBar { Theme::ControlBar, this };
    CZ::AKWindowButtonGroup m_windowButtons { &m_titleBar };
    CZ::AKContainer m_titleBox { YGFlexDirectionRow, false, &m_titleBar };
    CZ::AKText m_title { "", &m_titleBox };
    CZ::AKContainer m_titleRight { YGFlexDirectionRow, false, &m_titleBar };

    ControlBar m_controlBar { session, this };
    Toolbar m_toolbar;

    // Below the bars: the Library and the Inspector on the left, the Tracks area over the Mixer
    CZ::AKContainer m_main { YGFlexDirectionRow, false, this };
    LibraryView m_library { session, &m_main };
    CZ::AKSolidColor m_libraryLine { Theme::Divider, &m_main };
    InspectorView m_inspector { session, &m_main };
    CZ::AKSolidColor m_inspectorLine { Theme::Divider, &m_main };
    CZ::AKContainer m_content { YGFlexDirectionColumn, false, &m_main };
    TracksArea m_tracks { session, &m_content };
    Splitter m_splitter { &m_content };
    MixerView m_mixer { session, &m_content };
    PianoRoll m_pianoRoll { session, &m_content };
    CZ::AKSolidColor m_notePadLine { Theme::Divider, &m_main };
    NotePadView m_notePad { session, &m_main };
    CZ::AKContainer m_menuAnchor { YGFlexDirectionRow, false, this };

    CZ::MCommands m_commands { this };
    ToolMenu m_menu; ///< Every menu the window shows (a ToolMenu: the Tool menu's keys)
    MenuGuard m_menuGuard { m_menu };

    // Where the last menu opened (screen coordinates, see openMenu()) and in which window: a menu
    // opened from one of its items opens there too (e.g. Replace…, by its plug-in)
    SkIRect m_lastMenuRect { SkIRect::MakeEmpty() };
    bool m_lastMenuInMixer { false };
    std::optional<bool> m_menuInMixer;  // The next one's window, when it's known
    void reopenWhereLast() noexcept;
    CZ::MFileChooser m_fileChooser;
    Worker m_worker;

    Worker m_scanner;                   ///< Looks for the plug-ins installed, at startup
    std::vector<PluginInfo> m_plugins;  ///< What it found
    bool m_scanning { true };
    std::optional<NewProjectChoice> m_pendingNewProject; // Made once the plug-ins it needs are known
    std::map<uint64_t, std::unique_ptr<PluginWindow>> m_pluginWindows; ///< By slot
    std::map<uint64_t, std::unique_ptr<PluginWindow>> m_instrumentWindows; ///< By track
    std::unique_ptr<NewTrackDialog> m_newTrack;
    std::unique_ptr<ProjectChooser> m_projectChooser;
    std::unique_ptr<SettingsWindow> m_settings;
    std::unique_ptr<ProjectSettingsWindow> m_projectSettings;
    std::unique_ptr<UndoHistoryWindow> m_undoHistory;
    std::unique_ptr<MixerWindow> m_mixerWindow; ///< Window › Mixer (the Mixer in a window of its own)
    std::unique_ptr<TunerWindow> m_tuner;       ///< The control bar's Tuner
    std::unique_ptr<MusicalTyping> m_typing;
    std::string m_status; ///< What the worker is doing, shown in the title
    float m_splitStartHeight { 0.f };
    bool m_closing { false };

    /* Global menu bar (Heaven) */
};

}

#endif
