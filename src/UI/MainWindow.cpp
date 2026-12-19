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
#include <CZ/Heaven/Client/HNClient.h>
#include <CZ/Marco/MApp.h>
#include <CZ/Marco/MAppRequest.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <chrono>
#include <poll.h>
#include <unistd.h>

using namespace CZ;
namespace fs = std::filesystem;

namespace LV
{

enum Mods { None = 0, Cmd = 1, ShiftKey = 2, AltKey = 4 };

static const std::vector<MFileChooser::Filter> ProjectFilters { { "Levels Pro Projects", { "*.levels" }, {} } };
static const std::vector<MFileChooser::Filter> AudioFilters {
    { "Audio Files", { "*.wav", "*.wave", "*.aif", "*.aiff", "*.aifc", "*.flac", "*.mp3", "*.ogg", "*.oga", "*.opus", "*.m4a", "*.aac", "*.wma", "*.caf" }, {} },
    { "All Files", { "*" }, {} } };
static const std::vector<MFileChooser::Filter> MidiFilters {
    { "MIDI Files", { "*.mid", "*.midi", "*.smf", "*.kar" }, {} },
    { "All Files", { "*" }, {} } };

static bool IsMidiFile(const fs::path &path)
{
    std::string ext { path.extension().string() };
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c){ return std::tolower(c); });
    return ext == ".mid" || ext == ".midi" || ext == ".smf" || ext == ".kar";
}

/* ------------------------------------------- Splitter ------------------------------------------ */

