#include <UI/MainWindow.h>
#include <UI/RecentProjects.h>
#include <Audio/Bounce.h>
#include <Audio/MidiFile.h>
#include <Audio/AudioFile.h>
#include <CZ/AK/AKApp.h>
#include <CZ/AK/AKScene.h>
#include <CZ/AK/AKTheme.h>
#include <CZ/AK/Nodes/AKCoreTextEditor.h>
#include <CZ/AK/Nodes/AKTextInput.h>
#include <CZ/Core/Events/CZCloseEvent.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/Marco/MApp.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <chrono>
#include <poll.h>
#include <unistd.h>

using namespace CZ;
using namespace CZ::HNClientAPI;
namespace fs = std::filesystem;

namespace LV
{

enum Mods { None = 0, Cmd = 1, ShiftKey = 2, AltKey = 4 };

static const std::vector<FileDialog::Filter> ProjectFilters { { "Levels Pro Projects", { "*.levels" } } };
static const std::vector<FileDialog::Filter> AudioFilters {
    { "Audio Files", { "*.wav", "*.wave", "*.aif", "*.aiff", "*.aifc", "*.flac", "*.mp3", "*.ogg", "*.oga", "*.opus", "*.m4a", "*.aac", "*.wma", "*.caf" } },
    { "All Files", { "*" } } };
static const std::vector<FileDialog::Filter> MidiFilters {
    { "MIDI Files", { "*.mid", "*.midi", "*.smf", "*.kar" } },
    { "All Files", { "*" } } };

static bool IsMidiFile(const fs::path &path)
{
    std::string ext { path.extension().string() };
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c){ return std::tolower(c); });
    return ext == ".mid" || ext == ".midi" || ext == ".smf" || ext == ".kar";
}

/* ------------------------------------------- Splitter ------------------------------------------ */

Splitter::Splitter(AKNode *parent) noexcept : Canvas(parent)
{
    layout().setHeight(7.f);
    layout().setFlexShrink(0.f);
    setCursor(CZCursorShape::ResizeRow);
}

void Splitter::draw(SkCanvas &c, const SkSize &size)
{
    Theme::FillRect(c, SkRect::MakeWH(size.width(), size.height()), Theme::PaneBar);
    setOpaque();
    Theme::FillRect(c, SkRect::MakeWH(size.width(), 1.f), Theme::Divider);
    Theme::FillRect(c, SkRect::MakeXYWH(0.f, size.height() - 1.f, size.width(), 1.f), Theme::Divider);

    // The grip
    Theme::FillRRect(c, SkRect::MakeXYWH(size.width() * 0.5f - 14.f, size.height() * 0.5f - 1.f, 28.f, 2.f), 1.f, 0xFF6A6A6A);
}

void Splitter::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    m_dragging = e.pressed;
    grabPointer(e.pressed);

    if (e.pressed)
    {
        m_startY = AKApp::Get()->pointer().pos().y();

        if (onBegin)
            onBegin();
    }
}

void Splitter::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    Canvas::pointerMoveEvent(e);

    if (m_dragging && onDrag)
        onDrag(AKApp::Get()->pointer().pos().y() - m_startY);
}

/* ------------------------------------------ MainWindow ----------------------------------------- */

// The toolbar's buttons, as Logic's (those it has that Levels Pro can do). Empty: a gap
static std::vector<Toolbar::Item> ToolbarItems()
{
    return {
        { "import", "Import", "Imports audio files on the selected track, at the playhead. (⌃⇧I)" },
        { "new-track", "New Track", "Opens the Create New Track dialog: a software instrument or an audio track. (⌃⌥N)" },
        {},
        { "split", "Split", "Cuts the selected regions (or those of the selected track) at the playhead. (⌃T)" },
        { "repeat", "Repeat", "Places a copy of the selected regions right after them. (⌃R)" },
        { "loop", "Loop", "Makes the selected regions repeat until the next region of their track. (L)" },
        {},
        { "cycle-regions", "Set Cycle", "Sets the cycle to the selected regions and turns it on. (⌃U)" },
        { "snap", "Snap", "Snaps regions and the playhead to the grid. (⌃G)" },
        {},
        { "zoom-out", "Zoom Out", "Shows more of the timeline. (⌃←)" },
        { "zoom-in", "Zoom In", "Shows the timeline in more detail. (⌃→)" },
        {},
        { "bounce", "Bounce", "Renders the project (or the cycle, if it's on) to a WAVE file. (⌃B)" },
    };
}

MainWindow::MainWindow() noexcept :
    m_toolbar(ToolbarItems(), [this](const std::string &id){ command(id); }, this)
{
    // While it's in use, the engine keeps its small buffer
    onStatesChanged.subscribe(this, [this](const auto&){
        Session::SetWindowActive(this, mapped() && states().has(CZWinActivated));

        // Keys held for Musical Typing won't be released here once another window has the keyboard
        if (!states().has(CZWinActivated) && m_typing)
            m_typing->releaseAll();
    });
    onMappedChanged.subscribe(this, [this]{ Session::SetWindowActive(this, mapped() && states().has(CZWinActivated)); });

    setColor(Theme::Workspace);
    layout().setFlexDirection(YGFlexDirectionColumn);
    layout().setWidth(1280.f);
    layout().setHeight(800.f);
    setMinSize(SkISize::Make(760, 420));
    setKeyboardFocusable(true);

    // Maximized when it opens. The compositor says it can maximize windows with its first
    // configure (xdg-shell 5): asked then, before the first frame
    if (wmCapabilities().has(MaximizeCap))
        setMaximized(true);
    else
        onWMCapabilitiesChanged.subscribe(this, [this]{
            if (m_maximizedOnOpen || !wmCapabilities().has(MaximizeCap))
                return;

            m_maximizedOnOpen = true;
            setMaximized(true);
        });

    /* Title bar: window buttons | title | a spacer as wide as the buttons, so the title is centered */

    m_titleBar.userCaps.add(UCWindowMove);
    m_titleBar.layout().setFlexDirection(YGFlexDirectionRow);
    m_titleBar.layout().setHeight(Theme::TitleBarHeight);
    m_titleBar.layout().setFlexShrink(0.f);
    m_titleBar.layout().setAlignItems(YGAlignCenter);
    m_titleBar.layout().setPadding(YGEdgeHorizontal, 10.f);
    m_titleBar.layout().setGap(YGGutterColumn, 8.f);
    m_windowButtons.layout().setFlexShrink(0.f);
    m_titleBox.layout().setFlex(1.f);
    m_titleBox.layout().setMinWidth(0.f);
    m_titleBox.layout().setJustifyContent(YGJustifyCenter);
    m_title.setFontSize(13.f);
    m_title.setTextColor(0xFFDCDCDC);
    m_title.setTruncates(true);
    m_title.layout().setFlexShrink(1.f);
    m_titleRight.layout().setFlexShrink(0.f);
    m_titleRight.layout().setWidth(3 * AKTheme::WindowButtonSize.width() + 2 * AKTheme::WindowButtonGap);

    // The title and the spaces around it take no input: a drag anywhere on the bar moves the window
    static const SkRegion NoTitleInput;
    m_titleBox.setInputRegion(&NoTitleInput);
    m_title.setInputRegion(&NoTitleInput);
    m_titleRight.setInputRegion(&NoTitleInput);

    m_main.layout().setFlex(1.f);
    m_main.layout().setMinHeight(0.f);
    m_content.layout().setFlex(1.f);
    m_content.layout().setMinWidth(0.f);
    m_libraryLine.layout().setWidth(1.f);
    m_libraryLine.layout().setFlexShrink(0.f);
    m_inspectorLine.layout().setWidth(1.f);
    m_inspectorLine.layout().setFlexShrink(0.f);
    m_tracks.layout().setFlex(1.f);
    m_tracks.layout().setMinHeight(0.f);
    QuickHelp::Set(&m_splitter, "Mixer Height", "Drag to make the Mixer taller or shorter.");
    m_mixer.layout().setFlexShrink(0.f);

    m_menuAnchor.layout().setPositionType(YGPositionTypeAbsolute);
    m_menuAnchor.layout().setWidth(1.f);
    m_menuAnchor.layout().setHeight(1.f);

    // It resizes the pane shown below the Tracks area: the Mixer or the Piano Roll
    m_splitter.onBegin = [this]{ m_splitStartHeight = m_mixer.visible() ? m_mixer.layout().height().value : m_pianoRoll.layout().height().value; };
    m_splitter.onDrag = [this](float dy){
        const bool mixer { m_mixer.visible() };
        const float min { mixer ? m_mixer.minHeight() : 200.f };
        const float max { std::max(min, SkIntToScalar(m_content.worldRect().height()) - 160.f) };
        (mixer ? static_cast<AKNode&>(m_mixer) : static_cast<AKNode&>(m_pianoRoll)).layout().setHeight(std::clamp(m_splitStartHeight - dy, min, max));
        storeScreenset();
    };

    m_notePadLine.layout().setWidth(1.f);
    m_notePadLine.layout().setFlexShrink(0.f);
    setNotePadShown(false);

    setEditorShown(false);
    setMixerShown(false);
    setPanels(false, true, false, false); // The Inspector shown, as in a new Logic project

    /* Session */

    session.request = [this](const std::string &what, const CZInputEvent *event){
        if (what == "tool-menu-left" || what == "tool-menu-cmd" || what == "tool-menu-right")
            showToolMenu(what == "tool-menu-left" ? ToolSlot::Left : what == "tool-menu-cmd" ? ToolSlot::Command : ToolSlot::Right, event);
        else if (what == "track-menu")
        {
            std::vector<MenuItem> items { commandItems({ "new-track", "new-audio-track", "new-instrument-track", "new-drummer-track", "duplicate-track", "duplicate-track-content", "-",
                                                         "rename-track", "delete-track", "-" }) };

            // Its color and icon, nested (Logic's track header menu has them too)
            if (session.project.selectedTrack())
            {
                MenuItem color { "Track Color" };
                color.submenu = trackColorItems();
                items.push_back(std::move(color));
                MenuItem icon { "Track Icon" };
                icon.submenu = trackIconItems();
                items.push_back(std::move(icon));
                items.push_back({});
            }

            for (MenuItem &item : commandItems({ "create-stack", "flatten-stack", "toggle-stack", "-", "mute", "solo", "-", "groove-track", "match-groove", "-",
                                                         "toggle-automation", "-", "import" }))
                items.push_back(std::move(item));

            showItems(items, event);
        }
        else if (what == "track-icon-menu")
            showTrackIconMenu(event);
        else if (what == "region-menu" || what == "workspace-menu")
            showMenu(contextMenu(what == "region-menu"), event);
        else if (what == "tool-region-menu" || what == "tool-workspace-menu")
        {
            // Settings › General › Right Mouse Button: Opens Tool and Shortcut Menu
            std::vector<MenuItem> items { toolItems(ToolSlot::Left) };
            items.push_back({});

            for (MenuItem &item : commandItems(contextMenu(what == "tool-region-menu")))
                items.push_back(std::move(item));

            showToolKeys(ToolSlot::Left);
            showItems(items, event);
        }
        else if (what == "instrument-menu")
            showInstrumentMenu(event);
        else if (what == "instrument-open")
            openInstrumentWindow(session.instrumentTarget.trackId);
        else if (what == "plugin-menu")
            showMenu({ "plugin-open", "plugin-bypass", "plugin-replace", "-", "plugin-remove" }, event);
        else if (what == "io-menu")
            showIOMenu(event);
        else if (what == "send-menu")
            showSendMenu(event);
        else
            command(what);
    };

    session.showMenu = [this](const std::vector<MenuItem> &items, const CZInputEvent *event){ showItems(items, event); };
    session.onViewChanged.subscribe(this, [this]{ storeScreenset(); }); // The zoom
    session.onCatchChanged.subscribe(this, [this]{ updateMenuBar(); });
    session.later = [this](std::function<void()> fn){ later(std::move(fn)); };
    session.askName = [this](const std::string &title, const std::string &name, std::function<void(const std::string &)> then){ askName(title, name, std::move(then)); };
    session.onTransportChanged.subscribe(this, [this]{ updateMenuBar(); }); // Recording, the metronome, the count-in
    session.onTunerChanged.subscribe(this, [this]{ updateMenuBar(); });

    session.project.onChanged.subscribe(this, [this](uint32_t changes){
        updateTitle();
        updateMenuBar();

        // Windows of plug-ins that are gone (not from here: this may come from one of them)
        if (changes & (Project::Plugins | Project::Structure))
            later([this]{ closeOrphanPluginWindows(); });
    });

    session.onTick.subscribe(this, [this]{
        if (!m_later.empty())
        {
            const auto fns { std::move(m_later) };
            m_later.clear();

            for (const auto &fn : fns)
                fn();
        }

        if (m_quickHelpShown)
            m_inspector.setHelp(QuickHelp::UnderPointer());

        // Once mapped, the window is exported for the file chooser (a child of it)
        if (mapped())
            m_export.exportSurface(wlSurface());

        // The keyboard is the window's whenever no text field has it
        if (!scene().keyboardFocus())
            setKeyboardFocus(true);
    });

    m_worker.onBusyChanged = [this]{
        if (!m_worker.busy())
            m_status.clear();

        updateTitle();
    };

    onBeforeClose.subscribe(this, [this](const CZCloseEvent &e){
        if (m_closing || !session.project.dirty())
            return;

        e.ignore();
        later([this]{ close(); });
    });

    /* Files dropped on the window */

    const auto offerFiles { [](MDNDOffer &offer, const SkPoint &){
        if (!offer.hasMimeType("text/uri-list"))
            return;

        offer.accept("text/uri-list");
        offer.setActions(MDNDOffer::Copy, MDNDOffer::Copy);
    } };

    onDNDEnter.subscribe(this, [this, offerFiles](MDNDOffer &offer, const SkPoint &pos){
        offerFiles(offer, pos);
        dragEntered(offer);
        updateDropPreview(pos);
    });
    onDNDMotion.subscribe(this, [this, offerFiles](MDNDOffer &offer, const SkPoint &pos){
        offerFiles(offer, pos);
        updateDropPreview(pos);
    });
    onDNDLeave.subscribe(this, [this](MDNDOffer &){ endDropPreview(); });
    onDNDDrop.subscribe(this, [this](MDNDOffer &offer, const SkPoint &pos){
        endDropPreview();
        handleDrop(offer, pos);
    });

    addCommands();
    m_toolbar.setTips([this](const std::string &id){ const auto it { m_commands.find(id) }; return it == m_commands.end() ? std::string() : it->second.shortcut; });
    buildMenuBar();
    scanPlugins();

    /* A new project with one audio track */

    session.alert = [this](const std::string &title, const std::string &message){ alert(title, message); };

    // The Library's drummers, user patches and Drummer presets
    m_library.onError = [this](const std::string &title, const std::string &message){ alert(title, message); };
    m_library.askName = [this](const std::string &title, const std::string &, const std::string &name, std::function<std::string(const std::string&)> onSave){
        askName(title, name, [this, title, onSave](const std::string &typed){
            std::string chosen { typed };

            while (!chosen.empty() && (std::isspace((unsigned char)chosen.front()) || chosen.front() == '#'))
                chosen.erase(chosen.begin());

            while (!chosen.empty() && std::isspace((unsigned char)chosen.back()))
                chosen.pop_back();

            if (chosen.empty())
                return;

            if (const std::string error { onSave(chosen) }; !error.empty())
                alert("It couldn’t be saved.", error);
        });
    };
    m_library.onMakeDrummer = [this](uint64_t trackId, const std::string &drummer){ later([this, trackId, drummer]{ makeDrummer(trackId, drummer); }); };
    m_library.onDropDrummer = [this](const std::string &drummer, const SkPoint &pos){
        // On a software instrument track: it becomes a Drummer track. Below the last track: a new one
        const SkIRect ws { m_tracks.workspaceRect() };
        const SkPoint local { pos.x() - SkIntToScalar(ws.x() - worldRect().x()), pos.y() - SkIntToScalar(ws.y() - worldRect().y()) };

        if (local.x() < 0.f || local.y() < 0.f || local.x() >= ws.width() || local.y() >= ws.height())
            return;

        auto &p { session.project };
        const int index { m_tracks.workspace().trackAt(local.y()) };
        uint64_t trackId { 0 };

        if (index >= 0 && index < int(p.tracks().size()) && p.tracks()[size_t(index)].instrumentTrack())
        {
            const Track &t { p.tracks()[size_t(index)] };

            if (!t.drummer.empty())
            {
                p.setTrackDrummer(t.id, drummer);
                return;
            }

            trackId = t.id;
        }

        later([this, trackId, drummer]{ makeDrummer(trackId, drummer); });
    };
    session.confirm = [this](const std::string &title, const std::string &message, const std::string &no, const std::string &yesLabel,
                             std::function<void()> yes){
        // Out of the event that asked (a drag let go): the dialog opens on the next turn
        later([this, title, message, no, yesLabel, yes]{
            m_dialog = std::make_unique<MDialog>(title, message);
            m_dialog->addButton(no, MDialog::Role::Cancel);
            m_dialog->addButton(yesLabel, MDialog::Role::Default, [this, yes]{ later(yes); return true; });
            m_dialog->open(*this);
        });
    };
    session.startEngine();
    newProject();
    setKeyboardFocus(true);
}