Splitter::Splitter(AKNode *parent) noexcept : AKCanvas(parent)
{
    layout().setHeight(7.f);
    layout().setFlexShrink(0.f);
    handle.layout().setWidthPercent(100.f);
    handle.layout().setHeightPercent(100.f);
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

    // Maximized when it opens: asked before it's mapped, so its first configure is already the
    // maximized one and its first frame is drawn at that size (not at 1280x800, then maximized)
    setMaximized(true);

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
    m_titleBox.setPassive();
    m_title.setPassive();
    m_titleRight.setPassive();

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
    QuickHelp::Set(&m_splitter.handle, "Mixer Height", "Drag to make the Mixer taller or shorter.");
    m_mixer.layout().setFlexShrink(0.f);

    m_menuAnchor.layout().setPositionType(YGPositionTypeAbsolute);
    m_menuAnchor.layout().setWidth(1.f);
    m_menuAnchor.layout().setHeight(1.f);

    // It resizes the pane shown below the Tracks area: the Mixer or the Piano Roll
    m_splitter.handle.onBegin.subscribe(this, [this]{ m_splitStartHeight = m_mixer.visible() ? m_mixer.layout().height().value : m_pianoRoll.layout().height().value; });
    m_splitter.handle.onDrag.subscribe(this, [this](float dy){
        const bool mixer { m_mixer.visible() };
        const float min { mixer ? m_mixer.minHeight() : 200.f };
        const float max { std::max(min, SkIntToScalar(m_content.worldRect().height()) - 160.f) };
        (mixer ? static_cast<AKNode&>(m_mixer) : static_cast<AKNode&>(m_pianoRoll)).layout().setHeight(std::clamp(m_splitStartHeight - dy, min, max));
        storeScreenset();
    });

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
        else if (what == "plugin-add")
            pickPlugin(session.pluginTarget.trackId, 0, session.pluginTarget.index, event);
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
        if (m_quickHelpShown)
            m_inspector.setHelp(QuickHelp::UnderPointer());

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
    m_toolbar.setTips([this](const std::string &id){ const auto *c { m_commands.find(id) }; return c ? c->shortcut.toSymbols() : std::string(); });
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
            ask(title, message, { no, yesLabel }, [yes](size_t button){ if (button == 1) yes(); });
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

void MainWindow::addCommands()
{
    auto &p { session.project };
    const auto hasRegions { [this]{ return session.project.hasSelectedRegions(); } };

    // Editing commands act on the Piano Roll's notes when it was the last clicked, on regions otherwise
    const auto roll { [this]{ return session.focus == Session::Focus::PianoRoll && m_pianoRoll.visible() && m_pianoRoll.tab() == PianoRoll::Tab::PianoRoll; } };
    const auto hasNotes { [this]{ return m_pianoRoll.hasSelectedNotes(); } };
    const auto hasTrack { [this]{ return session.project.selectedTrack() != nullptr; } };

    /* File */
    m_commands.add("new", "New…", "⌃N", [this]{ showProjectChooser(); });
    m_commands.add("open", "Open…", "⌃O", [this]{ confirmDiscard([this]{ chooseProject(); }); });
    m_commands.add("save", "Save", "⌃S", [this]{ save(); });
    m_commands.add("save-as", "Save As…", "⌃⇧S", [this]{ saveAs(); });
    m_commands.add("import", "Import Audio File…", "⌃⇧I", [this]{ chooseImport(); });
    m_commands.add("import-midi", "Import MIDI File…", "", [this]{ chooseMidiImport(); });
    m_commands.add("bounce", "Bounce Project…", "⌃B", [this]{ bounce(); }, [this]{ return session.project.length() > 0 && !m_worker.busy(); });
    m_commands.add("close", "Close", "⌃W", [this]{ close(); });

    /* Edit */
    m_commands.add("undo", "Undo", "⌃Z", [&p]{ p.undo(); }, [&p]{ return p.canUndo(); });
    m_commands.add("redo", "Redo", "⌃⇧Z", [&p]{ p.redo(); }, [&p]{ return p.canRedo(); });
    m_commands.add("undo-history", "Undo History…", "⌃⌥Z", [this]{ openUndoHistory(); });
    m_commands.add("delete-undo-history", "Delete Undo History", "", [&p]{ p.clearUndoHistory(); }, [&p]{ return p.canUndo() || p.canRedo(); });
    m_commands.add("cut", "Cut", "⌃X", [this, &p, roll]{ roll() ? m_pianoRoll.cutNotes() : p.cutSelectedRegions(); },
        [roll, hasRegions, hasNotes]{ return roll() ? hasNotes() : hasRegions(); });
    m_commands.add("copy", "Copy", "⌃C", [this, &p, roll]{ roll() ? m_pianoRoll.copyNotes() : p.copySelectedRegions(); },
        [roll, hasRegions, hasNotes]{ return roll() ? hasNotes() : hasRegions(); });
    m_commands.add("paste", "Paste", "⌃V", [this, roll]{ roll() ? m_pianoRoll.pasteNotes() : session.project.pasteAt(session.playhead()); },
        [this, roll]{ return roll() ? m_pianoRoll.canPaste() && !m_pianoRoll.regions().empty()
                                    : session.project.canPaste() && session.project.selectedAudioTrack(); });
    const auto hasMarquee { [this]{ return !session.marquee.empty(); } };
    m_commands.add("delete", "Delete", "⌫", [this, &p, roll]{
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
    m_commands.add("select-all", "Select All", "⌃A", [this, &p, roll]{ roll() ? m_pianoRoll.selectAll() : p.selectAllRegions(); });
    m_commands.add("split", "Split at Playhead", "⌃T", [this]{
        // A marquee: at its edges
        if (const auto m { session.marquee }; !m.empty())
        {
            session.project.splitRange(m.tracks, m.from, m.to);
            session.setMarquee({});
        }
        else
            session.project.splitAt(session.playhead());
    });
    m_commands.add("join", "Join Regions", "⌃J", [this]{
        std::string error;

        if (!session.project.joinRegions(session.project.selectedRegionIds(), error))
            alert("The regions can't be joined", error);
    }, hasRegions);
    m_commands.add("mute-regions", "Mute/Unmute Regions", "⌃M", [&p]{
        // The first one's new state goes for all of them
        const auto ids { p.selectedRegionIds() };
        const Region *first { ids.empty() ? nullptr : p.findRegion(ids.front()) };
        const bool mute { first && !first->muted };
        p.editRegions(ids, [mute](Track &, Region &r){ r.muted = mute; });
    }, hasRegions);
    m_commands.add("tool-menu", "Show Tool Menu", "T", [this]{ showToolMenu(ToolSlot::Left, nullptr); });
    m_commands.add("repeat", "Repeat", "⌃R", [&p]{ p.repeatSelectedRegions(); }, hasRegions);
    m_commands.add("loop", "Loop", "L", [&p]{ p.toggleLoopSelectedRegions(); }, hasRegions);
    m_commands.add("cycle-regions", "Set Cycle by Regions", "⌃U", [&p]{ p.setCycleBySelection(); }, hasRegions);

    /* Track */
    m_commands.add("new-track", "New Tracks…", "⌃⌥N", [this]{ openNewTrackDialog(); });
    m_commands.add("new-audio-track", "New Audio Track", "⌃⌥A", [this]{ addTrack(); });
    m_commands.add("new-instrument-track", "New Software Instrument Track", "⌃⌥S", [this]{
        session.project.addTrack({}, Track::Kind::Instrument);
    });
    m_commands.add("new-drummer-track", "New Drummer Track", "⌃⌥U", [this]{ makeDrummer(0, DefaultDrummer().id); });
    m_commands.add("rename-track", "Rename Track", "⇧Return", [this]{ m_tracks.renameSelectedTrack(); }, hasTrack);
    m_commands.add("track-color", "Track Color…", "⌥C", [this]{ showTrackColorMenu(nullptr); }, hasTrack);
    m_commands.add("track-icon", "Track Icon…", "", [this]{ showTrackIconMenu(nullptr); }, hasTrack);
    const auto canDuplicate { [&p]{ const Track *t { p.selectedTrack() }; return t && p.trackIndex(t->id) >= 0 && !p.stackMain(*t); } }; // Not an aux nor a stack

    // Track stacks (Logic's): of the selected tracks
    const auto canStack { [&p]{ return std::ranges::any_of(p.selectedTrackIds(), [&p](uint64_t id){
        const Track *t { p.track(id) }; return t && p.trackIndex(id) >= 0 && !p.stackMain(*t); }); } };
    const auto stackOf { [&p]() -> uint64_t {
        const Track *t { p.selectedTrack() };
        return !t ? 0 : p.stackMain(*t) ? t->id : t->stack; } };
    m_commands.add("create-stack", "Create Track Stack…", "⌃⇧D", [this, &p]{
        std::vector<MenuItem> items;
        items.push_back({ "Folder Stack: controls them as one, their routing as it is", [&p]{ p.createStack(p.selectedTrackIds(), false); } });
        items.push_back({ "Summing Stack: their outputs to one aux (a subgroup)", [&p]{ p.createStack(p.selectedTrackIds(), true); } });
        session.menuBelow = {};
        showItems(items, nullptr);
    }, canStack);
    m_commands.add("create-folder-stack", "Create Folder Stack", "⌃⇧H", [&p]{ p.createStack(p.selectedTrackIds(), false); }, canStack);
    m_commands.add("create-summing-stack", "Create Summing Stack", "⌃⇧G", [&p]{ p.createStack(p.selectedTrackIds(), true); }, canStack);
    m_commands.add("flatten-stack", "Flatten Stack", "", [&p, stackOf]{ p.flattenStack(stackOf()); }, [stackOf]{ return stackOf() != 0; });
    m_commands.add("toggle-stack", "Show/Hide Subtracks", "", [&p, stackOf]{
        if (const Track *m { p.track(stackOf()) }) p.setStackOpen(m->id, !m->stackOpen); }, [stackOf]{ return stackOf() != 0; });
    m_commands.add("duplicate-track", "New Track with Duplicate Settings", "⌃D", [&p]{ p.duplicateTrack(p.selectedTrackId(), false); }, canDuplicate);
    m_commands.add("duplicate-track-content", "Duplicate Track with Content", "⌃⌥⇧D", 
        [&p]{ p.duplicateTrack(p.selectedTrackId(), true); }, canDuplicate);
    m_commands.add("delete-track", "Delete Track", "⌃⌫", [&p]{ p.removeTrack(p.selectedTrackId()); }, hasTrack);
    m_commands.add("mute", "Mute Track", "M", [&p]{ if (auto *t { p.selectedTrack() }) p.setTrackMute(t->id, !t->mute); }, hasTrack);
    m_commands.add("solo", "Solo Track", "S", [&p]{ if (auto *t { p.selectedTrack() }) p.setTrackSolo(t->id, !t->solo); }, hasTrack);
    // The next shown track (subtracks of closed stacks skipped)
    const auto step { [&p](int dir) {
        for (int i { p.trackIndex(p.selectedTrackId()) + dir }; i >= 0 && i < int(p.tracks().size()); i += dir)
            if (!p.trackHidden(p.tracks()[size_t(i)]))
            {
                p.selectTrack(p.tracks()[size_t(i)].id);
                return;
            }
    } };
    m_commands.add("track-up", "Select Previous Track", "Up", [step]{ step(-1); });
    m_commands.add("track-down", "Select Next Track", "Down", [step]{ step(1); });

    /* MIDI: regions, the Piano Roll, Musical Typing */
    m_commands.add("create-midi-region", "Create MIDI Region", "", [this]{
        // A bar long, at the start of the bar right-clicked
        auto &p { session.project };
        const int64_t bar { p.barAtFrame(session.workspaceTarget.frame) }, at { p.barFrame(bar) };
        p.addMidiRegion(session.workspaceTarget.trackId, at, p.barFrame(bar + 1) - at);
    }, [this]{
        const Track *t { session.project.track(session.workspaceTarget.trackId) };
        return t && t->instrumentTrack();
    });
    m_commands.add("open-piano-roll", "Open in Piano Roll", "", [this]{
        setEditorShown(true);
        m_pianoRoll.reveal();
    }, [this]{
        for (const Region *r : session.project.selectedRegions())
            if (r->midi)
                return true;
        return false;
    });
    m_commands.add("toggle-editor", "Show Editor", "E", [this]{ setEditorShown(!m_pianoRoll.visible()); });
    m_commands.add("musical-typing", "Show Musical Typing", "⌃K", [this]{ toggleMusicalTyping(); });
    m_commands.add("quantize", "Quantize Notes", "Q", [this]{ m_pianoRoll.quantizeNotes(); },
        [this, roll]{ return roll() && !m_pianoRoll.regions().empty() && m_pianoRoll.quantize > 0; });
    m_commands.add("transpose-up", "Transpose Up a Semitone", "⌥↑", [this]{ m_pianoRoll.transpose(1); }, [roll, hasNotes]{ return roll() && hasNotes(); });
    m_commands.add("transpose-down", "Transpose Down a Semitone", "⌥↓", [this]{ m_pianoRoll.transpose(-1); }, [roll, hasNotes]{ return roll() && hasNotes(); });
    m_commands.add("octave-up", "Transpose Up an Octave", "⌥⇧↑", [this]{ m_pianoRoll.transpose(12); }, [roll, hasNotes]{ return roll() && hasNotes(); });
    m_commands.add("octave-down", "Transpose Down an Octave", "⌥⇧↓", [this]{ m_pianoRoll.transpose(-12); }, [roll, hasNotes]{ return roll() && hasNotes(); });

    /* Transport */
    m_commands.add("play", "Play or Stop", "Space", [this]{ session.togglePlay(); });
    m_commands.add("return", "Go to Beginning", "Return", [this]{
        session.locate(0);
        m_tracks.revealPlayhead();
    });
    m_commands.add("rewind", "Rewind", ",", [this]{
        const Project &p { session.project };
        int64_t bar { p.barAtFrame(session.playhead()) };

        if (p.barFrame(bar) >= session.playhead())
            bar--;

        session.locate(std::max<int64_t>(0, p.barFrame(bar)));
        m_tracks.revealPlayhead();
    });
    m_commands.add("forward", "Forward", ".", [this]{
        session.locate(session.project.barFrame(session.project.barAtFrame(session.playhead()) + 1));
        m_tracks.revealPlayhead();
    });
    /* Global tracks (Track › Global Tracks) and markers (Navigate) */
    m_commands.add("global-tracks", "Show Global Tracks", "⌥G", [&p]{ p.setGlobalTracksShown(!p.globalTracksShown()); });
    setChecked("global-tracks", [&p]{ return p.globalTracksShown(); });

    for (const auto &[id, title, lane] : { std::tuple { "global-arrangement", "Arrangement Track", LaneArrangement },
                                           std::tuple { "global-marker", "Marker Track", LaneMarker },
                                           std::tuple { "global-signature", "Signature Track", LaneSignature },
                                           std::tuple { "global-tempo", "Tempo Track", LaneTempo } })
    {
        m_commands.add(id, title, "", [&p, lane]{
            p.setGlobalLaneShown(lane, !p.globalLaneShown(lane));
            p.setGlobalTracksShown(true);
        });
        setChecked(id, [&p, lane]{ return p.globalLaneShown(lane); });
    }

    m_commands.add("create-marker", "Create Marker", "", [this, &p]{
        // At the bar nearest the playhead (Logic's)
        const int64_t tick { p.framesToTicks(session.playhead()) };
        const int64_t bar { p.timeMap().barAt(double(tick)) };
        const int64_t a { p.timeMap().barTick(bar) }, b { p.timeMap().barTick(bar + 1) };
        p.addMarker(tick - a <= b - tick ? a : b);
        p.setGlobalLaneShown(LaneMarker, true);
    });
    m_commands.add("next-marker", "Go to Next Marker", "", [this, &p]{
        if (const Marker *m { p.nextMarker(p.framesToTicks(session.playhead())) })
        {
            session.locate(p.ticksToFrames(m->tick));
            m_tracks.revealPlayhead();
        }
    }, [this, &p]{ return p.nextMarker(p.framesToTicks(session.playhead())) != nullptr; });
    m_commands.add("previous-marker", "Go to Previous Marker", "", [this, &p]{
        if (const Marker *m { p.previousMarker(p.framesToTicks(session.playhead())) })
        {
            session.locate(p.ticksToFrames(m->tick));
            m_tracks.revealPlayhead();
        }
    }, [this, &p]{ return p.previousMarker(p.framesToTicks(session.playhead())) != nullptr; });
    m_commands.add("add-section", "Create Arrangement Marker", "", [&p]{
        p.addSection();
        p.setGlobalLaneShown(LaneArrangement, true);
        p.setGlobalTracksShown(true);
    });

    /* Record */
    const auto canArm { [this]{ const Track *t { session.project.selectedTrack() }; return t && t->canRecord(); } };
    m_commands.add("record", "Record", "R", [this]{ record(); }, [this]{ return !session.recording(); });
    m_commands.add("metronome", "Metronome", "K", [this]{ session.toggleMetronome(); });
    setChecked("metronome", [this]{ return session.settings.metronome; });
    m_commands.add("count-in", "Count-in", "⇧K", [this]{ session.toggleCountIn(); });
    setChecked("count-in", [this]{ return session.settings.countIn; });

    for (int bars = 1; bars <= 4; bars++)
    {
        const std::string id { "count-in-" + std::to_string(bars) };
        m_commands.add(id, std::to_string(bars) + (bars == 1 ? " Bar" : " Bars"), "", [this, bars]{ session.setCountInBars(bars); });
        setChecked(id, [this, bars]{ return session.settings.countInBars == bars; }, true);
    }

    // Record › Overlapping MIDI Recordings (Logic's)
    for (const auto &[id, title, overlap] : { std::tuple { "midi-overlap-merge", "Merge", MidiOverlap::Merge },
                                              std::tuple { "midi-overlap-tracks", "Create Tracks", MidiOverlap::CreateTracks },
                                              std::tuple { "midi-overlap-tracks-mute", "Create Tracks and Mute", MidiOverlap::CreateTracksAndMute },
                                              std::tuple { "midi-overlap-replace", "Replace", MidiOverlap::Replace } })
    {
        m_commands.add(id, title, "", [this, overlap]{
            session.settings.midiOverlap = overlap;
            session.settings.save();
        });
        setChecked(id, [this, overlap]{ return session.settings.midiOverlap == overlap; }, true);
    }

    m_commands.add("record-enable", "Record Enable Track", "", [&p]{
        if (const Track *t { p.selectedTrack() })
            p.setTrackRecordEnabled(t->id, !t->recordEnabled);
    }, canArm);
    setChecked("record-enable", [&p]{ const Track *t { p.selectedTrack() }; return t && t->recordEnabled; });
    m_commands.add("input-monitoring", "Input Monitoring", "", [&p]{
        if (const Track *t { p.selectedTrack() })
            p.setTrackInputMonitoring(t->id, !t->inputMonitoring);
    }, canArm);
    setChecked("input-monitoring", [&p]{ const Track *t { p.selectedTrack() }; return t && t->inputMonitoring; });
    // Not in the menus: the bar has its own, in the menu with the app's name (see HNClient::onSettings)
    m_commands.add("about", "About Levels Pro…", "", [this]{ later([]{ MApp::Get()->showAbout(); }); });
    m_commands.add("settings", "Settings…", "⌃,", [this]{ openSettings(SettingsView::Pane::Audio); });
    m_commands.add("project-settings", "Project Settings…", "⌥P", [this]{ openProjectSettings(ProjectSettingsView::Pane::General); });
    m_commands.add("audio-settings", "Audio Settings…", "", [this]{ openSettings(SettingsView::Pane::Audio); });
    m_commands.add("recording-settings", "Recording Settings…", "", [this]{ openSettings(SettingsView::Pane::Recording); });
    m_commands.add("metronome-settings", "Metronome Settings…", "", [this]{ openProjectSettings(ProjectSettingsView::Pane::Metronome); });
    m_commands.add("midi-settings", "MIDI Settings…", "", [this]{ openSettings(SettingsView::Pane::Midi); });
    m_commands.add("automation-settings", "Automation Settings…", "", [this]{ openSettings(SettingsView::Pane::Automation); });

    m_commands.add("cycle", "Cycle", "C", [this]{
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
    m_commands.add("plugin-add", "Add Audio FX…", "", [this]{ pickPlugin(session.pluginTarget.trackId, 0, session.pluginTarget.index); });
    m_commands.add("plugin-open", "Open", "", [this]{ openPluginWindow(session.pluginTarget.trackId, session.pluginTarget.slotId); }, hasPlugin);
    m_commands.add("plugin-bypass", "Bypass", "", [this]{
        if (const PluginSlot *slot { session.project.plugin(session.pluginTarget.trackId, session.pluginTarget.slotId) })
            session.project.setPluginBypass(session.pluginTarget.trackId, session.pluginTarget.slotId, !slot->bypass);
    }, hasPlugin);
    m_commands.add("plugin-replace", "Replace…", "", [this]{
        reopenWhereLast(); // By the plug-in, as its menu was
        pickPlugin(session.pluginTarget.trackId, session.pluginTarget.slotId);
    }, hasPlugin);
    m_commands.add("plugin-remove", "Remove Plug-in", "", [this]{ session.project.removePlugin(session.pluginTarget.trackId, session.pluginTarget.slotId); }, hasPlugin);
    m_commands.add("track-plugin", "Add Audio FX to Track…", "", [this]{
        setMixerShown(true);
        pickPlugin(session.project.selectedTrackId());
    }, hasTrack);
    m_commands.add("show-plugins", "Show or Hide Plug-in Windows", "V", [this]{ togglePluginWindows(); });

    m_commands.add("toggle-library", "Show Library", "Y", [this]{ setPanels(!m_libraryShown, m_inspectorShown, m_quickHelpShown, m_toolbarShown); });
    m_commands.add("toggle-inspector", "Show Inspector", "I", [this]{ setPanels(m_libraryShown, !m_inspectorShown, m_quickHelpShown, m_toolbarShown); });
    m_commands.add("toggle-quick-help", "Show Quick Help", "?", [this]{ setPanels(m_libraryShown, m_inspectorShown, !m_quickHelpShown, m_toolbarShown); });
    m_commands.add("toggle-toolbar", "Show Toolbar", "⌃⌥T", [this]{ setPanels(m_libraryShown, m_inspectorShown, m_quickHelpShown, !m_toolbarShown); });

    /* The groove track (Logic's): any track's timing, followed by the tracks that match it */
    m_commands.add("groove-track", "Groove Track", "", [&p]{
        if (const Track *t { p.selectedTrack() })
            p.setGrooveTrack(t->groove ? 0 : t->id);
    }, [&p]{ const Track *t { p.selectedTrack() }; return t && !t->aux(); });
    setChecked("groove-track", [&p]{ const Track *t { p.selectedTrack() }; return t && t->groove; });
    m_commands.add("match-groove", "Match Groove Track", "", [&p]{
        if (const Track *t { p.selectedTrack() })
            p.setMatchGroove(t->id, !t->matchGroove);
    }, [&p]{
        const Track *t { p.selectedTrack() };
        return t && !t->aux() && !t->groove && std::any_of(p.tracks().begin(), p.tracks().end(), [](const Track &x){ return x.groove; });
    });
    setChecked("match-groove", [&p]{ const Track *t { p.selectedTrack() }; return t && t->matchGroove; });

    /* Flex (Logic's Flex Time and Flex Pitch) */
    m_commands.add("toggle-flex", "Show Flex Pitch/Time", "⌃F", [&p]{ p.setFlexView(!p.flexView()); });

    // The selected audio regions (those of the selected track if none is)
    const auto audioRegions { [&p]{
        std::vector<uint64_t> ids;

        for (const uint64_t id : p.selectedRegionIds())
            if (const Region *r { p.findRegion(id) }; r && r->source && !r->takeFolder())
                ids.push_back(id);

        return ids;
    } };

    const auto hasAudio { [audioRegions]{ return !audioRegions().empty(); } };
    m_commands.add("slice-transients", "Slice at Transient Markers", "", [&p, audioRegions]{ p.sliceAtTransients(audioRegions()); }, hasAudio);
    // Smart Tempo (Logic's region shortcut menu › Tempo)
    m_commands.add("apply-region-tempo", "Apply Region Tempo to Project Tempo", "", [this, &p, audioRegions]{
        const auto ids { audioRegions() };

        if (!ids.empty() && !p.applyRegionTempo(ids.front()))
            alert("The region has no tempo.", "Smart Tempo didn’t find a steady beat in its audio. Set its Tempo in the Region inspector.");
    }, [audioRegions]{ return audioRegions().size() == 1; });
    m_commands.add("apply-project-tempo", "Apply Project Tempo to Region", "", [&p, audioRegions]{ p.applyProjectTempoToRegions(audioRegions()); }, hasAudio);
    m_commands.add("smart-tempo-editor", "Show Smart Tempo Editor", "", [this]{
        setEditorShown(true);
        m_pianoRoll.setTab(PianoRoll::Tab::SmartTempo);
    }, hasAudio);
    m_commands.add("flex-delete-all", "Delete All Flex Markers", "", [&p, audioRegions]{
        for (const uint64_t id : audioRegions())
            p.deleteFlexMarkers(id, false);
    }, hasAudio);
    m_commands.add("flex-delete-manual", "Delete Manually Created Flex Markers", "", [&p, audioRegions]{
        for (const uint64_t id : audioRegions())
            p.deleteFlexMarkers(id, true);
    }, hasAudio);
    m_commands.add("flex-midi", "Create MIDI Track from Flex Pitch Data", "", [this, &p]{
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

    m_commands.add("flex-quantize-pitch", "Quantize Pitch", "", [editNotes]{
        editNotes("Quantize Pitch", [](FlexNote &n){ n.pitch = std::round(n.pitch + n.fine / 100.f); n.fine = 0.f; });
    }, hasAudio);
    m_commands.add("flex-reset-pitch", "Set to Original Pitch", "", [editNotes]{
        editNotes("Set to Original Pitch", [](FlexNote &n){ const bool sel { n.selected }; n = { n.start, n.end, n.detected, n.detected }; n.selected = sel; });
    }, hasAudio);

    // Varispeed (Logic's control bar): the whole project faster or slower
    m_commands.add("toggle-varispeed", "Varispeed", "", [&p]{ Varispeed v { p.varispeed() }; v.on = !v.on; p.setVarispeed(v); });
    setChecked("toggle-varispeed", [&p]{ return p.varispeed().on; });

    /* Mix: automation (like Logic's) */
    m_commands.add("toggle-automation", "Show Automation", "A", [&p]{ p.setAutoView(!p.autoView()); });

    // Mixer groups (Logic's): all of them on or off, and the Group Clutch (a channel changed alone)
    m_commands.add("groups-active", "Groups Active", "⇧G", [&p]{ p.setGroupsActive(!p.groupsActive()); });
    setChecked("groups-active", [&p]{ return p.groupsActive(); });
    m_commands.add("group-clutch", "Group Clutch", "G", [&p]{ p.groupClutch = !p.groupClutch; });
    setChecked("group-clutch", [&p]{ return p.groupClutch; });
    m_commands.add("auto-next", "Show Next Parameter with Automation", "⌃Y", [&p]{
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
    m_commands.add("auto-display-off", "Automation Display Off", "⌃⇧Y", [&p]{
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
    m_commands.add("auto-lanes-toggle", "Toggle Automation Lanes", "", [&p]{
        if (const Track *t { p.selectedTrack() })
        {
            p.setAutoView(true);
            p.setAutoSubLanesOpen(t->id, !t->autoSubLanesOpen);
        }
    }, hasTrack);
    m_commands.add("auto-lanes-used", "Show Automation Lanes with Data", "", [&p]{
        if (const Track *t { p.selectedTrack() })
        {
            p.setAutoView(true);
            p.showUsedAutoLanes(t->id);
        }
    }, [&p]{
        const Track *t { p.selectedTrack() };
        return t && std::any_of(t->automation.begin(), t->automation.end(), [](const AutoLane &l){ return !l.points.empty(); });
    });
    m_commands.add("auto-autoselect", "Autoselect Automation Parameter in Read Mode", "", [this]{
        session.settings.autoselectParameter = !session.settings.autoselectParameter;
        session.settings.save();
    });
    setChecked("auto-autoselect", [this]{ return session.settings.autoselectParameter; });
    m_commands.add("auto-delete-visible", "Delete Visible Automation on Selected Track", "⌃⌥⌫", [&p]{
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
    m_commands.add("auto-delete-all", "Delete All Automation on Selected Track", "⌃⌥⇧⌫", [&p]{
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
        m_commands.add("auto-mode-" + lower, name, "", [&p, mode]{
            if (const Track *t { p.selectedTrack() })
                p.setAutoMode(t->id, mode);
        }, hasTrack);
        setChecked("auto-mode-" + lower, [&p, mode]{ const Track *t { p.selectedTrack() }; return t && t->autoMode == mode; }, true);

        // Every track's (Logic's Set All Tracks to…, without Write)
        if (mode != AutoMode::Write)
            m_commands.add("auto-all-" + lower, name, "", [&p, mode]{ p.setAllAutoModes(mode); });
    }

    /* View */
    m_commands.add("toggle-mixer", "Show Mixer", "X", [this]{ setMixerShown(!m_mixer.visible()); });
    m_commands.add("open-mixer", "Mixer", "⌃2", [this]{ openMixerWindow(); });
    m_commands.add("toggle-tuner", "Tuner", "", [this]{ toggleTuner(); });
    setChecked("toggle-tuner", [this]{ return session.tunerShown(); });
    m_commands.add("toggle-note-pad", "Show Note Pad", "⌃⌥P", [this]{ setNotePadShown(!m_notePadShown); });

    // Catch: of the area the keyboard's commands go to (the Tracks area, or the Piano Roll)
    const auto editorFocused { [this]{ return session.focus == Session::Focus::PianoRoll && m_pianoRoll.visible(); } };
    m_commands.add("catch", "Catch Playhead Position", "`", [this, editorFocused]{
        const bool editor { editorFocused() };
        session.setCatch(editor, !(editor ? session.catchEditor : session.catchTracks));
    });
    setChecked("catch", [this, editorFocused]{ return editorFocused() ? session.catchEditor : session.catchTracks; });
    m_commands.add("link", "Link", "", [this]{ m_pianoRoll.setLink(!m_pianoRoll.link()); });
    setChecked("link", [this]{ return m_pianoRoll.link(); });

    /* Screensets: 1 … 9 recall them (a new number makes one, as the window is) */
    for (int n = 1; n <= 9; n++)
    {
        m_commands.add("screenset-" + std::to_string(n), std::to_string(n), std::to_string(n), [this, n]{ recallScreenset(n); });
        setChecked("screenset-" + std::to_string(n), [&p, n]{ return p.screenset() == n; }, true);
    }

    const auto currentSet { [&p]() -> Screenset* {
        const auto it { p.screensets().find(p.screenset()) };
        return it == p.screensets().end() ? nullptr : &it->second;
    } };

    m_commands.add("screenset-lock", "Lock", "", [this, currentSet]{
        storeScreenset();

        if (Screenset *set { currentSet() })
            set->locked = !set->locked;
    });
    setChecked("screenset-lock", [currentSet]{ const Screenset *set { currentSet() }; return set && set->locked; });
    m_commands.add("screenset-revert", "Revert to Saved", "", [this, &p]{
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
    m_commands.add("screenset-duplicate", "Duplicate…", "", [this, &p]{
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
    m_commands.add("screenset-rename", "Rename…", "", [this, &p, currentSet]{
        storeScreenset();
        const Screenset *set { currentSet() };
        askName("Rename Screenset " + std::to_string(p.screenset()), set ? set->name : ScreensetName(p.screenset()), [this, &p](const std::string &chosen){
            storeScreenset();

            if (auto it { p.screensets().find(p.screenset()) }; it != p.screensets().end())
                it->second.name = chosen.empty() ? ScreensetName(p.screenset()) : chosen;

            updateMenuBar();
        });
    });
    m_commands.add("screenset-delete", "Delete", "", [this, &p]{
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
    m_commands.add("zoom-in", "Zoom In", "⌃→", [this]{ nudgeZoom(1.25); });
    m_commands.add("zoom-out", "Zoom Out", "⌃←", [this]{ nudgeZoom(0.8); });
    m_commands.add("snap", "Snap to Grid", "⌃G", [this]{
        session.snap = !session.snap;
        session.onViewChanged.notify();
    });

    // Their titles now
    const auto shown { [this](const std::string &id, const std::string &what, std::function<bool()> visible){
        m_commands.find(id)->dynamicTitle = [what, visible]{ return (visible() ? "Hide " : "Show ") + what; };
    } };
    shown("toggle-mixer", "Mixer", [this]{ return m_mixer.visible(); });
    shown("toggle-automation", "Automation", [&p]{ return p.autoView(); });
    shown("toggle-flex", "Flex Pitch/Time", [&p]{ return p.flexView(); });
    shown("toggle-editor", "Editor", [this]{ return m_pianoRoll.visible(); });
    shown("musical-typing", "Musical Typing", [this]{ return m_typing && m_typing->mapped(); });
    shown("toggle-library", "Library", [this]{ return m_libraryShown; });
    shown("toggle-inspector", "Inspector", [this]{ return m_inspectorShown; });
    shown("toggle-quick-help", "Quick Help", [this]{ return m_quickHelpShown; });
    shown("toggle-toolbar", "Toolbar", [this]{ return m_toolbarShown; });
    shown("toggle-note-pad", "Note Pad", [this]{ return m_notePadShown; });
    m_commands.find("undo")->dynamicTitle = [&p]{ return p.canUndo() ? "Undo " + p.undoName() : std::string("Undo"); };
    m_commands.find("redo")->dynamicTitle = [&p]{ return p.canRedo() ? "Redo " + p.redoName() : std::string("Redo"); };

    // The screensets: their number and name ("3 Mixing")
    for (int n = 1; n <= 9; n++)
        m_commands.find("screenset-" + std::to_string(n))->dynamicTitle = [&p, n]{
            const auto &sets { p.screensets() };
            const auto it { sets.find(n) };
            return it == sets.end() ? std::to_string(n) : std::to_string(n) + "  " + (it->second.locked ? "• " : "") + it->second.name;
        };

    m_commands.onAboutToRun.subscribe(this, [this](const std::string &){ session.onEndEditing.notify(); });
    m_commands.onRun.subscribe(this, [this](const std::string &){ updateToolbar(); });
}

void MainWindow::buildMenuBar()
{
    auto &p { session.project };

    // Made each time it opens: the list may have changed in another instance
    m_commands.addList("recent", [this]{
        std::vector<MCommands::Item> items;
        const auto paths { RecentProjects::Get() };

        for (const fs::path &path : paths)
        {
            // The name, and where it is when another listed project has the same name
            std::string title { path.stem().string() };

            if (std::count_if(paths.begin(), paths.end(), [&](const fs::path &p){ return p.stem() == path.stem(); }) > 1)
                title += " — " + path.parent_path().filename().string();

            items.push_back({ .title = title, .run = [this, path]{ later([this, path]{ confirmDiscard([this, path]{ openProject(path); }); }); } });
        }

        if (!paths.empty())
            items.emplace_back(); // A divider

        items.push_back({ .title = "Clear Menu", .run = []{ RecentProjects::Clear(); }, .enabled = !paths.empty() });
        return items;
    });

    // The last one is the Screenset menu: its title is the number of the screenset shown (Logic's)
    m_commands.setMenuBar({
        { "File", { "new", "open", ">Open Recent", "@recent", "<", "-", "save", "save-as", "-", "import", "import-midi", "bounce", "-", "project-settings", "-", "close" } },
        { "Edit", { "undo", "redo", "undo-history", "delete-undo-history", "-", "cut", "copy", "paste", "delete", "select-all", "-", "split", "join", "repeat", "loop", "mute-regions", "-", "tool-menu", "-",
                    "quantize", "transpose-up", "transpose-down", "octave-up", "octave-down", "-",
                    "toggle-flex", ">Flex", "slice-transients", "flex-delete-all", "flex-delete-manual", "-", "flex-quantize-pitch", "flex-reset-pitch", "-", "flex-midi", "<",
                    ">Tempo", "apply-region-tempo", "apply-project-tempo", "smart-tempo-editor", "<" } },
        { "Track", { "new-track", "new-audio-track", "new-instrument-track", "new-drummer-track", "duplicate-track", "duplicate-track-content", "-", "rename-track", "track-color", "track-icon", "delete-track", "-",
                     "create-stack", "create-folder-stack", "create-summing-stack", "flatten-stack", "toggle-stack", "-", "mute", "solo", "-",
                     "groove-track", "match-groove", "-",
                     ">Global Tracks", "global-tracks", "global-arrangement", "global-marker", "global-signature", "global-tempo", "<", "add-section", "-",
                     "track-plugin", "-", "track-up", "track-down" } },
        { "Navigate", { "play", "return", "rewind", "forward", "-", "create-marker", "previous-marker", "next-marker", "-",
                        "cycle", "cycle-regions", "-", "toggle-varispeed" } },
        { "Record", { "record", "-", "metronome", "count-in", ">Count-in Length", "count-in-1", "count-in-2", "count-in-3", "count-in-4", "<", "metronome-settings", "-",
                      ">Overlapping MIDI Recordings", "midi-overlap-merge", "midi-overlap-tracks", "midi-overlap-tracks-mute", "midi-overlap-replace", "<", "-",
                      "record-enable", "input-monitoring", "-", "recording-settings", "audio-settings", "midi-settings" } },
        { "Mix", { "toggle-automation", "auto-next", "-", ">Automation Mode", "auto-mode-off", "auto-mode-read", "auto-mode-touch", "auto-mode-latch", "auto-mode-write", "<",
                   ">Set All Tracks to", "auto-all-off", "auto-all-read", "auto-all-touch", "auto-all-latch", "<", "-", "auto-display-off", "auto-lanes-toggle", "auto-lanes-used",
                   "auto-autoselect", "-", "auto-delete-visible", "auto-delete-all", "-", "automation-settings", "-", "groups-active", "group-clutch" } },
        { "View", { "toggle-library", "toggle-inspector", "toggle-quick-help", "toggle-toolbar", "toggle-note-pad", "-", "toggle-mixer", "toggle-editor", "toggle-automation", "show-plugins", "musical-typing", "-",
                    "zoom-in", "zoom-out", "-", "snap", "catch", "link" } },
        { "Window", { "open-mixer", "toggle-tuner" } },
        { "1", { "screenset-1", "screenset-2", "screenset-3", "screenset-4", "screenset-5", "screenset-6", "screenset-7", "screenset-8", "screenset-9", "-",
                 "screenset-duplicate", "screenset-rename", "screenset-delete", "-", "screenset-lock", "screenset-revert" }, [&p]{ return std::to_string(p.screenset()); } } });

    MApp::Get()->setAbout(MAboutWindow::Info {
        .name = "Levels Pro",
        .version = APP_VERSION,
        .description = "A digital audio workstation: record, edit and mix audio and software instruments, with plug-ins, automation and everything a song needs.",
        .details = {
            { "Developer", "Eduardo Hopperdietzel" },
            { "Contact", "ehopperdietzel@gmail.com", "mailto:ehopperdietzel@gmail.com" },
            { "Source Code", "github.com/CuarzoSoftware/Levels-Pro", "https://github.com/CuarzoSoftware/Levels-Pro" },
            { "Report a Bug", "Issues on GitHub", "https://github.com/CuarzoSoftware/Levels-Pro/issues" },
            { "License", "GNU LGPL 2.1", "https://github.com/CuarzoSoftware/Levels-Pro/blob/main/LICENSE" },
            { "Part of", "Cuarzo Desktop", "https://github.com/CuarzoSoftware/Cuarzo" } },
        .copyright = "Copyright © 2020–2026 Eduardo Hopperdietzel",
        .icon = "org.cuarzo.LevelsPro" });

    if (auto heaven { MApp::Get()->heaven() })
        heaven->onSettings.subscribe(this, [this, heaven]{ later([this, token { heaven->activationToken() }]{ activate(token); openSettings(SettingsView::Pane::Audio); }); });

    MApp::Get()->setQuitHandler([this]{ close(); });
    m_commands.activate();
    updateToolbar();
}

void MainWindow::updateMenuBar()
{
    updateToolbar();
    m_commands.update();
}

bool MainWindow::command(const std::string &id)
{
    return m_commands.run(id);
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

    const bool ctrl { AKCanvas::Ctrl() }, shift { AKCanvas::Shift() }, alt { AKCanvas::Alt() };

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

    m_commands.handleKey(e);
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

        items.push_back({ m_commands.title(id), [this, id]{ command(id); }, m_commands.enabled(id), m_commands.checked(id) });
    }

    return items;
}

void MainWindow::showMenu(const std::vector<std::string> &ids, const CZInputEvent *event)
{
    showItems(commandItems(ids), event);
}

/* ------------------------------------------- Window -------------------------------------------- */

bool MainWindow::beginMenu() noexcept
{
    // What opened it pressed again: the press only closes it. Menus at the pointer always open
    if (!m_menuGuard.open(session.menuBelow))
    {
        session.menuBelow.setEmpty();
        return false;
    }

    m_menu.clear();
    m_menu.onKey = std::exchange(m_menuKeys, {});
    return true;
}

void MainWindow::showItems(const std::vector<MenuItem> &items, const CZInputEvent *event)
{
    if (!beginMenu())
        return;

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
    openMenu(event);
}

void MainWindow::openMenu(const CZInputEvent *event)
{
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
    const bool inMixer { m_mixerWindow && m_mixerWindow->mapped() &&
                         m_menuInMixer.value_or(AKApp::Get()->pointer().focus() == &m_mixerWindow->scene()) };
    m_menuInMixer.reset();
    m_lastMenuRect = rect;
    m_lastMenuInMixer = inMixer;

    if (inMixer)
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

void MainWindow::reopenWhereLast() noexcept
{
    if (m_lastMenuRect.isEmpty())
        return;

    session.menuBelow = m_lastMenuRect;
    m_menuInMixer = m_lastMenuInMixer;
    m_menuGuard.forget();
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
    later([this, title, name, then]{ prompt(title, "", "Name", name, "OK", then); });
}

void MainWindow::updateToolbar()
{
    if (!m_toolbarShown)
        return;

    m_toolbar.update([this](const std::string &id){
        return m_commands.enabled(id);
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
    tell(title, message);
}

void MainWindow::confirmDiscard(std::function<void()> then)
{
    if (!session.project.dirty())
    {
        then();
        return;
    }

    // The buttons only schedule: what they do may replace this very dialog
    auto d { std::make_unique<MDialog>("Do you want to save the changes made to “" + session.project.name() + "”?",
                                         "Your changes will be lost if you don’t save them.") };
    d->addButton("Don’t Save", MDialog::Role::Normal, [this, then]{ later(then); return true; });
    d->addButton("Cancel", MDialog::Role::Cancel);
    d->addButton("Save", MDialog::Role::Default, [this, then]{ later([this, then]{ save(then); }); return true; });
    showDialog(std::move(d));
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

void MainWindow::newProject(const NewProjectChoice &choice)
{
    const ProjectTemplate *t { choice.projectTemplate };

    // Its CLAP instruments: once the plug-ins are known (scanned when the app starts)
    if (m_scanning && t && std::any_of(t->tracks.begin(), t->tracks.end(), [](const TemplateTrack &track){ return !track.clap.empty(); }))
    {
        m_status = "Looking for plug-ins…";
        m_pendingNewProject = choice;
        return;
    }

    session.stop();
    session.locate(0);

    ProjectState state;
    state.tempo = choice.tempo;
    state.sigNum = choice.sigNum;
    state.sigDen = choice.sigDen;
    state.keyRoot = choice.keyRoot;
    state.keyMinor = choice.keyMinor;
    session.project.reset(std::move(state), {});

    // The template's tracks, top to bottom: each one at the end, none selected (else the next one
    // would go in the stack of the one selected, e.g. the Drummer's)
    auto &p { session.project };

    if (t)
        for (const TemplateTrack &track : t->tracks)
        {
            p.selectTrack(0);

            if (track.kind == TemplateTrack::Kind::Drummer)
            {
                makeDrummer(0, track.patch);
                continue;
            }

            const bool instrument { track.kind == TemplateTrack::Kind::Instrument };
            const uint64_t id { p.addTrack(track.name, instrument ? Track::Kind::Instrument : Track::Kind::Audio, track.patch).id };

            // Its CLAP instrument, if installed (else the built-in patch stays)
            const auto clap { std::find_if(m_plugins.begin(), m_plugins.end(), [&track](const PluginInfo &info){ return info.id == track.clap; }) };

            if (!instrument || track.clap.empty() || clap == m_plugins.end())
                continue;

            std::string error;

            if (!p.setClapInstrument(id, *clap, error))
                continue;

            if (!track.name.empty())
                p.renameTrack(id, track.name);

            if (const Track *made { p.track(id) }; made && made->instrument.instance && !track.state.empty())
                made->instrument.instance->loadState(std::vector<uint8_t>(track.state.begin(), track.state.end()));
        }

    p.selectTrack(p.state().tracks.empty() ? 0 : p.state().tracks.front().id);

    // Made, not changed: nothing to undo nor to save yet. Its stacks (the Drummer's) closed: the
    // whole song in view
    if (!p.state().tracks.empty())
    {
        ProjectState made { p.state() };

        for (Track &track : made.tracks)
            track.stackOpen = false;

        p.reset(std::move(made), {});
    }

    session.setScroll(0.0, 0.0);
    showCurrentScreenset();
    updateTitle();

    // Empty Project: what its first tracks are, like Logic
    if (!t || t->tracks.empty())
        later([this]{ openNewTrackDialog(); });
}

void MainWindow::showWindow()
{
    if (mapped())
        activate();
    else
        setMapped(true);
}

void MainWindow::showProjectChooser(ProjectChooser::Section section)
{
    if (!m_projectChooser)
    {
        m_projectChooser = std::make_unique<ProjectChooser>();

        // Chosen: the project open now is replaced (its changes asked about first)
        m_projectChooser->onNew = [this](const NewProjectChoice &choice){
            later([this, choice]{
                confirmDiscard([this, choice]{
                    m_projectChooser->finish();
                    showWindow();
                    newProject(choice);
                });
            });
        };
        m_projectChooser->onOpen = [this](const fs::path &path){
            later([this, path]{
                confirmDiscard([this, path]{
                    m_projectChooser->finish();
                    showWindow();
                    openProject(path);
                });
            });
        };
        m_projectChooser->onOpenOther = [this]{
            m_fileChooser.open(m_projectChooser.get(), { .title = "Open Project", .acceptLabel = "Open", .filters = ProjectFilters }, [this](const std::vector<fs::path> &files, size_t){
                if (!files.empty() && m_projectChooser->onOpen)
                    m_projectChooser->onOpen(files.front());
            });
        };

        // Cancelled at startup: nothing to show, the app quits
        m_projectChooser->onCancel = [this]{
            if (!mapped())
                later([]{ if (auto app { MApp::Get() }) app->exit(); });
        };
    }

    m_projectChooser->setParentToplevel(mapped() ? this : nullptr);
    m_projectChooser->open(section);
}

void MainWindow::chooseProject()
{
    m_fileChooser.open(this, { .title = "Open Project", .acceptLabel = "Open", .filters = ProjectFilters }, [this](const std::vector<fs::path> &files, size_t){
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

void MainWindow::handle(const MAppRequest &request)
{
    std::vector<fs::path> audio;
    std::error_code ec;

    // Launched without files: the Project Chooser while there's no project shown, else this window
    if (request.files.empty())
    {
        if (mapped())
            activate(request.activationToken);
        else
            showProjectChooser();

        return;
    }

    // Files to open: this window, instead of the Project Chooser
    if (m_projectChooser)
        m_projectChooser->finish();

    if (mapped())
        activate(request.activationToken);
    else
        setMapped(true);

    for (const std::string &file : request.files)
    {
        const fs::path path { file };

        // A project file, or a project folder: just that one
        if (path.extension() == Project::Extension || fs::is_directory(path, ec))
        {
            // Already open: nothing to do
            if (const fs::path project { Project::ResolveProjectPath(path) }; !project.empty() && !session.project.path().empty() &&
                fs::equivalent(project, session.project.path(), ec))
                return;

            confirmDiscard([this, path]{ openProject(path); });
            return;
        }

        audio.emplace_back(path);
    }

    importMidiFiles(audio, 0);

    if (!audio.empty())
        importFiles(audio, 0, 0);
}

void MainWindow::addRecent(const fs::path &path)
{
    RecentProjects::Add(path);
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
    m_fileChooser.save(this, { .title = "Save Project", .acceptLabel = "Save", .filters = ProjectFilters, .name = session.project.name() }, [this, then](const std::vector<fs::path> &files, size_t){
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
    m_fileChooser.open(this, { .title = "Import Audio File", .acceptLabel = "Import", .filters = AudioFilters, .multiple = true }, [this](const std::vector<fs::path> &files, size_t){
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
    m_fileChooser.open(this, { .title = "Import MIDI File", .acceptLabel = "Import", .filters = MidiFilters, .multiple = true }, [this](const std::vector<fs::path> &files, size_t){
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

    m_fileChooser.save(this, { .title = "Bounce", .acceptLabel = "Save", .filters = { { "WAVE Audio", { "*.wav" }, {} } }, .folder = p.path().empty() ? fs::path() : p.path().parent_path() / Project::BouncesFolder, .name = p.name() + ".wav" }, [this, start, end](const std::vector<fs::path> &files, size_t){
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
    }); // The project's Bounces folder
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

        // A template chosen meanwhile, with CLAP instruments
        if (m_pendingNewProject)
            newProject(*std::exchange(m_pendingNewProject, std::nullopt));
    });
}

// For the plug-in menu's search (names compared without case, the query without the spaces around it)
static std::string Lowercase(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c){ return char(std::tolower(c)); });
    return text;
}

static std::string Trim(const std::string &text)
{
    const size_t begin { text.find_first_not_of(" \t") };
    return begin == std::string::npos ? std::string() : text.substr(begin, text.find_last_not_of(" \t") - begin + 1);
}

void MainWindow::pickPlugin(uint64_t trackId, uint64_t replaceSlot, size_t index, const CZInputEvent *event)
{
    if (!session.project.plugins(trackId) || !beginMenu())
        return;

    // Added (or put in place of replaceSlot) and its window opened
    const auto pick { [this, trackId, replaceSlot, index](const PluginInfo &info){
        later([this, trackId, replaceSlot, index, info]{
            std::string error;
            const uint64_t slot { replaceSlot ? session.project.replacePlugin(trackId, replaceSlot, info, error)
                                              : session.project.addPlugin(trackId, info, error, index) };

            if (!slot)
                alert("“" + info.name + "” couldn’t be loaded.", error);
            else
                openPluginWindow(trackId, slot);
        });
    } };

    // Each once (the same plug-in may be installed in more than one folder)
    std::vector<const PluginInfo*> effects;
    std::set<std::string> ids;

    for (const PluginInfo &p : m_plugins)
        if (p.effect() && ids.insert(p.id).second)
            effects.push_back(&p);

    std::sort(effects.begin(), effects.end(), [](const PluginInfo *a, const PluginInfo *b){
        return Lowercase(a->name) < Lowercase(b->name);
    });

    if (effects.empty())
    {
        m_menu.addAction(m_scanning ? "Looking for plug-ins…" : "No CLAP audio effects are installed", {}, false);
        openMenu(event);
        return;
    }

    m_menu.addSearchField("Search Plug-ins");

    // What's typed: the matches by name or vendor, in a submenu beside the field
    std::vector<PluginInfo> all;

    for (const PluginInfo *p : effects)
        all.push_back(*p);

    m_menu.setSearchResults([pick, all = std::move(all)](MMenu &results, const std::string &text){
        const std::string query { Lowercase(Trim(text)) };

        if (query.empty())
            return;

        size_t matches { 0 };

        for (const PluginInfo &info : all)
            if (Lowercase(info.name).find(query) != std::string::npos || Lowercase(info.vendor).find(query) != std::string::npos)
            {
                results.addAction(info.name, [pick, info]{ pick(info); }).setShortcut(info.vendor);
                matches++;
            }

        // Still shown, saying so
        if (!matches)
            results.addAction("No Plug-in Matches", {}, false);
    });

    // By type (Logic's groups), then all of them by vendor in one submenu (like Logic's "Audio Units")
    for (const std::string &category : PluginInfo::Categories())
    {
        MMenu *menu { nullptr };

        for (const PluginInfo *p : effects)
        {
            if (p->category() != category)
                continue;

            if (!menu)
                menu = &m_menu.addMenu(category);

            menu->addAction(p->name, [pick, info = *p]{ pick(info); });
        }
    }

    std::map<std::string, std::vector<const PluginInfo*>> vendors;

    for (const PluginInfo *p : effects)
        vendors[p->vendor.empty() ? "Unknown Vendor" : p->vendor].push_back(p);

    m_menu.addDivider();
    MMenu &byVendor { m_menu.addMenu("Vendors") };

    for (const auto &[vendor, list] : vendors)
    {
        MMenu &menu { byVendor.addMenu(vendor) };

        for (const PluginInfo *p : list)
            menu.addAction(p->name, [pick, info = *p]{ pick(info); });
    }

    openMenu(event);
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

        if (auto path { MFileChooser::UriToPath(line) }; !path.empty())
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