MainWindow::~MainWindow() noexcept
{
    Session::SetWindowActive(this, false);
}

/* ------------------------------------------- Commands ------------------------------------------ */

void MainWindow::add(const std::string &id, const std::string &title, const std::string &shortcut, UInt32 key, int mods, std::function<void()> run, std::function<bool()> enabled)
{
    m_commands[id] = { title, shortcut, key, bool(mods & Cmd), bool(mods & ShiftKey), bool(mods & AltKey), std::move(run), std::move(enabled) };
    m_commandOrder.emplace_back(id);
}

void MainWindow::addCommands()
{
    auto &p { session.project };
    const auto hasRegions { [this]{ return session.project.hasSelectedRegions(); } };

    // Editing commands act on the Piano Roll's notes when it was the last clicked, on regions otherwise
    const auto roll { [this]{ return session.focus == Session::Focus::PianoRoll && m_pianoRoll.visible() && m_pianoRoll.tab() == PianoRoll::Tab::PianoRoll; } };
    const auto hasNotes { [this]{ return m_pianoRoll.hasSelectedNotes(); } };
    const auto hasTrack { [this]{ return session.project.selectedTrack() != nullptr; } };

    /* File */
    add("new", "New", "⌃N", KEY_N, Cmd, [this]{ confirmDiscard([this]{ newProject(); }); });
    add("open", "Open…", "⌃O", KEY_O, Cmd, [this]{ confirmDiscard([this]{ chooseProject(); }); });
    add("save", "Save", "⌃S", KEY_S, Cmd, [this]{ save(); });
    add("save-as", "Save As…", "⌃⇧S", KEY_S, Cmd | ShiftKey, [this]{ saveAs(); });
    add("import", "Import Audio File…", "⌃⇧I", KEY_I, Cmd | ShiftKey, [this]{ chooseImport(); });
    add("import-midi", "Import MIDI File…", "", 0, None, [this]{ chooseMidiImport(); });
    add("bounce", "Bounce Project…", "⌃B", KEY_B, Cmd, [this]{ bounce(); }, [this]{ return session.project.length() > 0 && !m_worker.busy(); });
    add("close", "Close", "⌃W", KEY_W, Cmd, [this]{ close(); });

    /* Edit */
    add("undo", "Undo", "⌃Z", KEY_Z, Cmd, [&p]{ p.undo(); }, [&p]{ return p.canUndo(); });
    add("redo", "Redo", "⌃⇧Z", KEY_Z, Cmd | ShiftKey, [&p]{ p.redo(); }, [&p]{ return p.canRedo(); });
    add("undo-history", "Undo History…", "⌃⌥Z", KEY_Z, Cmd | AltKey, [this]{ openUndoHistory(); });
    add("delete-undo-history", "Delete Undo History", "", 0, None, [&p]{ p.clearUndoHistory(); }, [&p]{ return p.canUndo() || p.canRedo(); });
    add("cut", "Cut", "⌃X", KEY_X, Cmd, [this, &p, roll]{ roll() ? m_pianoRoll.cutNotes() : p.cutSelectedRegions(); },
        [roll, hasRegions, hasNotes]{ return roll() ? hasNotes() : hasRegions(); });
    add("copy", "Copy", "⌃C", KEY_C, Cmd, [this, &p, roll]{ roll() ? m_pianoRoll.copyNotes() : p.copySelectedRegions(); },
        [roll, hasRegions, hasNotes]{ return roll() ? hasNotes() : hasRegions(); });
    add("paste", "Paste", "⌃V", KEY_V, Cmd, [this, roll]{ roll() ? m_pianoRoll.pasteNotes() : session.project.pasteAt(session.playhead()); },
        [this, roll]{ return roll() ? m_pianoRoll.canPaste() && !m_pianoRoll.regions().empty()
                                    : session.project.canPaste() && session.project.selectedAudioTrack(); });
    const auto hasMarquee { [this]{ return !session.marquee.empty(); } };
    add("delete", "Delete", "⌫", KEY_BACKSPACE, None, [this, &p, roll]{
            // Selected automation points first (like Logic's), then the marquee, then the regions
            if (roll())
                m_pianoRoll.deleteSelected();
            else if (p.deleteSelectedAutoPoints())
                return;
            else if (const auto m { session.marquee }; !m.empty())
            {
                p.deleteRange(m.tracks, m.from, m.to);
                session.setMarquee({});
            }
            else
                p.deleteSelectedRegions();
        },
        [&p, roll, hasRegions, hasNotes, hasMarquee]{ return roll() ? hasNotes() : hasRegions() || hasMarquee() || p.hasSelectedAutoPoints(); });
    add("select-all", "Select All", "⌃A", KEY_A, Cmd, [this, &p, roll]{ roll() ? m_pianoRoll.selectAll() : p.selectAllRegions(); });
    add("split", "Split at Playhead", "⌃T", KEY_T, Cmd, [this]{
        // A marquee: at its edges
        if (const auto m { session.marquee }; !m.empty())
        {
            session.project.splitRange(m.tracks, m.from, m.to);
            session.setMarquee({});
        }
        else
            session.project.splitAt(session.playhead());
    });
    add("join", "Join Regions", "⌃J", KEY_J, Cmd, [this]{
        std::string error;

        if (!session.project.joinRegions(session.project.selectedRegionIds(), error))
            alert("The regions can't be joined", error);
    }, hasRegions);
    add("mute-regions", "Mute/Unmute Regions", "⌃M", KEY_M, Cmd, [&p]{
        // The first one's new state goes for all of them
        const auto ids { p.selectedRegionIds() };
        const Region *first { ids.empty() ? nullptr : p.findRegion(ids.front()) };
        const bool mute { first && !first->muted };
        p.editRegions(ids, [mute](Track &, Region &r){ r.muted = mute; });
    }, hasRegions);
    add("tool-menu", "Show Tool Menu", "T", KEY_T, None, [this]{ showToolMenu(ToolSlot::Left, nullptr); });
    add("repeat", "Repeat", "⌃R", KEY_R, Cmd, [&p]{ p.repeatSelectedRegions(); }, hasRegions);
    add("loop", "Loop", "L", KEY_L, None, [&p]{ p.toggleLoopSelectedRegions(); }, hasRegions);
    add("cycle-regions", "Set Cycle by Regions", "⌃U", KEY_U, Cmd, [&p]{ p.setCycleBySelection(); }, hasRegions);

    /* Track */
    add("new-track", "New Tracks…", "⌃⌥N", KEY_N, Cmd | AltKey, [this]{ openNewTrackDialog(); });
    add("new-audio-track", "New Audio Track", "⌃⌥A", KEY_A, Cmd | AltKey, [this]{ addTrack(); });
    add("new-instrument-track", "New Software Instrument Track", "⌃⌥S", KEY_S, Cmd | AltKey, [this]{
        session.project.addTrack({}, Track::Kind::Instrument);
    });
    add("new-drummer-track", "New Drummer Track", "⌃⌥U", KEY_U, Cmd | AltKey, [this]{ makeDrummer(0, DefaultDrummer().id); });
    add("rename-track", "Rename Track", "⇧Return", KEY_ENTER, ShiftKey, [this]{ m_tracks.renameSelectedTrack(); }, hasTrack);
    add("track-color", "Track Color…", "⌥C", KEY_C, AltKey, [this]{ showTrackColorMenu(nullptr); }, hasTrack);
    add("track-icon", "Track Icon…", "", 0, None, [this]{ showTrackIconMenu(nullptr); }, hasTrack);
    const auto canDuplicate { [&p]{ const Track *t { p.selectedTrack() }; return t && p.trackIndex(t->id) >= 0 && !p.stackMain(*t); } }; // Not an aux nor a stack

    // Track stacks (Logic's): of the selected tracks
    const auto canStack { [&p]{ return std::ranges::any_of(p.selectedTrackIds(), [&p](uint64_t id){
        const Track *t { p.track(id) }; return t && p.trackIndex(id) >= 0 && !p.stackMain(*t); }); } };
    const auto stackOf { [&p]() -> uint64_t {
        const Track *t { p.selectedTrack() };
        return !t ? 0 : p.stackMain(*t) ? t->id : t->stack; } };
    add("create-stack", "Create Track Stack…", "⌃⇧D", KEY_D, Cmd | ShiftKey, [this, &p]{
        std::vector<MenuItem> items;
        items.push_back({ "Folder Stack: controls them as one, their routing as it is", [&p]{ p.createStack(p.selectedTrackIds(), false); } });
        items.push_back({ "Summing Stack: their outputs to one aux (a subgroup)", [&p]{ p.createStack(p.selectedTrackIds(), true); } });
        session.menuBelow = {};
        showItems(items, nullptr);
    }, canStack);
    add("create-folder-stack", "Create Folder Stack", "⌃⇧H", KEY_H, Cmd | ShiftKey, [&p]{ p.createStack(p.selectedTrackIds(), false); }, canStack);
    add("create-summing-stack", "Create Summing Stack", "⌃⇧G", KEY_G, Cmd | ShiftKey, [&p]{ p.createStack(p.selectedTrackIds(), true); }, canStack);
    add("flatten-stack", "Flatten Stack", "", 0, None, [&p, stackOf]{ p.flattenStack(stackOf()); }, [stackOf]{ return stackOf() != 0; });
    add("toggle-stack", "Show/Hide Subtracks", "", 0, None, [&p, stackOf]{
        if (const Track *m { p.track(stackOf()) }) p.setStackOpen(m->id, !m->stackOpen); }, [stackOf]{ return stackOf() != 0; });
    add("duplicate-track", "New Track with Duplicate Settings", "⌃D", KEY_D, Cmd, [&p]{ p.duplicateTrack(p.selectedTrackId(), false); }, canDuplicate);
    add("duplicate-track-content", "Duplicate Track with Content", "⌃⌥⇧D", KEY_D, Cmd | AltKey | ShiftKey,
        [&p]{ p.duplicateTrack(p.selectedTrackId(), true); }, canDuplicate);
    add("delete-track", "Delete Track", "⌃⌫", KEY_BACKSPACE, Cmd, [&p]{ p.removeTrack(p.selectedTrackId()); }, hasTrack);
    add("mute", "Mute Track", "M", KEY_M, None, [&p]{ if (auto *t { p.selectedTrack() }) p.setTrackMute(t->id, !t->mute); }, hasTrack);
    add("solo", "Solo Track", "S", KEY_S, None, [&p]{ if (auto *t { p.selectedTrack() }) p.setTrackSolo(t->id, !t->solo); }, hasTrack);
    // The next shown track (subtracks of closed stacks skipped)
    const auto step { [&p](int dir) {
        for (int i { p.trackIndex(p.selectedTrackId()) + dir }; i >= 0 && i < int(p.tracks().size()); i += dir)
            if (!p.trackHidden(p.tracks()[size_t(i)]))
            {
                p.selectTrack(p.tracks()[size_t(i)].id);
                return;
            }
    } };
    add("track-up", "Select Previous Track", "Up", KEY_UP, None, [step]{ step(-1); });
    add("track-down", "Select Next Track", "Down", KEY_DOWN, None, [step]{ step(1); });

    /* MIDI: regions, the Piano Roll, Musical Typing */
    add("create-midi-region", "Create MIDI Region", "", 0, None, [this]{
        // A bar long, at the start of the bar right-clicked
        auto &p { session.project };
        const int64_t bar { p.barAtFrame(session.workspaceTarget.frame) }, at { p.barFrame(bar) };
        p.addMidiRegion(session.workspaceTarget.trackId, at, p.barFrame(bar + 1) - at);
    }, [this]{
        const Track *t { session.project.track(session.workspaceTarget.trackId) };
        return t && t->instrumentTrack();
    });
    add("open-piano-roll", "Open in Piano Roll", "", 0, None, [this]{
        setEditorShown(true);
        m_pianoRoll.reveal();
    }, [this]{
        for (const Region *r : session.project.selectedRegions())
            if (r->midi)
                return true;
        return false;
    });
    add("toggle-editor", "Show Editor", "E", KEY_E, None, [this]{ setEditorShown(!m_pianoRoll.visible()); });
    add("musical-typing", "Show Musical Typing", "⌃K", KEY_K, Cmd, [this]{ toggleMusicalTyping(); });
    add("quantize", "Quantize Notes", "Q", KEY_Q, None, [this]{ m_pianoRoll.quantizeNotes(); },
        [this, roll]{ return roll() && !m_pianoRoll.regions().empty() && m_pianoRoll.quantize > 0; });
    add("transpose-up", "Transpose Up a Semitone", "⌥↑", KEY_UP, AltKey, [this]{ m_pianoRoll.transpose(1); }, [roll, hasNotes]{ return roll() && hasNotes(); });
    add("transpose-down", "Transpose Down a Semitone", "⌥↓", KEY_DOWN, AltKey, [this]{ m_pianoRoll.transpose(-1); }, [roll, hasNotes]{ return roll() && hasNotes(); });
    add("octave-up", "Transpose Up an Octave", "⌥⇧↑", KEY_UP, ShiftKey | AltKey, [this]{ m_pianoRoll.transpose(12); }, [roll, hasNotes]{ return roll() && hasNotes(); });
    add("octave-down", "Transpose Down an Octave", "⌥⇧↓", KEY_DOWN, ShiftKey | AltKey, [this]{ m_pianoRoll.transpose(-12); }, [roll, hasNotes]{ return roll() && hasNotes(); });

    /* Transport */
    add("play", "Play or Stop", "Space", KEY_SPACE, None, [this]{ session.togglePlay(); });
    add("return", "Go to Beginning", "Return", KEY_ENTER, None, [this]{
        session.locate(0);
        m_tracks.revealPlayhead();
    });
    add("rewind", "Rewind", ",", KEY_COMMA, None, [this]{
        const Project &p { session.project };
        int64_t bar { p.barAtFrame(session.playhead()) };

        if (p.barFrame(bar) >= session.playhead())
            bar--;

        session.locate(std::max<int64_t>(0, p.barFrame(bar)));
        m_tracks.revealPlayhead();
    });
    add("forward", "Forward", ".", KEY_DOT, None, [this]{
        session.locate(session.project.barFrame(session.project.barAtFrame(session.playhead()) + 1));
        m_tracks.revealPlayhead();
    });
    /* Global tracks (Track › Global Tracks) and markers (Navigate) */
    add("global-tracks", "Show Global Tracks", "⌥G", KEY_G, AltKey, [&p]{ p.setGlobalTracksShown(!p.globalTracksShown()); });
    setChecked("global-tracks", [&p]{ return p.globalTracksShown(); });

    for (const auto &[id, title, lane] : { std::tuple { "global-arrangement", "Arrangement Track", LaneArrangement },
                                           std::tuple { "global-marker", "Marker Track", LaneMarker },
                                           std::tuple { "global-signature", "Signature Track", LaneSignature },
                                           std::tuple { "global-tempo", "Tempo Track", LaneTempo } })
    {
        add(id, title, "", 0, None, [&p, lane]{
            p.setGlobalLaneShown(lane, !p.globalLaneShown(lane));
            p.setGlobalTracksShown(true);
        });
        setChecked(id, [&p, lane]{ return p.globalLaneShown(lane); });
    }

    add("create-marker", "Create Marker", "", 0, None, [this, &p]{
        // At the bar nearest the playhead (Logic's)
        const int64_t tick { p.framesToTicks(session.playhead()) };
        const int64_t bar { p.timeMap().barAt(double(tick)) };
        const int64_t a { p.timeMap().barTick(bar) }, b { p.timeMap().barTick(bar + 1) };
        p.addMarker(tick - a <= b - tick ? a : b);
        p.setGlobalLaneShown(LaneMarker, true);
    });
    add("next-marker", "Go to Next Marker", "", 0, None, [this, &p]{
        if (const Marker *m { p.nextMarker(p.framesToTicks(session.playhead())) })
        {
            session.locate(p.ticksToFrames(m->tick));
            m_tracks.revealPlayhead();
        }
    }, [this, &p]{ return p.nextMarker(p.framesToTicks(session.playhead())) != nullptr; });
    add("previous-marker", "Go to Previous Marker", "", 0, None, [this, &p]{
        if (const Marker *m { p.previousMarker(p.framesToTicks(session.playhead())) })
        {
            session.locate(p.ticksToFrames(m->tick));
            m_tracks.revealPlayhead();
        }
    }, [this, &p]{ return p.previousMarker(p.framesToTicks(session.playhead())) != nullptr; });
    add("add-section", "Create Arrangement Marker", "", 0, None, [&p]{
        p.addSection();
        p.setGlobalLaneShown(LaneArrangement, true);
        p.setGlobalTracksShown(true);
    });

    /* Record */
    const auto canArm { [this]{ const Track *t { session.project.selectedTrack() }; return t && t->canRecord(); } };
    add("record", "Record", "R", KEY_R, None, [this]{ record(); }, [this]{ return !session.recording(); });
    add("metronome", "Metronome", "K", KEY_K, None, [this]{ session.toggleMetronome(); });
    setChecked("metronome", [this]{ return session.settings.metronome; });
    add("count-in", "Count-in", "⇧K", KEY_K, ShiftKey, [this]{ session.toggleCountIn(); });
    setChecked("count-in", [this]{ return session.settings.countIn; });

    for (int bars = 1; bars <= 4; bars++)
    {
        const std::string id { "count-in-" + std::to_string(bars) };
        add(id, std::to_string(bars) + (bars == 1 ? " Bar" : " Bars"), "", 0, None, [this, bars]{ session.setCountInBars(bars); });
        setChecked(id, [this, bars]{ return session.settings.countInBars == bars; }, true);
    }

    // Record › Overlapping MIDI Recordings (Logic's)
    for (const auto &[id, title, overlap] : { std::tuple { "midi-overlap-merge", "Merge", MidiOverlap::Merge },
                                              std::tuple { "midi-overlap-tracks", "Create Tracks", MidiOverlap::CreateTracks },
                                              std::tuple { "midi-overlap-tracks-mute", "Create Tracks and Mute", MidiOverlap::CreateTracksAndMute },
                                              std::tuple { "midi-overlap-replace", "Replace", MidiOverlap::Replace } })
    {
        add(id, title, "", 0, None, [this, overlap]{
            session.settings.midiOverlap = overlap;
            session.settings.save();
        });
        setChecked(id, [this, overlap]{ return session.settings.midiOverlap == overlap; }, true);
    }

    add("record-enable", "Record Enable Track", "", 0, None, [&p]{
        if (const Track *t { p.selectedTrack() })
            p.setTrackRecordEnabled(t->id, !t->recordEnabled);
    }, canArm);
    setChecked("record-enable", [&p]{ const Track *t { p.selectedTrack() }; return t && t->recordEnabled; });
    add("input-monitoring", "Input Monitoring", "", 0, None, [&p]{
        if (const Track *t { p.selectedTrack() })
            p.setTrackInputMonitoring(t->id, !t->inputMonitoring);
    }, canArm);
    setChecked("input-monitoring", [&p]{ const Track *t { p.selectedTrack() }; return t && t->inputMonitoring; });
    // Not in the menus: the bar has its own, in the menu with the app's name (see HNClient::onSettings)
    add("about", "About Levels Pro…", "", 0, None, [this]{ later([this]{ openAbout(""); }); });
    add("settings", "Settings…", "⌃,", KEY_COMMA, Cmd, [this]{ openSettings(SettingsView::Pane::Audio); });
    add("project-settings", "Project Settings…", "⌥P", KEY_P, AltKey, [this]{ openProjectSettings(ProjectSettingsView::Pane::General); });
    add("audio-settings", "Audio Settings…", "", 0, None, [this]{ openSettings(SettingsView::Pane::Audio); });
    add("recording-settings", "Recording Settings…", "", 0, None, [this]{ openSettings(SettingsView::Pane::Recording); });
    add("metronome-settings", "Metronome Settings…", "", 0, None, [this]{ openProjectSettings(ProjectSettingsView::Pane::Metronome); });
    add("midi-settings", "MIDI Settings…", "", 0, None, [this]{ openSettings(SettingsView::Pane::Midi); });
    add("automation-settings", "Automation Settings…", "", 0, None, [this]{ openSettings(SettingsView::Pane::Automation); });

    add("cycle", "Cycle", "C", KEY_C, None, [this]{
        auto &p { session.project };
        const auto &s { p.state() };

        // The first time there's no range yet: bars 1 to 5
        if (s.cycleEnd <= s.cycleStart)
            p.setCycle(true, 0, p.barFrame(4));
        else
            p.setCycle(!s.cycle, s.cycleStart, s.cycleEnd);
    });

    /* Plug-ins: the ones with a slot act on the insert last clicked (Session::pluginTarget) */
    const auto hasPlugin { [this]{ return session.project.plugin(session.pluginTarget.trackId, session.pluginTarget.slotId) != nullptr; } };
    add("plugin-add", "Add Audio FX…", "", 0, None, [this]{ pickPlugin(session.pluginTarget.trackId); });
    add("plugin-open", "Open", "", 0, None, [this]{ openPluginWindow(session.pluginTarget.trackId, session.pluginTarget.slotId); }, hasPlugin);
    add("plugin-bypass", "Bypass", "", 0, None, [this]{
        if (const PluginSlot *slot { session.project.plugin(session.pluginTarget.trackId, session.pluginTarget.slotId) })
            session.project.setPluginBypass(session.pluginTarget.trackId, session.pluginTarget.slotId, !slot->bypass);
    }, hasPlugin);
    add("plugin-replace", "Replace…", "", 0, None, [this]{ pickPlugin(session.pluginTarget.trackId, session.pluginTarget.slotId); }, hasPlugin);
    add("plugin-remove", "Remove Plug-in", "", 0, None, [this]{ session.project.removePlugin(session.pluginTarget.trackId, session.pluginTarget.slotId); }, hasPlugin);
    add("track-plugin", "Add Audio FX to Track…", "", 0, None, [this]{
        setMixerShown(true);
        pickPlugin(session.project.selectedTrackId());
    }, hasTrack);
    add("show-plugins", "Show or Hide Plug-in Windows", "V", KEY_V, None, [this]{ togglePluginWindows(); });

    add("toggle-library", "Show Library", "Y", KEY_Y, None, [this]{ setPanels(!m_libraryShown, m_inspectorShown, m_quickHelpShown, m_toolbarShown); });
    add("toggle-inspector", "Show Inspector", "I", KEY_I, None, [this]{ setPanels(m_libraryShown, !m_inspectorShown, m_quickHelpShown, m_toolbarShown); });
    add("toggle-quick-help", "Show Quick Help", "?", KEY_SLASH, ShiftKey, [this]{ setPanels(m_libraryShown, m_inspectorShown, !m_quickHelpShown, m_toolbarShown); });
    add("toggle-toolbar", "Show Toolbar", "⌃⌥T", KEY_T, Cmd | AltKey, [this]{ setPanels(m_libraryShown, m_inspectorShown, m_quickHelpShown, !m_toolbarShown); });

    /* The groove track (Logic's): any track's timing, followed by the tracks that match it */
    add("groove-track", "Groove Track", "", 0, None, [&p]{
        if (const Track *t { p.selectedTrack() })
            p.setGrooveTrack(t->groove ? 0 : t->id);
    }, [&p]{ const Track *t { p.selectedTrack() }; return t && !t->aux(); });
    setChecked("groove-track", [&p]{ const Track *t { p.selectedTrack() }; return t && t->groove; });
    add("match-groove", "Match Groove Track", "", 0, None, [&p]{
        if (const Track *t { p.selectedTrack() })
            p.setMatchGroove(t->id, !t->matchGroove);
    }, [&p]{
        const Track *t { p.selectedTrack() };
        return t && !t->aux() && !t->groove && std::any_of(p.tracks().begin(), p.tracks().end(), [](const Track &x){ return x.groove; });
    });
    setChecked("match-groove", [&p]{ const Track *t { p.selectedTrack() }; return t && t->matchGroove; });

    /* Flex (Logic's Flex Time and Flex Pitch) */
    add("toggle-flex", "Show Flex Pitch/Time", "⌃F", KEY_F, Cmd, [&p]{ p.setFlexView(!p.flexView()); });

    // The selected audio regions (those of the selected track if none is)
    const auto audioRegions { [&p]{
        std::vector<uint64_t> ids;

        for (const uint64_t id : p.selectedRegionIds())
            if (const Region *r { p.findRegion(id) }; r && r->source && !r->takeFolder())
                ids.push_back(id);

        return ids;
    } };

    const auto hasAudio { [audioRegions]{ return !audioRegions().empty(); } };
    add("slice-transients", "Slice at Transient Markers", "", 0, None, [&p, audioRegions]{ p.sliceAtTransients(audioRegions()); }, hasAudio);
    // Smart Tempo (Logic's region shortcut menu › Tempo)
    add("apply-region-tempo", "Apply Region Tempo to Project Tempo", "", 0, None, [this, &p, audioRegions]{
        const auto ids { audioRegions() };

        if (!ids.empty() && !p.applyRegionTempo(ids.front()))
            alert("The region has no tempo.", "Smart Tempo didn’t find a steady beat in its audio. Set its Tempo in the Region inspector.");
    }, [audioRegions]{ return audioRegions().size() == 1; });
    add("apply-project-tempo", "Apply Project Tempo to Region", "", 0, None, [&p, audioRegions]{ p.applyProjectTempoToRegions(audioRegions()); }, hasAudio);
    add("smart-tempo-editor", "Show Smart Tempo Editor", "", 0, None, [this]{
        setEditorShown(true);
        m_pianoRoll.setTab(PianoRoll::Tab::SmartTempo);
    }, hasAudio);
    add("flex-delete-all", "Delete All Flex Markers", "", 0, None, [&p, audioRegions]{
        for (const uint64_t id : audioRegions())
            p.deleteFlexMarkers(id, false);
    }, hasAudio);
    add("flex-delete-manual", "Delete Manually Created Flex Markers", "", 0, None, [&p, audioRegions]{
        for (const uint64_t id : audioRegions())
            p.deleteFlexMarkers(id, true);
    }, hasAudio);
    add("flex-midi", "Create MIDI Track from Flex Pitch Data", "", 0, None, [this, &p]{
        const Track *t { p.selectedTrack() };

        if (t && !p.createMidiFromFlexPitch(t->id))
            alert("No notes were found on “" + t->name + "”.", "Flex Pitch finds the notes of monophonic audio: a voice, or an instrument playing one note at a time.");
    }, [&p]{ const Track *t { p.selectedTrack() }; return t && t->kind == Track::Kind::Audio && !t->regions.empty(); });

    // Flex Pitch: the selected regions' notes (all of them if none is selected) put on the nearest
    // semitone, or back to how they were sung
    const auto editNotes { [&p, audioRegions](const char *name, auto edit) {
        bool pushed { false };

        for (const uint64_t id : audioRegions())
        {
            const Region *r { p.findRegion(id) };
            std::vector<FlexNote> notes { p.pitchNotes(*r, true) };
            const bool any { std::any_of(notes.begin(), notes.end(), [](const FlexNote &n){ return n.selected; }) };

            for (FlexNote &n : notes)
                if (!any || n.selected)
                    edit(n);

            if (notes == p.pitchNotes(*r))
                continue;

            if (!pushed)
                p.pushUndo(name);

            pushed = true;
            p.setPitchNotes(id, std::move(notes), false);
        }
    } };

    add("flex-quantize-pitch", "Quantize Pitch", "", 0, None, [editNotes]{
        editNotes("Quantize Pitch", [](FlexNote &n){ n.pitch = std::round(n.pitch + n.fine / 100.f); n.fine = 0.f; });
    }, hasAudio);
    add("flex-reset-pitch", "Set to Original Pitch", "", 0, None, [editNotes]{
        editNotes("Set to Original Pitch", [](FlexNote &n){ const bool sel { n.selected }; n = { n.start, n.end, n.detected, n.detected }; n.selected = sel; });
    }, hasAudio);

    // Varispeed (Logic's control bar): the whole project faster or slower
    add("toggle-varispeed", "Varispeed", "", 0, None, [&p]{ Varispeed v { p.varispeed() }; v.on = !v.on; p.setVarispeed(v); });
    setChecked("toggle-varispeed", [&p]{ return p.varispeed().on; });

    /* Mix: automation (like Logic's) */
    add("toggle-automation", "Show Automation", "A", KEY_A, None, [&p]{ p.setAutoView(!p.autoView()); });

    // Mixer groups (Logic's): all of them on or off, and the Group Clutch (a channel changed alone)
    add("groups-active", "Groups Active", "⇧G", KEY_G, ShiftKey, [&p]{ p.setGroupsActive(!p.groupsActive()); });
    setChecked("groups-active", [&p]{ return p.groupsActive(); });
    add("group-clutch", "Group Clutch", "G", KEY_G, None, [&p]{ p.groupClutch = !p.groupClutch; });
    setChecked("group-clutch", [&p]{ return p.groupClutch; });
    add("auto-next", "Show Next Parameter with Automation", "⌃Y", KEY_Y, Cmd, [&p]{
        // On the selected track's lane, the next parameter that has automation
        const Track *t { p.selectedTrack() };

        if (!t)
            return;

        std::vector<AutoTarget> used;

        for (const AutoTarget &target : p.autoTargets(*t))
            if (t->automates(target))
                used.push_back(target);

        if (used.empty())
            return;

        const auto it { std::find(used.begin(), used.end(), t->autoShown) };
        const AutoTarget next { it == used.end() || it + 1 == used.end() ? used.front() : *(it + 1) };

        if (!p.autoView())
            p.setAutoView(true);

        p.showAutomation(t->id, next);
    }, [&p]{
        const Track *t { p.selectedTrack() };
        return t && std::any_of(t->automation.begin(), t->automation.end(), [](const AutoLane &l){ return !l.points.empty(); });
    });
    add("auto-display-off", "Automation Display Off", "⌃⇧Y", KEY_Y, Cmd | ShiftKey, [&p]{
        // The selected track's lane shows no automation (or its parameter again)
        const Track *t { p.selectedTrack() };

        if (!t)
            return;

        if (!p.autoView())
        {
            p.setAutoView(true);
            p.setAutoDisplayOff(t->id, false);
            return;
        }

        p.setAutoDisplayOff(t->id, !t->autoDisplayOff);
    }, hasTrack);
    setChecked("auto-display-off", [&p]{ const Track *t { p.selectedTrack() }; return p.autoView() && t && t->autoDisplayOff; });
    add("auto-lanes-toggle", "Toggle Automation Lanes", "", 0, None, [&p]{
        if (const Track *t { p.selectedTrack() })
        {
            p.setAutoView(true);
            p.setAutoSubLanesOpen(t->id, !t->autoSubLanesOpen);
        }
    }, hasTrack);
    add("auto-lanes-used", "Show Automation Lanes with Data", "", 0, None, [&p]{
        if (const Track *t { p.selectedTrack() })
        {
            p.setAutoView(true);
            p.showUsedAutoLanes(t->id);
        }
    }, [&p]{
        const Track *t { p.selectedTrack() };
        return t && std::any_of(t->automation.begin(), t->automation.end(), [](const AutoLane &l){ return !l.points.empty(); });
    });
    add("auto-autoselect", "Autoselect Automation Parameter in Read Mode", "", 0, None, [this]{
        session.settings.autoselectParameter = !session.settings.autoselectParameter;
        session.settings.save();
    });
    setChecked("auto-autoselect", [this]{ return session.settings.autoselectParameter; });
    add("auto-delete-visible", "Delete Visible Automation on Selected Track", "⌃⌥⌫", KEY_BACKSPACE, Cmd | AltKey, [&p]{
        const Track *t { p.selectedTrack() };

        if (!t)
            return;

        // What its lanes show: its lane and its sub-lanes
        std::vector<AutoTarget> shown { t->autoShown };

        if (t->autoSubLanesOpen)
            shown.insert(shown.end(), t->autoSubLanes.begin(), t->autoSubLanes.end());

        const uint64_t id { t->id };
        bool any { false };

        for (const AutoTarget &target : shown)
            any |= t->automates(target);

        if (!any)
            return;

        p.pushUndo();

        for (const AutoTarget &target : shown)
            if (AutoLane *l { p.track(id) ? p.track(id)->lane(target) : nullptr })
                l->points.clear();

        p.commitAutomation(false);
    }, [&p]{ return p.autoView() && p.selectedTrack(); });
    add("auto-delete-all", "Delete All Automation on Selected Track", "⌃⌥⇧⌫", KEY_BACKSPACE, Cmd | AltKey | ShiftKey, [&p]{
        if (const Track *t { p.selectedTrack() })
            p.clearAutomation(t->id, {}, true);
    }, [&p]{
        const Track *t { p.selectedTrack() };
        return t && std::any_of(t->automation.begin(), t->automation.end(), [](const AutoLane &l){ return !l.points.empty(); });
    });

    for (const AutoMode mode : { AutoMode::Off, AutoMode::Read, AutoMode::Touch, AutoMode::Latch, AutoMode::Write })
    {
        std::string name { AutoModeName(mode) };
        std::string lower { name };
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char ch){ return char(std::tolower(ch)); });

        // The selected track's mode
        add("auto-mode-" + lower, name, "", 0, None, [&p, mode]{
            if (const Track *t { p.selectedTrack() })
                p.setAutoMode(t->id, mode);
        }, hasTrack);
        setChecked("auto-mode-" + lower, [&p, mode]{ const Track *t { p.selectedTrack() }; return t && t->autoMode == mode; }, true);

        // Every track's (Logic's Set All Tracks to…, without Write)
        if (mode != AutoMode::Write)
            add("auto-all-" + lower, name, "", 0, None, [&p, mode]{ p.setAllAutoModes(mode); });
    }

    /* View */
    add("toggle-mixer", "Show Mixer", "X", KEY_X, None, [this]{ setMixerShown(!m_mixer.visible()); });
    add("open-mixer", "Mixer", "⌃2", KEY_2, Cmd, [this]{ openMixerWindow(); });
    add("toggle-tuner", "Tuner", "", 0, None, [this]{ toggleTuner(); });
    setChecked("toggle-tuner", [this]{ return session.tunerShown(); });
    add("toggle-note-pad", "Show Note Pad", "⌃⌥P", KEY_P, Cmd | AltKey, [this]{ setNotePadShown(!m_notePadShown); });

    // Catch: of the area the keyboard's commands go to (the Tracks area, or the Piano Roll)
    const auto editorFocused { [this]{ return session.focus == Session::Focus::PianoRoll && m_pianoRoll.visible(); } };
    add("catch", "Catch Playhead Position", "`", KEY_GRAVE, None, [this, editorFocused]{
        const bool editor { editorFocused() };
        session.setCatch(editor, !(editor ? session.catchEditor : session.catchTracks));
    });
    setChecked("catch", [this, editorFocused]{ return editorFocused() ? session.catchEditor : session.catchTracks; });
    add("link", "Link", "", 0, None, [this]{ m_pianoRoll.setLink(!m_pianoRoll.link()); });
    setChecked("link", [this]{ return m_pianoRoll.link(); });

    /* Screensets: 1 … 9 recall them (a new number makes one, as the window is) */
    for (int n = 1; n <= 9; n++)
    {
        add("screenset-" + std::to_string(n), std::to_string(n), std::to_string(n), UInt32(KEY_1 + n - 1), None, [this, n]{ recallScreenset(n); });
        setChecked("screenset-" + std::to_string(n), [&p, n]{ return p.screenset() == n; }, true);
    }

    const auto currentSet { [&p]() -> Screenset* {
        const auto it { p.screensets().find(p.screenset()) };
        return it == p.screensets().end() ? nullptr : &it->second;
    } };

    add("screenset-lock", "Lock", "", 0, None, [this, currentSet]{
        storeScreenset();

        if (Screenset *set { currentSet() })
            set->locked = !set->locked;
    });
    setChecked("screenset-lock", [currentSet]{ const Screenset *set { currentSet() }; return set && set->locked; });
    add("screenset-revert", "Revert to Saved", "", 0, None, [this, &p]{
        const auto it { p.savedScreensets().find(p.screenset()) };

        if (it == p.savedScreensets().end())
            return;

        p.screensets()[p.screenset()] = it->second;
        applyScreenset(it->second);
    }, [&p]{
        const auto saved { p.savedScreensets().find(p.screenset()) };
        const auto now { p.screensets().find(p.screenset()) };
        return saved != p.savedScreensets().end() && (now == p.screensets().end() || !(now->second == saved->second));
    });
    add("screenset-duplicate", "Duplicate…", "", 0, None, [this, &p]{
        storeScreenset();
        int free { 1 };

        while (free <= 99 && p.screensets().contains(free))
            free++;

        if (free > 99)
            return;

        const auto it { p.screensets().find(p.screenset()) };
        const std::string name { it != p.screensets().end() ? it->second.name : ScreensetName(p.screenset()) };
        askName("Duplicate Screenset as " + std::to_string(free), name + " copy", [this, &p, free](const std::string &chosen){
            storeScreenset();
            Screenset set { currentLayout() };
            set.name = chosen.empty() ? ScreensetName(free) : chosen;
            p.screensets()[free] = set;
            p.setScreenset(free);
            updateMenuBar();
        });
    });
    add("screenset-rename", "Rename…", "", 0, None, [this, &p, currentSet]{
        storeScreenset();
        const Screenset *set { currentSet() };
        askName("Rename Screenset " + std::to_string(p.screenset()), set ? set->name : ScreensetName(p.screenset()), [this, &p](const std::string &chosen){
            storeScreenset();

            if (auto it { p.screensets().find(p.screenset()) }; it != p.screensets().end())
                it->second.name = chosen.empty() ? ScreensetName(p.screenset()) : chosen;

            updateMenuBar();
        });
    });
    add("screenset-delete", "Delete", "", 0, None, [this, &p]{
        // The screenset shown goes; the closest one left is shown instead
        p.screensets().erase(p.screenset());
        int next { 0 };

        for (const auto &[n, set] : p.screensets())
            if (!next || std::abs(n - p.screenset()) < std::abs(next - p.screenset()))
                next = n;

        if (next)
        {
            p.setScreenset(next);
            applyScreenset(p.screensets()[next]);
        }

        updateMenuBar();
    }, [&p]{ return p.screensets().size() > 1; });
    add("zoom-in", "Zoom In", "⌃→", KEY_RIGHT, Cmd, [this]{ nudgeZoom(1.25); });
    add("zoom-out", "Zoom Out", "⌃←", KEY_LEFT, Cmd, [this]{ nudgeZoom(0.8); });
    add("snap", "Snap to Grid", "⌃G", KEY_G, Cmd, [this]{
        session.snap = !session.snap;
        session.onViewChanged.notify();
    });
}

bool MainWindow::command(const std::string &id)
{
    const auto it { m_commands.find(id) };

    if (it == m_commands.end() || (it->second.enabled && !it->second.enabled()))
        return false;

    session.onEndEditing.notify();
    it->second.run();
    updateMenuBar();
    return true;
}

void MainWindow::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    MToplevel::pointerButtonEvent(e);
}

void MainWindow::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    MToplevel::keyboardKeyEvent(e);

    // Typing in a text field (a track's name, a search): the keys are its own, no command runs
    const bool typingText { dynamic_cast<AKCoreTextEditor*>(scene().keyboardFocus()) != nullptr };

    if (typingText)
    {
        // Releases still reach Musical Typing, so a note it was holding stops
        if (m_typing && !e.isPressed)
            m_typing->key(e.code, false);

        return;
    }

    appKey(e);
}

void MainWindow::appKey(const CZKeyboardKeyEvent &e)
{
    // While Musical Typing is shown, the keys it plays are its own (as in Logic): no shortcut runs
    if (m_typing && m_typing->key(e.code, e.isPressed))
        return;

    shortcut(e);
}

void MainWindow::shortcut(const CZKeyboardKeyEvent &e)
{
    if (!e.isPressed)
        return;

    UInt32 code { e.code };

    if (code == KEY_DELETE)
        code = KEY_BACKSPACE;
    else if (code == KEY_KPENTER)
        code = KEY_ENTER;

    const bool ctrl { Canvas::Ctrl() }, shift { Canvas::Shift() }, alt { Canvas::Alt() };

    // The Tool menu is open: its keys choose a tool (if the keyboard stayed with the window)
    if (m_menu.mapped() && m_menu.onKey && m_menu.onKey(code, shift))
    {
        m_menu.setMapped(false);
        return;
    }

    // Quick Help is ? wherever the keyboard has it
    if (e.utf8 == "?" && !ctrl && !alt)
    {
        command("toggle-quick-help");
        return;
    }

    for (const auto &id : m_commandOrder)
    {
        const auto &c { m_commands[id] };

        if (c.key != 0 && c.key == code && c.ctrl == ctrl && c.shift == shift && c.alt == alt)
        {
            command(id);
            return;
        }
    }
}

void MainWindow::addTrack()
{
    session.project.addTrack();
}

void MainWindow::record()
{
    if (session.record())
        return;

    alert("There's no track to record on",
          "Select an audio or software instrument track to record on, or turn on the Record Enable button (R) of the tracks to record. "
          "An audio track records its input, chosen at the top of its channel strip; an instrument track, what's played on a MIDI keyboard.");
}

void MainWindow::openSettings(SettingsView::Pane pane)
{
    if (!m_settings)
    {
        m_settings = std::make_unique<SettingsWindow>(session);
        m_settings->setParentToplevel(this);
    }

    m_settings->open(pane);
}

void MainWindow::openAbout(const std::string &activationToken)
{
    if (!m_about)
    {
        m_about = std::make_unique<MAboutWindow>(MAboutWindow::Info {
            .name = "Levels Pro",
            .version = APP_VERSION,
            .description = "A digital audio workstation: record, edit and mix audio and software instruments, with plug-ins, automation and everything a song needs.",
            .details = {
                { "Developer", "Eduardo Hopperdietzel" },
                { "Contact", "ehopperdietzel@gmail.com", "mailto:ehopperdietzel@gmail.com" },
                { "Source Code", "github.com/CuarzoSoftware/Levels-Pro", "https://github.com/CuarzoSoftware/Levels-Pro" },
                { "Report a Bug", "Issues on GitHub", "https://github.com/CuarzoSoftware/Levels-Pro/issues" },
                { "License", "GNU LGPL 2.1", "https://github.com/CuarzoSoftware/Levels-Pro/blob/master/LICENSE" },
                { "Part of", "Cuarzo Desktop", "https://github.com/CuarzoSoftware/Cuarzo" } },
            .copyright = "Copyright © 2020–2026 Eduardo Hopperdietzel",
            .icon = "org.cuarzo.LevelsPro" });
    }

    m_about->open(activationToken);
}

void MainWindow::openProjectSettings(ProjectSettingsView::Pane pane)
{
    if (!m_projectSettings)
    {
        m_projectSettings = std::make_unique<ProjectSettingsWindow>(session);
        m_projectSettings->setParentToplevel(this);
    }

    m_projectSettings->open(pane);
}

void MainWindow::toggleTuner()
{
    if (m_tuner && m_tuner->mapped())
    {
        m_tuner->setMapped(false); // Lets the input go (see TunerWindow)
        return;
    }

    if (!m_tuner)
    {
        m_tuner = std::make_unique<TunerWindow>(session);
        m_tuner->setParentToplevel(this);
    }

    m_tuner->open();
}

void MainWindow::openNewTrackDialog()
{
    if (!m_newTrack)
    {
        m_newTrack = std::make_unique<NewTrackDialog>();
        m_newTrack->setParentToplevel(this);
    }

    m_newTrack->open(m_plugins, [this](const NewTrackChoice &choice){
        later([this, choice]{ createTracks(choice); });
    });
}

void MainWindow::makeDrummer(uint64_t trackId, const std::string &drummerId)
{
    // AudioBox Drums' multi-output version: a channel for each mic, as Logic's Drum Kit Designer
    const PluginInfo *kit { nullptr };

    for (const PluginInfo &info : m_plugins)
        if (info.id == "org.cuarzo.audiobox.drums.multi")
            kit = &info;

    std::string error;
    const uint64_t id { session.project.makeDrummerTrack(trackId, kit, drummerId, error) };

    if (!error.empty())
        alert("AudioBox Drums couldn’t be loaded.", error + " The built-in drum kit plays instead.");

    if (id)
        session.project.selectTrack(id);
}

void MainWindow::createTracks(const NewTrackChoice &choice)
{
    auto &p { session.project };

    for (int i = 0; i < choice.count; i++)
    {
        if (!choice.instrument)
        {
            const uint64_t id { p.addTrack().id };
            p.setTrackStereo(id, choice.stereo);
            continue;
        }

        const uint64_t id { p.addTrack({}, Track::Kind::Instrument, choice.patch.empty() ? "Electric Piano" : choice.patch).id };

        if (choice.clap)
        {
            std::string error;

            if (!p.setClapInstrument(id, *choice.clap, error))
            {
                alert("“" + choice.clap->name + "” couldn’t be loaded.", error);
                break;
            }
        }
    }

    if (choice.instrument && choice.openLibrary)
        setPanels(true, m_inspectorShown, m_quickHelpShown, m_toolbarShown);
}

void MainWindow::toggleMusicalTyping()
{
    if (!m_typing)
    {
        m_typing = std::make_unique<MusicalTyping>(session);
        m_typing->setParentToplevel(this);
        m_typing->onOtherKey = [this](const CZKeyboardKeyEvent &e){ shortcut(e); };
    }

    if (m_typing->mapped())
        m_typing->setMapped(false); // It lets go of what it plays
    else
        m_typing->setMapped(true);

    updateMenuBar();
}

void MainWindow::showInstrumentMenu(const CZInputEvent *event)
{
    auto &p { session.project };
    const uint64_t trackId { session.instrumentTarget.trackId };
    const Track *t { p.track(trackId) };

    if (!t || !t->instrumentTrack())
        return;

    const InstrumentSlot &slot { t->instrument };
    std::vector<MenuItem> items;
    items.push_back({ "Open", [this, trackId]{ openInstrumentWindow(trackId); }, slot.instance != nullptr });
    items.push_back({});

    // Levels Pro's own sounds, by category (as the Library lists them), then the CLAP instruments
    std::string category;

    for (const Patch &patch : BuiltinPatches())
    {
        if (patch.category != category)
        {
            category = patch.category;
            items.push_back({ category, {}, false });
        }

        items.push_back({ "    " + patch.name, [this, trackId, &patch]{ session.project.setPatch(trackId, patch); }, true,
                          slot.type != Instrument::Type::Clap && slot.patch == patch.name });
    }

    bool clapHeader { false };

    for (const PluginInfo &info : m_plugins)
    {
        if (!info.instrument())
            continue;

        if (!clapHeader)
        {
            items.push_back({});
            items.push_back({ "CLAP Instruments", {}, false });
            clapHeader = true;
        }

        items.push_back({ "    " + info.name, [this, trackId, info]{
            std::string error;

            if (!session.project.setClapInstrument(trackId, info, error))
                alert("“" + info.name + "” couldn’t be loaded.", error);
            else
                openInstrumentWindow(trackId);
        }, true, slot.type == Instrument::Type::Clap && slot.clapId == info.id });
    }

    items.push_back({});
    items.push_back({ "No Instrument", [this, trackId]{ session.project.removeInstrument(trackId); }, slot.instance != nullptr });
    showItems(items, event);
}

void MainWindow::openInstrumentWindow(uint64_t trackId)
{
    const Track *t { session.project.track(trackId) };

    if (!t || !t->instrumentTrack())
        return;

    if (!t->instrument.instance)
    {
        if (t->instrument.type == Instrument::Type::Clap && !t->instrument.clapId.empty())
            alert("“" + t->instrument.name + "” is missing.", "The instrument couldn’t be loaded from " + t->instrument.path + ". Its settings are kept in the project.");

        return;
    }

    auto &window { m_instrumentWindows[trackId] };

    if (!window)
    {
        window = std::make_unique<PluginWindow>(session, trackId, 0);
        window->onOtherKey = [this](const CZKeyboardKeyEvent &e){ appKey(e); };
        window->setParentToplevel(this);
    }

    window->setMapped(true);
}

void MainWindow::nudgeZoom(double factor)
{
    // Around the playhead if it's in view, the middle of the workspace otherwise
    const double width { double(m_tracks.workspaceRect().width()) };
    double anchor { session.frameToX(session.playhead()) };

    if (anchor < 0.0 || anchor > width)
        anchor = width * 0.5;

    session.setZoom(session.pxPerSecond * factor, anchor);
}

/* -------------------------------------------- Menus -------------------------------------------- */

void MainWindow::buildMenuBar()
{
    m_heaven = HNClient::GetOrMake();

    if (!m_heaven)
        return;

    m_heaven->setName("Levels Pro");
    m_topbar = HNTopbar::Make();

    if (!m_topbar)
    {
        m_heaven.reset();
        return;
    }

    const std::vector<std::pair<std::string, std::vector<std::string>>> menus {
        { "File", { "new", "open", "recent", "-", "save", "save-as", "-", "import", "import-midi", "bounce", "-", "project-settings", "-", "close" } },
        { "Edit", { "undo", "redo", "undo-history", "delete-undo-history", "-", "cut", "copy", "paste", "delete", "select-all", "-", "split", "join", "repeat", "loop", "mute-regions", "-", "tool-menu", "-",
                    "quantize", "transpose-up", "transpose-down", "octave-up", "octave-down", "-",
                    "toggle-flex", ">Flex:slice-transients,flex-delete-all,flex-delete-manual,-,flex-quantize-pitch,flex-reset-pitch,-,flex-midi",
                    ">Tempo:apply-region-tempo,apply-project-tempo,smart-tempo-editor" } },
        { "Track", { "new-track", "new-audio-track", "new-instrument-track", "new-drummer-track", "duplicate-track", "duplicate-track-content", "-", "rename-track", "track-color", "track-icon", "delete-track", "-",
                     "create-stack", "create-folder-stack", "create-summing-stack", "flatten-stack", "toggle-stack", "-", "mute", "solo", "-",
                     "groove-track", "match-groove", "-",
                     ">Global Tracks:global-tracks,global-arrangement,global-marker,global-signature,global-tempo", "add-section", "-",
                     "track-plugin", "-", "track-up", "track-down" } },
        { "Navigate", { "play", "return", "rewind", "forward", "-", "create-marker", "previous-marker", "next-marker", "-",
                        "cycle", "cycle-regions", "-", "toggle-varispeed" } },
        { "Record", { "record", "-", "metronome", "count-in", ">Count-in Length:count-in-1,count-in-2,count-in-3,count-in-4", "metronome-settings", "-",
                      ">Overlapping MIDI Recordings:midi-overlap-merge,midi-overlap-tracks,midi-overlap-tracks-mute,midi-overlap-replace", "-",
                      "record-enable", "input-monitoring", "-", "recording-settings", "audio-settings", "midi-settings" } },
        { "Mix", { "toggle-automation", "auto-next", "-", ">Automation Mode:auto-mode-off,auto-mode-read,auto-mode-touch,auto-mode-latch,auto-mode-write",
                   ">Set All Tracks to:auto-all-off,auto-all-read,auto-all-touch,auto-all-latch", "-", "auto-display-off", "auto-lanes-toggle", "auto-lanes-used",
                   "auto-autoselect", "-", "auto-delete-visible", "auto-delete-all", "-", "automation-settings", "-", "groups-active", "group-clutch" } },
        { "View", { "toggle-library", "toggle-inspector", "toggle-quick-help", "toggle-toolbar", "toggle-note-pad", "-", "toggle-mixer", "toggle-editor", "toggle-automation", "show-plugins", "musical-typing", "-",
                    "zoom-in", "zoom-out", "-", "snap", "catch", "link" } },
        { "Window", { "open-mixer", "toggle-tuner" } },
        { "1", { "screenset-1", "screenset-2", "screenset-3", "screenset-4", "screenset-5", "screenset-6", "screenset-7", "screenset-8", "screenset-9", "-",
                 "screenset-duplicate", "screenset-rename", "screenset-delete", "-", "screenset-lock", "screenset-revert" } } };

    // A command as an item: a toggle if it has a check, an action otherwise
    const auto addItem { [this](const std::string &id, HNMenu *menu) {
        const auto &c { m_commands[id] };

        if (c.checked)
        {
            auto toggle { HNToggle::Make(c.title, "", c.shortcut, c.checked(), true, menu) };

            if (!toggle)
                return;

            if (c.radio)
                toggle->setStyle(HNToggle::Style::Radio);

            toggle->onClicked.subscribe(this, [this, id](HNObject*){ command(id); });
            m_menuToggles.emplace_back(id, toggle);
            return;
        }

        auto action { HNAction::Make(c.title, "", c.shortcut, true, menu) };

        if (!action)
            return;

        action->onClicked.subscribe(this, [this, id](HNObject*){ command(id); });
        m_menuActions.emplace_back(id, action);
    } };

    for (const auto &[title, ids] : menus)
    {
        auto menu { HNMenu::Make(title, "", true, m_topbar.get()) };

        if (!menu)
            continue;

        // The Screenset menu: its title is the number of the screenset shown (Logic's)
        if (title == "1")
            m_screensetMenu = menu;

        m_menuObjects.emplace_back(menu);

        for (const auto &id : ids)
        {
            if (id == "-")
            {
                m_menuObjects.emplace_back(HNDivider::Make("", menu.get()));
                continue;
            }

            // A submenu: ">Title:id,id…"
            if (id[0] == '>')
            {
                const size_t colon { id.find(':') };
                auto sub { HNMenu::Make(id.substr(1, colon - 1), "", true, menu.get()) };

                if (!sub)
                    continue;

                m_menuObjects.emplace_back(sub);
                std::string rest { id.substr(colon + 1) };

                for (size_t start = 0; start <= rest.size(); )
                {
                    const size_t comma { std::min(rest.find(',', start), rest.size()) };

                    if (rest.substr(start, comma - start) == "-")
                        m_menuObjects.emplace_back(HNDivider::Make("", sub.get()));
                    else
                        addItem(rest.substr(start, comma - start), sub.get());

                    start = comma + 1;
                }

                continue;
            }

            if (id == "recent")
            {
                // Filled each time it opens: the list may have changed in another instance
                m_recentMenu = HNMenu::Make("Open Recent", "", true, menu.get());

                if (m_recentMenu)
                {
                    m_recentMenu->onAboutToShow.subscribe(this, [this](HNMenu*){ fillRecentMenu(); });
                    fillRecentMenu();
                }
                continue;
            }

            addItem(id, menu.get());
        }
    }

    auto app { MApp::Get() };
    m_heaven->setPrivateHandle(app->privateHandle());
    app->onPrivateHandleChanged.subscribe(this, [this]{
        m_heaven->setPrivateHandle(MApp::Get()->privateHandle());
        m_heaven->commit();
    });
    m_heaven->onQuit.subscribe(this, [this]{ close(); });
    m_heaven->onAbout.subscribe(this, [this]{ later([this, token { m_heaven->activationToken() }]{ openAbout(token); }); });
    m_heaven->onSettings.subscribe(this, [this]{ later([this, token { m_heaven->activationToken() }]{ activate(token); openSettings(SettingsView::Pane::Audio); }); });
    m_heaven->setActiveTopbar(m_topbar.get());
    updateMenuBar();
}

void MainWindow::fillRecentMenu()
{
    if (!m_recentMenu)
        return;

    m_recentItems.clear(); // Destroying them removes them from the menu

    const auto paths { RecentProjects::Get() };

    for (const fs::path &path : paths)
    {
        // The name, and where it is when another listed project has the same name
        std::string title { path.stem().string() };

        if (std::count_if(paths.begin(), paths.end(), [&](const fs::path &p){ return p.stem() == path.stem(); }) > 1)
            title += " — " + path.parent_path().filename().string();

        auto item { HNAction::Make(title, "", "", true, m_recentMenu.get()) };

        if (!item)
            continue;

        item->onClicked.subscribe(this, [this, path](HNObject*){
            later([this, path]{ confirmDiscard([this, path]{ openProject(path); }); });
        });
        m_recentItems.emplace_back(item);
    }

    m_recentItems.emplace_back(HNDivider::Make("", m_recentMenu.get()));

    if (auto clear { HNAction::Make("Clear Menu", "", "", !paths.empty(), m_recentMenu.get()) })
    {
        clear->onClicked.subscribe(this, [this](HNObject*){
            RecentProjects::Clear();
            fillRecentMenu();
            m_heaven->commit();
        });
        m_recentItems.emplace_back(clear);
    }

    m_recentMenu->setEnabled(!paths.empty());
}

void MainWindow::updateMenuBar()
{
    updateToolbar();

    if (!m_heaven)
        return;

    for (const auto &[id, action] : m_menuActions)
    {
        const auto &c { m_commands[id] };
        action->setEnabled(!c.enabled || c.enabled());

        if (id == "toggle-mixer")
            action->setTitle(m_mixer.visible() ? "Hide Mixer" : "Show Mixer");
        else if (id == "toggle-automation")
            action->setTitle(session.project.autoView() ? "Hide Automation" : "Show Automation");
        else if (id == "toggle-flex")
            action->setTitle(session.project.flexView() ? "Hide Flex Pitch/Time" : "Show Flex Pitch/Time");
        else if (id == "toggle-editor")
            action->setTitle(m_pianoRoll.visible() ? "Hide Editor" : "Show Editor");
        else if (id == "musical-typing")
            action->setTitle(m_typing && m_typing->mapped() ? "Hide Musical Typing" : "Show Musical Typing");
        else if (id == "toggle-library")
            action->setTitle(m_libraryShown ? "Hide Library" : "Show Library");
        else if (id == "toggle-inspector")
            action->setTitle(m_inspectorShown ? "Hide Inspector" : "Show Inspector");
        else if (id == "toggle-quick-help")
            action->setTitle(m_quickHelpShown ? "Hide Quick Help" : "Show Quick Help");
        else if (id == "toggle-toolbar")
            action->setTitle(m_toolbarShown ? "Hide Toolbar" : "Show Toolbar");
        else if (id == "toggle-note-pad")
            action->setTitle(m_notePadShown ? "Hide Note Pad" : "Show Note Pad");
        else if (id == "undo")
            action->setTitle(session.project.canUndo() ? "Undo " + session.project.undoName() : "Undo");
        else if (id == "redo")
            action->setTitle(session.project.canRedo() ? "Redo " + session.project.redoName() : "Redo");
    }

    for (const auto &[id, toggle] : m_menuToggles)
    {
        const auto &c { m_commands[id] };
        toggle->setEnabled(!c.enabled || c.enabled());
        toggle->setChecked(c.checked());

        // The screensets: their number and name ("3 Mixing")
        if (id.starts_with("screenset-") && id.size() <= 11)
        {
            const int n { std::stoi(id.substr(10)) };
            const auto &sets { session.project.screensets() };
            const auto it { sets.find(n) };
            toggle->setTitle(it == sets.end() ? std::to_string(n) : std::to_string(n) + "  " + (it->second.locked ? "• " : "") + it->second.name);
        }
    }

    if (m_screensetMenu)
        m_screensetMenu->setTitle(std::to_string(session.project.screenset()));

    m_heaven->commit();
}

std::vector<MenuItem> MainWindow::commandItems(const std::vector<std::string> &ids)
{
    std::vector<MenuItem> items;

    for (const auto &id : ids)
    {
        if (id == "-")
        {
            items.push_back({});
            continue;
        }

        // A submenu: ">Title:id,id…"
        if (id[0] == '>')
        {
            const size_t colon { id.find(':') };
            std::vector<std::string> sub;

            for (size_t start = colon + 1; start <= id.size(); )
            {
                const size_t comma { std::min(id.find(',', start), id.size()) };
                sub.push_back(id.substr(start, comma - start));
                start = comma + 1;
            }

            MenuItem item { id.substr(1, colon - 1), {} };
            item.submenu = commandItems(sub);
            item.enabled = std::any_of(item.submenu.begin(), item.submenu.end(), [](const MenuItem &x){ return x.enabled && !x.title.empty(); });
            items.push_back(std::move(item));
            continue;
        }

        const auto &c { m_commands[id] };
        const std::string title { id == "toggle-automation" && session.project.autoView() ? "Hide Automation" :
                                  id == "toggle-flex" && session.project.flexView() ? "Hide Flex Pitch/Time" : c.title };
        items.push_back({ title, [this, id]{ command(id); }, !c.enabled || c.enabled(), c.checked && c.checked() });
    }

    return items;
}

void MainWindow::showMenu(const std::vector<std::string> &ids, const CZInputEvent *event)
{
    showItems(commandItems(ids), event);
}

/* ------------------------------------------- Window -------------------------------------------- */

void MainWindow::showItems(const std::vector<MenuItem> &items, const CZInputEvent *event)
{
    // What opened it pressed again: the press only closes it. Menus at the pointer always open
    if (!m_menuGuard.open(session.menuBelow))
    {
        session.menuBelow.setEmpty();
        return;
    }

    m_menu.clear();
    m_menu.onKey = std::exchange(m_menuKeys, {});

    // Submenus nested in it (MMenu::addMenu()), as deep as they go
    const std::function<void(MMenu &, const std::vector<MenuItem> &)> fill { [this, &fill](MMenu &menu, const std::vector<MenuItem> &list){
        for (const MenuItem &item : list)
        {
            if (item.title.empty())
            {
                menu.addDivider();
                continue;
            }

            if (!item.submenu.empty())
            {
                fill(menu.addMenu(item.title, item.enabled), item.submenu);
                continue;
            }

            auto run { item.run };
            MMenuAction &action { menu.addAction(item.title, [this, run]{ if (run) later(run); }, item.enabled && item.run) };
            action.setChecked(item.checked);

            if (item.icon)
                action.setIcon(item.icon);

            if (!item.shortcut.empty())
                action.setShortcut(item.shortcut);
        }
    } };

    fill(m_menu, items);

    // Where: a point at the pointer, or the node's rect (it opens below it). In the window's
    // coordinates, set directly: a node moved now isn't laid out until the next frame
    SkIRect rect;

    if (!session.menuBelow.isEmpty())
    {
        rect = session.menuBelow;
        session.menuBelow.setEmpty();
    }
    else
    {
        const SkPoint p { AKApp::Get()->pointer().pos() };
        rect = SkIRect::MakeXYWH(int(p.x()), int(p.y()) - 4, 1, 1); // MMenu opens 4 below its anchor
    }

    // Asked from the Mixer's window (one of its strips): opened there, in its coordinates
    const AKNode *anchor { &m_menuAnchor };

    if (m_mixerWindow && m_mixerWindow->mapped() && AKApp::Get()->pointer().focus() == &m_mixerWindow->scene())
    {
        anchor = &m_mixerWindow->menuAnchor;
        rect.offset(-m_mixerWindow->worldRect().x(), -m_mixerWindow->worldRect().y());
    }
    else
        rect.offset(-worldRect().x(), -worldRect().y());

    // Opened on the next tick: the press that asked for it still has to reach the window, which
    // closes its popups on presses (it would close this one before it's even shown)
    std::shared_ptr<CZInputEvent> grab;

    if (event)
        grab = std::static_pointer_cast<CZInputEvent>(event->copy());

    later([this, grab, rect, anchor]{
        m_menu.popup(*anchor, grab.get());
        m_menu.setAnchorRect(rect);
    });
}

void MainWindow::showTrackColorMenu(const CZInputEvent *event)
{
    if (const auto items { trackColorItems() }; !items.empty())
        showItems(items, event);
}

void MainWindow::showTrackIconMenu(const CZInputEvent *event)
{
    if (const auto items { trackIconItems() }; !items.empty())
        showItems(items, event);
}

std::vector<MenuItem> MainWindow::trackColorItems()
{
    const std::vector<uint64_t> ids { session.project.selectedTrackIds() };
    const Track *t { session.project.selectedTrack() };

    if (ids.empty() || !t)
        return {};

    // The palette's colors, the one of the selected track checked (Logic's Colors)
    std::vector<MenuItem> items;

    for (int k = 0; k < Theme::ColorCount; k++)
    {
        MenuItem item { "Color " + std::to_string(k + 1), [this, ids, k]{ session.project.setTrackLook(ids, k, nullptr); } };
        item.checked = t->color == k;
        item.icon = SwatchImage(Theme::ColorsFull[k]);
        items.push_back(std::move(item));
    }

    return items;
}

std::vector<MenuItem> MainWindow::trackIconItems()
{
    const std::vector<uint64_t> ids { session.project.selectedTrackIds() };
    const Track *t { session.project.selectedTrack() };

    if (ids.empty() || !t)
        return {};

    // The one of its kind (what it had before one was chosen), then every icon, in its color
    const SkColor color { Theme::ColorsFull[t->color % Theme::ColorCount] };
    const TrackIcon::Kind shown { TrackIcon::KindOf(*t, session.project.stackMain(*t)) };
    std::vector<MenuItem> items;

    Track automatic { *t };
    automatic.icon.clear();
    MenuItem byKind { "Automatic", [this, ids]{ const std::string none; session.project.setTrackLook(ids, -1, &none); } };
    byKind.checked = t->icon.empty();
    byKind.icon = TrackIconImage(int(TrackIcon::KindOf(automatic, session.project.stackMain(*t))), color);
    items.push_back(std::move(byKind));
    items.push_back({});

    for (int k = 0; k < int(TrackIcon::Kind::Count); k++)
    {
        const TrackIcon::Kind kind { TrackIcon::Kind(k) };
        MenuItem item { TrackIcon::Title(kind), [this, ids, kind]{ const std::string name { TrackIcon::Name(kind) }; session.project.setTrackLook(ids, -1, &name); } };
        item.checked = !t->icon.empty() && shown == kind;
        item.icon = TrackIconImage(k, color);
        items.push_back(std::move(item));
    }

    return items;
}

std::vector<std::string> MainWindow::contextMenu(bool region)
{
    if (region)
    {
        std::vector<std::string> ids { "open-piano-roll", "-", "cut", "copy", "paste", "delete", "-", "split", "join", "repeat", "loop", "mute-regions", "-", "cycle-regions" };
        Track *t {};

        // Audio: Smart Tempo's
        if (std::ranges::any_of(session.project.selectedRegionIds(), [this](uint64_t id){
                const Region *r { session.project.findRegion(id) };
                return r && r->source && !r->takeFolder(); }))
        {
            ids.push_back("-");
            ids.push_back(">Tempo:apply-region-tempo,apply-project-tempo,smart-tempo-editor");
        }

        // Flexed audio: Logic's Flex items too
        for (const uint64_t id : session.project.selectedRegionIds())
            if (const Region *r { session.project.findRegion(id, &t) }; r && t && Project::Flexed(*t, *r))
            {
                for (const char *x : { "-", "slice-transients", "flex-delete-all", "flex-delete-manual" })
                    ids.push_back(x);

                if (t->flexMode == FlexMode::Pitch)
                    for (const char *x : { "-", "flex-quantize-pitch", "flex-reset-pitch", "flex-midi" })
                        ids.push_back(x);

                break;
            }

        return ids;
    }

    const Track *t { session.project.track(session.workspaceTarget.trackId) };

    if (t && t->instrumentTrack())
        return { "create-midi-region", "-", "paste", "select-all", "-", "new-track" };

    return { "paste", "select-all", "-", "import", "new-track" };
}

std::vector<MenuItem> MainWindow::toolItems(ToolSlot slot)
{
    std::vector<MenuItem> items;
    const Tool current { session.tool(slot) };

    for (int i = 0; i < ToolCount; i++)
    {
        const Tool tool { Tool(i) };
        MenuItem item { Info(tool).name, [this, slot, tool]{ session.setTool(slot, tool); } };
        item.checked = tool == current;
        item.icon = ToolIconImage(tool);
        item.shortcut = Info(tool).key;
        items.push_back(std::move(item));

        // Logic's groups: editing, then the mixing ones, then automation, then the rest
        if (tool == Tool::Join || tool == Tool::Zoom || tool == Tool::Gain || tool == Tool::AutoCurve)
            items.push_back({});
    }

    return items;
}

void MainWindow::showToolKeys(ToolSlot slot)
{
    m_menuKeys = [this, slot](uint32_t code, bool shift){
        const Tool tool { ToolForKey(code, shift) };

        if (tool == Tool::Count)
            return false;

        session.setTool(slot, tool);
        return true;
    };
}

void MainWindow::showToolMenu(ToolSlot slot, const CZInputEvent *event)
{
    showToolKeys(slot);
    showItems(toolItems(slot), event);
}

void MainWindow::showIOMenu(const CZInputEvent *event)
{
    Project &p { session.project };
    const uint64_t id { session.ioTarget.trackId };
    const bool input { session.ioTarget.input };
    const Track *t { p.track(id) };

    if (!t)
        return;

    const Route current { input ? t->input : t->output };
    const bool stereo { t->stereo };
    std::vector<MenuItem> items;

    const auto add { [&](Route route) {
        std::string title { Project::RouteName(route, input, stereo) };
        bool enabled { true };

        if (route.kind == Route::Bus)
        {
            // Which aux plays it, and never an aux's output to the bus it plays (it'd hear itself)
            if (const Track *aux { p.busReceiver(route.index) }; aux && aux->id != id)
                title += " → " + aux->name;

            if (!input && t->aux() && t->input == route)
                enabled = false;
        }

        items.push_back({ title, [this, id, input, route]{
            if (input)
                session.project.setTrackInput(id, route);
            else
                session.project.setTrackOutput(id, route);
        }, enabled, route == current });
    } };

    const auto divider { [&]{ items.push_back({}); } };

    // No Input / No Output, Stereo Out
    add({ Route::None, 0 });

    if (!input)
        add({ Route::Master, 0 });

    // The audio interface's inputs (one, or pairs for stereo) or outputs (pairs)
    const int device { input ? session.engine.deviceInputs() : session.engine.deviceOutputs() };
    const int step { input && !stereo ? 1 : 2 };

    if (device >= step)
        divider();

    for (int i = 0; i + step <= device; i += step)
        add({ Route::Device, i });

    divider();
    const int exclude { !input && t->aux() && t->input.kind == Route::Bus ? t->input.index : -1 }; // An aux never hears itself

    for (MenuItem &item : busItems(current.kind == Route::Bus ? current.index : -1, exclude, [this, id, input](int bus){
        if (input)
            session.project.setTrackInput(id, { Route::Bus, bus });
        else
            session.project.setTrackOutput(id, { Route::Bus, bus });
    }))
        items.push_back(std::move(item));

    showItems(items, event);
}

std::vector<MenuItem> MainWindow::busItems(int current, int exclude, std::function<void(int)> choose)
{
    Project &p { session.project };

    // Those used and a few free ones after them (Logic lists them all)
    int last { -1 };

    for (const auto *list : { &p.tracks(), &p.auxes() })
        for (const Track &c : *list)
        {
            for (const Route &r : { c.input, c.output })
                if (r.kind == Route::Bus)
                    last = std::max(last, r.index);

            for (const Send &s : c.sends)
                last = std::max(last, s.bus);
        }

    std::vector<MenuItem> items;

    for (int b = 0; b < std::min(BusCount, std::max(8, last + 5)); b++)
    {
        std::string title { "Bus " + std::to_string(b + 1) };

        if (const Track *aux { p.busReceiver(b) })
            title += " → " + aux->name;

        items.push_back({ title, [choose, b]{ choose(b); }, b != exclude, b == current });
    }

    return items;
}

void MainWindow::showSendMenu(const CZInputEvent *event)
{
    Project &p { session.project };
    const uint64_t trackId { session.sendTarget.trackId }, sendId { session.sendTarget.sendId };
    const Track *t { p.track(trackId) };

    if (!t)
        return;

    const int exclude { t->aux() && t->input.kind == Route::Bus ? t->input.index : -1 };
    std::vector<MenuItem> items;

    // The empty slot: a new send, to the bus chosen
    if (sendId == 0)
    {
        // The aux it feeds shows at the right of the track in the Inspector right away (like Logic's)
        showItems(busItems(-1, exclude, [this, trackId](int bus){
            if (const uint64_t sendId { session.project.addSend(trackId, bus) })
                session.showSend(trackId, sendId);
        }), event);
        return;
    }

    const Send *s { p.send(trackId, sendId) };

    if (!s)
        return;

    items.push_back({ "No Send", [this, trackId, sendId]{ session.project.removeSend(trackId, sendId); } });
    items.push_back({});

    for (const auto &[mode, title] : { std::pair { SendMode::PreFader, "Pre Fader" }, std::pair { SendMode::PostFader, "Post Fader" },
                                       std::pair { SendMode::PostPan, "Post Pan" } })
        items.push_back({ title, [this, trackId, sendId, mode]{ session.project.setSendMode(trackId, sendId, mode); }, true, s->mode == mode });

    items.push_back({});
    items.push_back({ "Bypass", [this, trackId, sendId, bypass = !s->bypass]{ session.project.setSendBypass(trackId, sendId, bypass); }, true, s->bypass });
    items.push_back({});

    for (MenuItem &item : busItems(s->bus, exclude, [this, trackId, sendId](int bus){
             session.project.setSendBus(trackId, sendId, bus);
             session.showSend(trackId, sendId);
         }))
        items.push_back(std::move(item));

    showItems(items, event);
}

void MainWindow::updateTitle()
{
    std::string title { session.project.name() + " - Tracks" };

    if (session.project.dirty())
        title += " — Edited";

    if (!m_status.empty())
        title += "  (" + m_status + ")";

    m_title.setText(title);
    setTitle(session.project.name() + " - Levels Pro");

    if (m_mixerWindow)
        m_mixerWindow->setWindowTitle(session.project.name() + " - Mixer");
}

void MainWindow::setPanels(bool library, bool inspector, bool quickHelp, bool toolbar)
{
    m_libraryShown = library;
    m_inspectorShown = inspector;
    m_quickHelpShown = quickHelp;
    m_toolbarShown = toolbar;

    m_library.setVisible(library);
    m_libraryLine.setVisible(library);

    // Quick Help lives on top of the Inspector's column: either one shows it
    m_inspector.setSections(quickHelp, inspector);
    m_inspectorLine.setVisible(quickHelp || inspector);

    if (quickHelp)
        m_inspector.setHelp(QuickHelp::UnderPointer());

    m_toolbar.setVisible(toolbar);
    m_controlBar.setPanelsShown(library, inspector, quickHelp, toolbar);
    storeScreenset();
    updateMenuBar();
}

void MainWindow::setNotePadShown(bool shown)
{
    m_notePadShown = shown;
    m_notePad.setVisible(shown);
    m_notePadLine.setVisible(shown);
    m_controlBar.setNotePadShown(shown);
    storeScreenset();
    updateMenuBar();
}

void MainWindow::openMixerWindow()
{
    // Its own window, not above this one (Logic's): it may go on another screen, behind this one
    if (!m_mixerWindow)
    {
        m_mixerWindow = std::make_unique<MixerWindow>(session);
        m_mixerWindow->onOtherKey = [this](const CZKeyboardKeyEvent &e){ appKey(e); };
        updateTitle();
    }

    m_mixerWindow->open();
}

void MainWindow::openUndoHistory()
{
    if (!m_undoHistory)
    {
        m_undoHistory = std::make_unique<UndoHistoryWindow>(session);
        m_undoHistory->setParentToplevel(this);
        m_undoHistory->onOtherKey = [this](const CZKeyboardKeyEvent &e){ appKey(e); };
    }

    m_undoHistory->open();
}

/* ------------------------------------------ Screensets ----------------------------------------- */

Screenset MainWindow::currentLayout() const
{
    Screenset set;
    set.library = m_libraryShown;
    set.inspector = m_inspectorShown;
    set.quickHelp = m_quickHelpShown;
    set.toolbar = m_toolbarShown;
    set.notePad = m_notePadShown;
    set.pane = m_mixer.visible() ? Screenset::Pane::Mixer : m_pianoRoll.visible() ? Screenset::Pane::Editor : Screenset::Pane::None;

    if (set.pane == Screenset::Pane::Mixer)
        set.paneHeight = m_mixer.layout().height().value;
    else if (set.pane == Screenset::Pane::Editor)
        set.paneHeight = m_pianoRoll.layout().height().value;

    set.pxPerSecond = session.pxPerSecond;
    return set;
}

void MainWindow::storeScreenset()
{
    if (m_applyingScreenset)
        return;

    Project &p { session.project };
    auto &sets { p.screensets() };
    const auto it { sets.find(p.screenset()) };

    // A locked one stays as it was saved
    if (it != sets.end() && it->second.locked)
        return;

    Screenset set { currentLayout() };
    set.name = it != sets.end() ? it->second.name : ScreensetName(p.screenset());

    if (it == sets.end())
        sets[p.screenset()] = std::move(set);
    else if (!(it->second == set))
        it->second = std::move(set);
}

void MainWindow::recallScreenset(int number)
{
    Project &p { session.project };

    if (number == p.screenset())
    {
        // A locked one comes back as it was
        if (const auto it { p.screensets().find(number) }; it != p.screensets().end() && it->second.locked)
            applyScreenset(it->second);

        return;
    }

    storeScreenset();
    p.setScreenset(number);

    if (const auto it { p.screensets().find(number) }; it != p.screensets().end())
        applyScreenset(it->second);
    else
        storeScreenset(); // A new one, as the window is

    updateMenuBar();
}

void MainWindow::applyScreenset(const Screenset &set)
{
    m_applyingScreenset = true;
    setPanels(set.library, set.inspector, set.quickHelp, set.toolbar);
    setNotePadShown(set.notePad);
    setMixerShown(set.pane == Screenset::Pane::Mixer);
    setEditorShown(set.pane == Screenset::Pane::Editor);

    if (set.paneHeight > 0.f)
    {
        if (set.pane == Screenset::Pane::Mixer)
            m_mixer.layout().setHeight(std::max(set.paneHeight, m_mixer.minHeight()));
        else if (set.pane == Screenset::Pane::Editor)
            m_pianoRoll.layout().setHeight(std::max(set.paneHeight, 200.f));
    }

    if (set.pxPerSecond > 0.0 && set.pxPerSecond != session.pxPerSecond)
        session.setZoom(set.pxPerSecond, 0.0);

    m_applyingScreenset = false;
    updateMenuBar();
}

void MainWindow::showCurrentScreenset()
{
    Project &p { session.project };

    if (const auto it { p.screensets().find(p.screenset()) }; it != p.screensets().end())
        applyScreenset(it->second);
    else
        storeScreenset();

    updateMenuBar();
}

void MainWindow::askName(const std::string &title, const std::string &name, std::function<void(const std::string&)> then)
{
    later([this, title, name, then]{
        m_dialog = std::make_unique<MDialog>(title, "");
        auto &input { m_dialog->own(std::make_unique<AKTextInput>("Name", &m_dialog->content)) };
        input.setText(name);
        input.editor.selectAll();
        input.onSubmit.subscribe(m_dialog.get(), [this](const std::string &){ m_dialog->accept(); });
        input.onCancel.subscribe(m_dialog.get(), [this]{ m_dialog->reject(); });
        m_dialog->addButton("Cancel", MDialog::Role::Cancel);
        m_dialog->addButton("OK", MDialog::Role::Default, [this, &input, then]{
            const std::string chosen { input.text() };
            later([then, chosen]{ then(chosen); });
            return true;
        });
        m_dialog->open(*this);
        input.focus();
    });
}

void MainWindow::updateToolbar()
{
    if (!m_toolbarShown)
        return;

    m_toolbar.update([this](const std::string &id){
        const auto it { m_commands.find(id) };
        return it != m_commands.end() && (!it->second.enabled || it->second.enabled());
    }, [this](const std::string &id){
        return id == "snap" && session.snap;
    });
}

void MainWindow::setMixerShown(bool shown)
{
    // One pane at a time below the Tracks area, as in Logic: the Mixer or an editor
    if (shown && m_pianoRoll.visible())
        m_pianoRoll.setVisible(false);

    m_mixer.setVisible(shown);
    m_splitter.setVisible(shown || m_pianoRoll.visible());
    m_controlBar.setMixerShown(shown);
    m_controlBar.setEditorShown(m_pianoRoll.visible());
    storeScreenset();
    updateMenuBar();
}

void MainWindow::setEditorShown(bool shown)
{
    if (shown && m_mixer.visible())
        m_mixer.setVisible(false);

    m_pianoRoll.setVisible(shown);
    m_splitter.setVisible(shown || m_mixer.visible());
    m_controlBar.setMixerShown(m_mixer.visible());
    m_controlBar.setEditorShown(shown);
    session.focus = shown ? Session::Focus::PianoRoll : Session::Focus::Tracks;
    storeScreenset();
    updateMenuBar();
}

void MainWindow::alert(const std::string &title, const std::string &message)
{
    m_dialog = std::make_unique<MDialog>(title, message);
    m_dialog->addButton("OK", MDialog::Role::Default);
    m_dialog->open(*this);
}

void MainWindow::confirmDiscard(std::function<void()> then)
{
    if (!session.project.dirty())
    {
        then();
        return;
    }

    // The buttons only schedule: what they do may replace this very dialog
    m_dialog = std::make_unique<MDialog>("Do you want to save the changes made to “" + session.project.name() + "”?",
                                         "Your changes will be lost if you don’t save them.");
    m_dialog->addButton("Don’t Save", MDialog::Role::Normal, [this, then]{ later(then); return true; });
    m_dialog->addButton("Cancel", MDialog::Role::Cancel);
    m_dialog->addButton("Save", MDialog::Role::Default, [this, then]{ later([this, then]{ save(then); }); return true; });
    m_dialog->open(*this);
}

void MainWindow::close()
{
    confirmDiscard([this]{
        m_closing = true;
        session.stop();
        setMapped(false);
    });
}

/* ------------------------------------------- Project ------------------------------------------- */

void MainWindow::newProject()
{
    session.stop();
    session.locate(0);

    ProjectState state;
    Track track;
    track.id = 1;
    track.name = "Audio 1";
    state.tracks.emplace_back(std::move(track));
    session.project.reset(std::move(state), {});
    session.setScroll(0.0, 0.0);
    showCurrentScreenset(); // Screenset 1: the window as it is
    updateTitle();
}

void MainWindow::chooseProject()
{
    m_fileDialog.parentWindow = m_export.parentWindow();
    m_fileDialog.open("Open Project", "Open", ProjectFilters, false, [this](const std::vector<fs::path> &files){
        if (!files.empty())
            openProject(files.front());
    });
}

void MainWindow::openProject(const fs::path &chosen)
{
    // A project folder opens the project in it
    const fs::path path { Project::ResolveProjectPath(chosen) };

    if (path.empty())
    {
        alert("“" + chosen.filename().string() + "” has no project.", "A project folder has its " + std::string(Project::Extension) + " file inside.");
        return;
    }

    struct Result
    {
        ProjectState state;
        std::string error;
        std::vector<std::string> warnings;
        bool ok { false };
    };

    auto result { std::make_shared<Result>() };
    m_status = "Loading " + path.filename().string() + "…";

    m_worker.run([result, path]{
        result->ok = Project::ReadFile(path, result->state, result->error, result->warnings);
    }, [this, result, path]{
        if (!result->ok)
        {
            alert("The project “" + path.filename().string() + "” couldn’t be opened.", result->error);
            return;
        }

        session.stop();
        session.locate(0);
        session.project.reset(std::move(result->state), path);
        session.setScroll(0.0, 0.0);
        showCurrentScreenset();
        updateTitle();
        addRecent(path);

        // What couldn't be loaded: audio files (their regions are left out) and plug-ins (their
        // slots are kept, with their settings, for when they're installed again)
        std::string list;

        for (const auto &w : result->warnings)
            list += (list.empty() ? "" : "\n") + w;

        const auto plugins { session.project.takePluginErrors() };

        for (const auto &w : plugins)
            list += (list.empty() ? "" : "\n") + w;

        if (!list.empty())
            alert(plugins.empty() ? "Some audio files couldn’t be loaded. Their regions were left out."
                : result->warnings.empty() ? "Some plug-ins couldn’t be loaded. Their slots are kept, without effect."
                : "Some audio files and plug-ins couldn’t be loaded.", list);
    });
}

void MainWindow::addRecent(const fs::path &path)
{
    RecentProjects::Add(path);

    if (!m_heaven)
        return;

    fillRecentMenu();
    m_heaven->commit();
}

void MainWindow::save(std::function<void()> then)
{
    if (session.project.path().empty())
    {
        saveAs(std::move(then));
        return;
    }

    // A project from before project folders (a .levels file on its own): it goes into a folder of
    // its name next to where it was, the old file stays
    fs::path path { session.project.path() };

    if (const fs::path inFolder { Project::FileInFolder(path) }; inFolder != path)
    {
        std::error_code ec;

        if (fs::exists(inFolder, ec))
        {
            saveAs(std::move(then));
            return;
        }

        fs::create_directories(inFolder.parent_path(), ec);
        path = inFolder;
    }

    std::string error;
    const bool moved { path != session.project.path() };

    if (!session.project.save(path, error))
    {
        alert("The project couldn’t be saved.", error);
        return;
    }

    updateTitle();

    if (moved)
        addRecent(path);

    if (then)
        then();
}

void MainWindow::saveAs(std::function<void()> then)
{
    m_fileDialog.parentWindow = m_export.parentWindow();
    m_fileDialog.save("Save Project", session.project.name(), ProjectFilters, [this, then](const std::vector<fs::path> &files){
        if (files.empty())
            return;

        // In a project folder of its name: Song/Song.levels, Song/Audio Files, Song/Bounces
        const fs::path path { Project::FileInFolder(files.front()) };
        std::error_code ec;

        if (path != session.project.path() && fs::exists(path, ec))
        {
            alert("There's already a project named “" + path.stem().string() + "” there.",
                  "Its folder, “" + path.parent_path().string() + "”, has a project of that name. Choose another name or place.");
            return;
        }

        std::string error;
        fs::create_directories(path.parent_path(), ec);

        if (!session.project.save(path, error))
        {
            alert("The project couldn’t be saved.", error);
            return;
        }

        updateTitle();
        addRecent(path);

        if (then)
            then();
    });
}

/* -------------------------------------------- Audio -------------------------------------------- */

void MainWindow::chooseImport()
{
    m_fileDialog.parentWindow = m_export.parentWindow();
    m_fileDialog.open("Import Audio File", "Import", AudioFilters, true, [this](const std::vector<fs::path> &files){
        auto audio { files };
        importMidiFiles(audio, session.playhead());

        if (audio.empty())
            return;

        // On the selected track, at the playhead (on a new track if there's none, or an aux is selected)
        if (const Track *t { session.project.selectedTrack() }; !t || t->kind != Track::Kind::Audio)
            session.project.addTrack();

        importFiles(audio, session.project.selectedTrackId(), session.playhead());
    });
}

void MainWindow::chooseMidiImport()
{
    m_fileDialog.parentWindow = m_export.parentWindow();
    m_fileDialog.open("Import MIDI File", "Import", MidiFilters, true, [this](const std::vector<fs::path> &files){
        // Whatever the extension: a file chosen here is read as MIDI
        auto midi { files };
        importMidiFiles(midi, session.playhead(), true);
    });
}

void MainWindow::importMidiFiles(std::vector<fs::path> &files, int64_t frame, bool all)
{
    std::string errors;
    int made { 0 };

    for (auto it = files.begin(); it != files.end();)
    {
        if (!all && !IsMidiFile(*it))
        {
            ++it;
            continue;
        }

        MidiFileData data;
        std::string error;

        if (ReadMidiFile(*it, data, error))
            made += session.project.importMidi(data, frame);
        else
            errors += (errors.empty() ? "" : "\n") + it->filename().string() + ": " + error;

        it = files.erase(it);
    }

    if (!errors.empty())
        alert(made ? "Some MIDI files couldn’t be imported." : "The MIDI file couldn’t be imported.", errors);
}

void MainWindow::importFiles(const std::vector<fs::path> &files, uint64_t trackId, int64_t frame, bool atEnd)
{
    struct Result
    {
        std::vector<std::shared_ptr<Source>> sources;
        std::vector<TempoAnalysis> tempos; ///< Each source's, as Smart Tempo finds it
        std::string errors;
    };

    auto result { std::make_shared<Result>() };
    const int rate { session.project.sampleRate() }, beatsPerBar { session.project.state().sigNum };
    m_status = files.size() == 1 ? "Importing " + files.front().filename().string() + "…" : "Importing " + std::to_string(files.size()) + " files…";
    updateTitle();

    m_worker.run([result, files, rate, beatsPerBar]{
        for (const auto &file : files)
        {
            std::string error;

            if (auto source { Source::Load(file, rate, error) })
            {
                result->tempos.push_back(DetectTempo(*source, beatsPerBar));
                result->sources.emplace_back(std::move(source));
            }
            else
                result->errors += (result->errors.empty() ? "" : "\n") + file.filename().string() + ": " + error;
        }
    }, [this, result, trackId, frame, atEnd]{
        auto &p { session.project };
        int64_t at { std::max<int64_t>(0, frame) };
        bool first { true };

        for (size_t i = 0; i < result->sources.size(); i++)
        {
            const auto &source { result->sources[i] };
            uint64_t track { trackId };

            // Without a track (or if it's gone meanwhile, or it's an aux): a new one for each file, all at the same place
            const Track *target { p.track(trackId) };
            const bool onTrack { target && target->kind == Track::Kind::Audio };

            // Below the last track (each new one after the one before)
            if (!onTrack && atEnd && first && !p.tracks().empty())
                p.selectTrack(p.tracks().back().id);

            first = false;

            if (!onTrack)
                track = p.addTrack(source->name).id;

            const uint64_t region { p.addRegion(track, source, at) };

            // Smart Tempo: the project's tempo mode (Adapt: the project takes the file's tempo)
            if (region)
                p.smartTempoImport(region, result->tempos[i]);

            if (const Region *r { p.findRegion(region) }; onTrack)
                at = r ? r->end() : at + source->frames;
        }

        if (!result->errors.empty())
            alert(result->sources.empty() ? "The audio couldn’t be imported." : "Some files couldn’t be imported.", result->errors);
    });
}

void MainWindow::bounce()
{
    auto &p { session.project };
    const auto &s { p.state() };

    // The cycle range if it's on (like Logic), the whole project otherwise
    const bool cycle { s.cycle && s.cycleEnd > s.cycleStart };
    const int64_t start { cycle ? s.cycleStart : 0 };
    const int64_t end { cycle ? s.cycleEnd : p.length() };

    if (end <= start)
        return;

    m_fileDialog.parentWindow = m_export.parentWindow();
    m_fileDialog.save("Bounce", p.name() + ".wav", { { "WAVE Audio", { "*.wav" } } }, [this, start, end](const std::vector<fs::path> &files){
        if (files.empty())
            return;

        fs::path path { files.front() };

        if (path.extension() != ".wav")
            path += ".wav";

        struct Result { std::string error; bool ok { false }; };
        auto result { std::make_shared<Result>() };
        std::shared_ptr<MixSnapshot> snapshot { session.project.makeSnapshot(true) };
        DetachParams(*snapshot);
        m_status = "Bouncing…";
        updateTitle();

        // With plug-ins the engine lets go of them first: they can't be rendered by two threads at once
        if (snapshot->hasPlugins)
            session.setBouncing(true);

        m_worker.run([result, snapshot, start, end, path]{
            result->ok = Bounce(*snapshot, start, end, path, WavFormat::PCM24, result->error);
        }, [this, result]{
            session.setBouncing(false);

            if (!result->ok)
                alert("The project couldn’t be bounced.", result->error);
        });
    }, p.path().empty() ? fs::path() : p.path().parent_path() / Project::BouncesFolder); // The project's Bounces folder
}

/* ------------------------------------------- Plug-ins ------------------------------------------ */

void MainWindow::scanPlugins()
{
    // In other processes (this program with --scan-clap): a plug-in that crashes while loading
    // doesn't take the app with it
    std::error_code ec;
    const fs::path self { fs::read_symlink("/proc/self/exe", ec) };
    auto found { std::make_shared<std::vector<PluginInfo>>() };

    m_scanner.run([found, self]{
        *found = ScanPlugins(self);
    }, [this, found]{
        m_plugins = std::move(*found);
        m_scanning = false;

        if (m_picker)
            m_picker->setPlugins(&m_plugins, false);
    });
}

void MainWindow::pickPlugin(uint64_t trackId, uint64_t replaceSlot)
{
    if (!session.project.plugins(trackId))
        return;

    if (!m_picker)
        m_picker = std::make_unique<PluginPicker>();

    m_picker->setParentToplevel(this);

    m_picker->setPlugins(&m_plugins, m_scanning);
    m_picker->open([this, trackId, replaceSlot](const PluginInfo &info){
        // Not from inside the picker's own click
        later([this, trackId, replaceSlot, info]{
            std::string error;
            const uint64_t slot { replaceSlot ? session.project.replacePlugin(trackId, replaceSlot, info, error)
                                              : session.project.addPlugin(trackId, info, error) };

            if (!slot)
                alert("“" + info.name + "” couldn’t be loaded.", error);
            else
                openPluginWindow(trackId, slot);
        });
    });
}

void MainWindow::openPluginWindow(uint64_t trackId, uint64_t slotId)
{
    const PluginSlot *slot { session.project.plugin(trackId, slotId) };

    if (!slot)
        return;

    if (!slot->instance)
    {
        alert("“" + slot->name + "” is missing.", "The plug-in couldn’t be loaded from " + slot->path + ". Its settings are kept in the project.");
        return;
    }

    auto &window { m_pluginWindows[slotId] };

    if (!window)
    {
        window = std::make_unique<PluginWindow>(session, trackId, slotId);
        window->onOtherKey = [this](const CZKeyboardKeyEvent &e){ appKey(e); };
    }

    window->setParentToplevel(this);

    window->setMapped(true);
}

void MainWindow::togglePluginWindows()
{
    // Any open: all closed. None: the selected track's are opened
    bool any { false };

    for (auto &[id, window] : m_pluginWindows)
        any |= window->mapped();

    if (any)
    {
        for (auto &[id, window] : m_pluginWindows)
            window->setMapped(false);

        return;
    }

    if (const Track *track { session.project.selectedTrack() })
    {
        std::vector<uint64_t> slots;

        for (const auto &slot : track->plugins)
            if (slot.instance)
                slots.emplace_back(slot.id);

        for (const uint64_t id : slots)
            openPluginWindow(track->id, id);
    }
}

void MainWindow::closeOrphanPluginWindows()
{
    std::erase_if(m_instrumentWindows, [this](const auto &entry){
        const Track *t { session.project.track(entry.first) };
        return !t || !t->instrumentTrack() || !t->instrument.instance;
    });

    std::erase_if(m_pluginWindows, [this](const auto &entry){
        const PluginSlot *slot { session.project.plugin(entry.second->trackId(), entry.first) };
        return !slot || !slot->instance;
    });
}

/* ----------------------------------------- Drag & drop ----------------------------------------- */

static std::string ReadAll(int fd, int timeoutMs) noexcept
{
    std::string data;
    const auto deadline { std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs) };
    char buf[4096];

    while (true)
    {
        const auto left { std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count() };

        if (left <= 0)
            break;

        pollfd pfd { fd, POLLIN, 0 };

        if (poll(&pfd, 1, int(left)) <= 0)
            continue;

        const ssize_t n { read(fd, buf, sizeof(buf)) };

        if (n <= 0)
            break;

        data.append(buf, size_t(n));
    }

    return data;
}

static std::vector<fs::path> ParseUriList(const std::string &list)
{
    std::vector<fs::path> files;
    size_t start { 0 };

    while (start < list.size())
    {
        size_t end { list.find('\n', start) };

        if (end == std::string::npos)
            end = list.size();

        std::string line { list.substr(start, end - start) };
        start = end + 1;

        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();

        if (line.empty() || line.front() == '#')
            continue;

        if (auto path { UriToPath(line) }; !path.empty())
            files.emplace_back(std::move(path));
    }

    return files;
}

void MainWindow::handleDrop(MDNDOffer &offer, const SkPoint &pos)
{
    if (!offer.hasMimeType("text/uri-list"))
        return;

    const int fd { offer.receive("text/uri-list") };

    if (fd < 0)
        return;

    const std::string list { ReadAll(fd, 1000) };
    ::close(fd);
    offer.finish();

    std::vector<fs::path> files { ParseUriList(list) };

    if (files.empty())
        return;

    // A project file or a project folder
    if (std::error_code ec; files.front().extension() == Project::Extension || fs::is_directory(files.front(), ec))
    {
        const fs::path project { files.front() };
        later([this, project]{ confirmDiscard([this, project]{ openProject(project); }); });
        return;
    }

    // Where the preview showed them: on the track under the pointer (or the selected one, at the
    // playhead, off the workspace), new tracks below the last one
    auto &p { session.project };
    int index;
    int64_t frame;
    dropTarget(pos, index, frame);
    const uint64_t track { index >= 0 && index < int(p.tracks().size()) ? p.tracks()[size_t(index)].id : 0 };

    if (!p.tracks().empty() && std::any_of(files.begin(), files.end(), [](const fs::path &f){ return IsMidiFile(f); }))
        p.selectTrack(p.tracks().back().id);

    importMidiFiles(files, frame);

    if (!files.empty())
        importFiles(files, track, frame, true);
}



void MainWindow::dropTarget(const SkPoint &pos, int &trackIndex, int64_t &frame)
{
    // On the workspace: where the pointer is (below the last track: new tracks). Elsewhere: the
    // selected track, at the playhead
    const SkIRect ws { m_tracks.workspaceRect() };
    const SkPoint local { pos.x() - SkIntToScalar(ws.x() - worldRect().x()), pos.y() - SkIntToScalar(ws.y() - worldRect().y()) };
    const auto &p { session.project };

    if (local.x() >= 0.f && local.y() >= 0.f && local.x() < ws.width() && local.y() < ws.height())
    {
        trackIndex = m_tracks.workspace().trackAt(local.y());
        frame = std::max<int64_t>(0, session.snapFrame(session.xToFrame(local.x())));
    }
    else
    {
        trackIndex = p.trackIndex(p.selectedTrackId());
        frame = session.playhead();
    }

    if (trackIndex >= int(p.tracks().size()))
        trackIndex = -1;
}

void MainWindow::dragEntered(MDNDOffer &offer)
{
    m_dropFiles.clear();
    const uint32_t serial { ++m_dropSerial };

    if (!offer.hasMimeType("text/uri-list"))
        return;

    // The files: asked for now, while it's dragged (the source sends them as it would on a drop)
    const int fd { offer.receive("text/uri-list") };

    if (fd < 0)
        return;

    const std::string list { ReadAll(fd, 300) };
    ::close(fd);
    const std::vector<fs::path> files { ParseUriList(list) };

    // A project isn't placed anywhere
    if (std::error_code ec; files.empty() || files.front().extension() == Project::Extension || fs::is_directory(files.front(), ec))
        return;

    for (const fs::path &f : files)
    {
        DropFile d;
        d.path = f;
        d.midi = IsMidiFile(f);
        m_dropFiles.push_back(std::move(d));
    }

    // How long each is, off the main thread (ffprobe may be needed)
    auto measured { std::make_shared<std::vector<DropFile>>(m_dropFiles) };
    const int rate { session.project.sampleRate() };

    m_dropProbe.run([measured, rate]{
        for (DropFile &d : *measured)
        {
            if (d.midi)
            {
                MidiFileData data;
                std::string error;

                if (!ReadMidiFile(d.path, data, error))
                    continue;

                // As importMidi() makes them: whole bars of the file's signature
                const int64_t ticksPerBar { std::max<int64_t>(1, Ppq * 4 * data.sigNum / std::max(1, data.sigDen)) };
                d.tempo = data.tempo;

                for (const auto &t : data.tracks)
                {
                    int64_t end { 0 };

                    for (const auto &n : t.notes)
                        end = std::max(end, n.end());

                    d.names.push_back(t.name.empty() ? d.path.stem().string() : t.name);
                    d.lengths.push_back(std::max<int64_t>(1, (end + ticksPerBar - 1) / ticksPerBar) * ticksPerBar);
                }

                d.known = !d.lengths.empty();
                continue;
            }

            int fileRate;
            int64_t frames;

            if (ReadAudioFileLength(d.path, fileRate, frames))
            {
                d.names.push_back(d.path.stem().string());
                d.lengths.push_back(fileRate == rate ? frames : int64_t(std::llround(double(frames) * double(rate) / double(fileRate))));
                d.known = true;
            }
        }
    }, [this, measured, serial]{
        // Still the same drag
        if (serial != m_dropSerial || m_dropFiles.size() != measured->size())
            return;

        m_dropFiles = std::move(*measured);
        updateDropPreview(m_dropPos);
    });
}

void MainWindow::updateDropPreview(const SkPoint &pos)
{
    m_dropPos = pos;

    if (m_dropFiles.empty())
    {
        m_tracks.workspace().setDropPreview({});
        return;
    }

    const Project &p { session.project };
    int index;
    int64_t frame;
    dropTarget(pos, index, frame);

    const int count { int(p.tracks().size()) };
    const Track *target { index >= 0 ? &p.tracks()[size_t(index)] : nullptr };
    const bool onTrack { target && target->kind == Track::Kind::Audio };
    const bool empty { std::all_of(p.tracks().begin(), p.tracks().end(), [](const Track &t){ return t.regions.empty(); }) };
    int newTrack { count };
    int color { p.tracks().empty() ? 0 : p.tracks().back().color + 1 };
    std::vector<Workspace::DropRegion> regions;

    // MIDI files first (as they're imported): a new instrument track for each of their tracks
    for (const DropFile &d : m_dropFiles)
        if (d.midi && d.known)
            for (size_t k = 0; k < d.lengths.size(); k++)
            {
                // A project without regions takes the file's tempo
                const double framesPerTick { empty ? double(p.sampleRate()) * 60.0 / (d.tempo * double(Ppq)) : p.framesPerTick() };
                regions.push_back({ newTrack++, frame, int64_t(std::llround(double(d.lengths[k]) * framesPerTick)), d.names[k],
                                    Theme::ColorsFull[color++ % Theme::ColorCount] });
            }

    // Audio files: one after another on an audio track, else a new track each, at the same place
    int64_t at { frame };

    for (const DropFile &d : m_dropFiles)
        if (!d.midi && d.known)
        {
            if (onTrack)
            {
                regions.push_back({ index, at, d.lengths.front(), d.names.front(), Theme::ColorsFull[target->color % Theme::ColorCount] });
                at += d.lengths.front();
            }
            else
                regions.push_back({ newTrack++, frame, d.lengths.front(), d.names.front(), Theme::ColorsFull[color++ % Theme::ColorCount] });
        }

    m_tracks.workspace().setDropPreview(std::move(regions));
}

void MainWindow::endDropPreview()
{
    m_dropFiles.clear();
    m_dropSerial++;
    m_tracks.workspace().setDropPreview({});
}

}
