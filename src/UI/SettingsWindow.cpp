#include <UI/SettingsWindow.h>
#include <UI/QuickHelp.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace CZ;

namespace LV
{

using RB = Settings::RightButton;
using Move = Settings::MoveAutomation;

static const char *MidiOverlapName(MidiOverlap overlap) noexcept
{
    switch (overlap)
    {
    case MidiOverlap::CreateTracks: return "Create Tracks";
    case MidiOverlap::CreateTracksAndMute: return "Create Tracks and Mute";
    case MidiOverlap::Replace: return "Replace";
    default: return "Merge";
    }
}

static const char *AutoModeTitle(AutoMode mode)
{
    return mode == AutoMode::Read ? "Read" : mode == AutoMode::Latch ? "Latch" : "Touch";
}

static std::string SnapGridTitle(int note, bool triplet)
{
    if (note <= 0)
        return "Automatic";

    if (note == 1)
        return "Bar";

    return "1/" + std::to_string(note) + (triplet ? " T" : "");
}

static const char *RightButtonTitle(Settings::RightButton b)
{
    using RB = Settings::RightButton;
    return b == RB::Tool ? "Is Assignable to a Tool" : b == RB::ToolMenu ? "Opens Tool Menu" :
           b == RB::ToolAndShortcutMenu ? "Opens Tool and Shortcut Menu" : "Opens Shortcut Menu";
}

static const char *RightButtonNote(RB button) noexcept
{
    switch (button)
    {
    case RB::Tool: return "A right-click in the Tracks area uses the Right-click tool, chosen in the third Tool menu of the Tracks area's bar.";
    case RB::ToolMenu: return "A right-click in the Tracks area opens the Tool menu at the pointer: the tool chosen becomes the Left-click tool.";
    case RB::ToolAndShortcutMenu: return "A right-click in the Tracks area opens the Tool menu and, below it, the shortcut menu of what's under the pointer.";
    default: return "A right-click opens the shortcut menu of what's under the pointer.";
    }
}

SettingsView::SettingsView(Session &session, AKNode *parent) noexcept :
    AKContainer(YGFlexDirectionColumn, false, parent),
    m_session(session),
    m_bar({ { "General", Forms::Glyph::Switch }, { "Audio", Forms::Glyph::Speaker }, { "Recording", Forms::Glyph::Record },
            { "MIDI", Forms::Glyph::MidiPlug }, { "Automation", Forms::Glyph::Automation } }, this)
{
    layout().setFlex(1.f);
    QuickHelp::Set(this, "Settings", "General: what the right mouse button does in the Tracks area, and when Catch turns on. Audio: the devices Levels Pro plays and records through, and how inputs are monitored. Recording: the files recordings are saved as, the count-in, and what recording over audio does (take folders). MIDI: the keyboards and controllers that play the selected track. Automation: what happens to track automation when regions move, how points snap, and what Touch, Latch and Write record.");

    m_barLine.layout().setHeight(1.f);
    m_barLine.layout().setFlexShrink(0.f);
    m_bar.onSelect = [this](size_t index){ select(Pane(index), m_tab); };
    setupGeneral();
    setupAudio();
    setupRecording();
    setupAutomation();

    m_midiBox.layout().setFlexDirection(YGFlexDirectionColumn);
    m_midiBox.layout().setPadding(YGEdgeAll, 10.f);
    m_midiBox.layout().setGap(YGGutterRow, 10.f);
    m_midiBox.layout().setFlexShrink(0.f);
    m_midiEmpty.layout().setAlignSelf(YGAlignCenter);
}

/* --------------------------------------------- Panes ------------------------------------------- */

void SettingsView::setupGeneral() noexcept
{
    std::vector<Forms::Choice<RB>> buttons;

    for (const RB b : { RB::Tool, RB::ToolMenu, RB::ShortcutMenu, RB::ToolAndShortcutMenu })
        buttons.push_back({ RightButtonTitle(b), b });

    m_rightButton.setChoices(buttons, RB::ShortcutMenu);
    m_rightButton.onChoice = [this](RB b){ m_session.settings.rightButton = b; save(); m_session.onSettingsChanged.notify(); };
    m_rightButtonNote.layout().setFlex(1.f);
    m_catchTitle.layout().setMargin(YGEdgeTop, 8.f);
    m_catchPlay.onToggled.subscribe(this, [this](bool on){ m_session.settings.catchOnPlay = on; save(); m_session.onSettingsChanged.notify(); });
    m_catchMove.onToggled.subscribe(this, [this](bool on){ m_session.settings.catchOnMove = on; save(); m_session.onSettingsChanged.notify(); });
}

void SettingsView::setupAudio() noexcept
{
    m_tabs.layout().setWidth(180.f);
    m_tabs.layout().setAlignSelf(YGAlignCenter);
    m_tabs.onSelected.subscribe(this, [this](size_t index){ select(m_pane, Tab(index)); });

    m_output.onChoice = [this](const std::string &name){ m_audio.output = name; update(); };
    m_input.onChoice = [this](const std::string &name){ m_audio.input = name; update(); };
    std::vector<Forms::Choice<int>> sizes;

    for (const int size : Settings::BufferSizes)
        sizes.push_back({ std::to_string(size), size });

    m_buffer.setChoices(sizes, 0);
    m_buffer.onChoice = [this](int size){ m_audio.bufferSize = size; update(); };

    // Recording Delay: a slider centered on 0
    m_delaySlider.setStyle(AKSlider::Style::Linear);
    m_delaySlider.setFillOrigin(0.5f);
    m_delaySlider.setTicks({ 0.5f });
    m_delaySlider.setDefaultValue(0.5f);
    m_delaySlider.layout().setWidth(170.f);
    m_delaySlider.layout().setHeight(16.f);
    m_delaySlider.onValueChanged.subscribe(this, [this](float t){
        m_delay = int(std::lround(t * float(2 * MaxDelay))) - MaxDelay;
        update();
    });
    m_delayField.setStep(1, 10);
    m_delayField.setDefaultValue(0);
    m_delayField.onValueChanged.subscribe(this, [this](double v){ m_delay = int(v); update(); });
    m_delayField.onSubmit.subscribe(this, [this]{ apply(); });
    m_delayNote.layout().setFlex(1.f);

    m_software.onToggled.subscribe(this, [this](bool on){ m_session.settings.softwareMonitoring = on; m_session.applySettings(); update(); });
    m_focused.onToggled.subscribe(this, [this](bool on){ m_session.settings.focusedMonitoring = on; m_session.applySettings(); update(); });
    m_softwareNote.layout().setFlex(1.f);

    m_footerLine.layout().setHeight(1.f);
    m_footerLine.layout().setFlexShrink(0.f);
    m_footer.layout().setPadding(YGEdgeAll, 14.f);
    m_footer.layout().setJustifyContent(YGJustifyFlexEnd);
    m_footer.layout().setFlexShrink(0.f);
    m_apply.onClick.subscribe(this, [this](const CZPointerButtonEvent &){ apply(); });
}

void SettingsView::setupRecording() noexcept
{
    m_fileType.setChoices({ { "AIFF", Settings::FileType::Aiff }, { "WAVE", Settings::FileType::Wave } }, Settings::FileType::Wave);
    m_fileType.onChoice = [this](Settings::FileType type){ m_session.settings.fileType = type; save(); };
    m_bitDepth.setChoices({ { "16-bit", WavFormat::PCM16 }, { "24-bit", WavFormat::PCM24 }, { "32-bit Float", WavFormat::Float32 } }, WavFormat::PCM24);
    m_bitDepth.onChoice = [this](WavFormat depth){ m_session.settings.bitDepth = depth; save(); };

    for (Forms::Label *title : { &m_countInTitle, &m_overlapTitle, &m_midiOverlapTitle })
        title->layout().setMargin(YGEdgeTop, 8.f);

    m_countIn.onToggled.subscribe(this, [this](bool){ m_session.toggleCountIn(); update(); });
    std::vector<Forms::Choice<int>> bars;

    for (int n = 1; n <= 6; n++)
        bars.push_back({ std::to_string(n) + (n == 1 ? " Bar" : " Bars"), n });

    m_countInBars.setChoices(bars, 1);
    m_countInBars.onChoice = [this](int n){ m_session.setCountInBars(n); update(); };
    m_overlap.setChoices({ { "Create Take Folders", true }, { "Replace", false } }, true);
    m_overlap.onChoice = [this](bool folders){ m_session.settings.takeFolders = folders; save(); };
    std::vector<Forms::Choice<MidiOverlap>> overlaps;

    for (const MidiOverlap overlap : { MidiOverlap::Merge, MidiOverlap::CreateTracks, MidiOverlap::CreateTracksAndMute, MidiOverlap::Replace })
        overlaps.push_back({ MidiOverlapName(overlap), overlap });

    m_midiOverlap.setChoices(overlaps, MidiOverlap::Merge);
    m_midiOverlap.onChoice = [this](MidiOverlap overlap){ m_session.settings.midiOverlap = overlap; save(); };
}

void SettingsView::setupAutomation() noexcept
{
    const auto toggles { [this](Forms::CheckBox &box, bool Settings::*field) {
        box.onToggled.subscribe(this, [this, field](bool on){ m_session.settings.*field = on; save(); });
    } };

    m_move.setChoices({ { "Never", Move::Never }, { "Always", Move::Always }, { "Ask", Move::Ask } }, Move::Ask);
    m_move.onChoice = [this](Move move){ m_session.settings.moveAutomation = move; save(); };
    toggles(m_trails, &Settings::automationTrails);
    toggles(m_snap, &Settings::snapAutomation);

    // Like Logic's Snap Automation submenu: the zoom's grid, a bar, note values, then triplets
    std::vector<Forms::Choice<std::pair<int, bool>>> grids { { SnapGridTitle(0, false), { 0, false } }, { SnapGridTitle(1, false), { 1, false } } };

    for (const bool triplet : { false, true })
        for (const int note : { 2, 4, 8, 16, 32, 64 })
            grids.push_back({ SnapGridTitle(note, triplet), { note, triplet }, true, triplet && note == 2 });

    m_snapGrid.setChoices(grids, { 0, false });
    m_snapGrid.onChoice = [this](const std::pair<int, bool> &grid){
        m_session.settings.snapAutomationNote = grid.first;
        m_session.settings.snapAutomationTriplet = grid.second;
        save();
    };

    m_offset.setStep(1, 10);
    m_offset.setDefaultValue(0);
    m_offset.onValueChanged.subscribe(this, [this](double v){ m_session.settings.snapAutomationOffset = int(v); save(); });
    m_ramp.setStep(10, 100);
    m_ramp.setDefaultValue(200);
    m_ramp.onValueChanged.subscribe(this, [this](double v){ m_session.settings.automationRampMs = int(v); save(); });

    std::vector<Forms::Choice<AutoMode>> modes;

    for (const AutoMode mode : { AutoMode::Read, AutoMode::Touch, AutoMode::Latch })
        modes.push_back({ AutoModeTitle(mode), mode });

    m_writeTo.setChoices(modes, AutoMode::Touch);
    m_writeTo.onChoice = [this](AutoMode mode){ m_session.settings.writeModeChangesTo = mode; save(); };

    m_writeRow.layout().setAlignItems(YGAlignFlexStart);
    m_writeRow.controls.layout().setAlignItems(YGAlignFlexStart);
    m_writeRow.controls.layout().setGap(YGGutterColumn, 28.f);
    m_writeLeft.layout().setGap(YGGutterRow, 8.f);
    m_writeRight.layout().setGap(YGGutterRow, 8.f);
    toggles(m_writeVolume, &Settings::writeVolume);
    toggles(m_writePan, &Settings::writePan);
    toggles(m_writeMute, &Settings::writeMute);
    toggles(m_writeSend, &Settings::writeSend);
    toggles(m_writePlugin, &Settings::writePlugin);
}

/* --------------------------------------------- State ------------------------------------------- */

void SettingsView::show(Pane pane) noexcept
{
    m_devices = Engine::Devices();
    m_audio = m_session.settings.audio;
    m_delay = m_session.settings.recordingDelay;
    m_midiSerial = ~0u;
    listDevices();
    refreshMidi();
    select(pane, m_tab);
}

void SettingsView::select(Pane pane, Tab tab) noexcept
{
    static constexpr const char *Titles[] { "General", "Audio", "Recording", "MIDI", "Automation" };
    m_pane = pane;
    m_tab = tab;
    m_bar.select(size_t(pane));
    m_tabs.setSelectedIndex(size_t(tab));
    m_general.setVisible(pane == Pane::General);
    m_audioPane.setVisible(pane == Pane::Audio);
    m_recording.setVisible(pane == Pane::Recording);
    m_midi.setVisible(pane == Pane::Midi);
    m_automation.setVisible(pane == Pane::Automation);

    const bool devices { tab == Tab::Devices };

    for (AKNode *row : std::initializer_list<AKNode*> { &m_outputRow, &m_inputRow, &m_bufferRow, &m_latencyRow, &m_delayRow, &m_delayNoteRow })
        row->setVisible(devices);

    for (AKNode *row : std::initializer_list<AKNode*> { &m_softwareRow, &m_focusedRow, &m_softwareNoteRow })
        row->setVisible(!devices);

    m_footerLine.setVisible(pane == Pane::Audio && devices);
    m_footer.setVisible(pane == Pane::Audio && devices);

    if (onTitle)
        onTitle(Titles[size_t(pane)]);

    update();
}

void SettingsView::save() noexcept
{
    m_session.settings.save();
    update();
}

void SettingsView::update() noexcept
{
    const Settings &st { m_session.settings };
    m_rightButton.setCurrent(st.rightButton);
    m_rightButtonNote.setText(RightButtonNote(st.rightButton));
    m_catchPlay.setChecked(st.catchOnPlay);
    m_catchMove.setChecked(st.catchOnMove);

    m_output.setCurrent(m_audio.output);
    m_input.setCurrent(m_audio.input);
    m_buffer.setCurrent(m_audio.bufferSize);
    m_delaySlider.setValue(float(m_delay + MaxDelay) / float(2 * MaxDelay));
    m_delayField.setValue(m_delay);
    m_apply.setEnabled(dirty());
    refreshLatency();
    m_software.setChecked(st.softwareMonitoring);
    m_focused.setChecked(st.focusedMonitoring);
    m_focused.setEnabled(st.softwareMonitoring);

    m_fileType.setCurrent(st.fileType);
    m_bitDepth.setCurrent(st.bitDepth);
    m_countIn.setChecked(st.countIn);
    m_countInBars.setCurrent(st.countInBars);
    m_countInBars.setEnabled(st.countIn);
    m_overlap.setCurrent(st.takeFolders);
    m_midiOverlap.setCurrent(st.midiOverlap);

    m_move.setCurrent(st.moveAutomation);
    m_trails.setChecked(st.automationTrails);
    m_trails.setEnabled(st.moveAutomation != Move::Never);
    m_snap.setChecked(st.snapAutomation);
    m_snapGrid.setCurrent({ st.snapAutomationNote, st.snapAutomationNote > 1 && st.snapAutomationTriplet });
    m_snapGrid.setEnabled(st.snapAutomation);
    m_offset.setValue(st.snapAutomationOffset);
    m_offset.setEnabled(st.snapAutomation);
    m_offsetUnit.setTextColor(st.snapAutomation ? Theme::Text : Theme::GlyphDisabled);
    m_ramp.setValue(st.automationRampMs);
    m_writeTo.setCurrent(st.writeModeChangesTo);
    m_writeVolume.setChecked(st.writeVolume);
    m_writePan.setChecked(st.writePan);
    m_writeMute.setChecked(st.writeMute);
    m_writeSend.setChecked(st.writeSend);
    m_writePlugin.setChecked(st.writePlugin);
}

void SettingsView::refreshLatency() noexcept
{
    m_latency.setText(latencyText());
}

void SettingsView::refreshMidi() noexcept
{
    const uint32_t serial { m_session.midi.serial() };

    if (serial == m_midiSerial)
        return;

    m_midiSerial = serial;
    m_midiSources = m_session.midi.sources();

    // Those saved as disabled stay listed while unplugged, to be enabled again
    for (const std::string &name : m_session.settings.midiDisabled)
        if (std::none_of(m_midiSources.begin(), m_midiSources.end(), [&name](const MidiInput::Source &src){ return src.name == name; }))
            m_midiSources.push_back({ name, false });

    m_midiInputs.clear();
    m_midiEmpty.setVisible(m_midiSources.empty());

    for (const MidiInput::Source &src : m_midiSources)
    {
        auto &box { m_midiInputs.emplace_back(std::make_unique<Forms::CheckBox>(src.name, &m_midiBox)) };
        box->setChecked(src.enabled);
        box->onToggled.subscribe(this, [this, name = src.name](bool on){
            if (on)
                m_session.settings.midiDisabled.erase(name);
            else
                m_session.settings.midiDisabled.insert(name);

            m_session.applySettings(); // Saves them and links or unlinks the input
        });
    }
}

void SettingsView::listDevices() noexcept
{
    for (const bool output : { true, false })
    {
        const std::string &current { output ? m_audio.output : m_audio.input };
        const auto &list { output ? m_devices.outputs : m_devices.inputs };
        std::vector<Forms::Choice<std::string>> choices { { deviceName({}, output), {} } };

        for (const AudioDevice &d : list)
            choices.push_back({ d.description, d.name, true, &d == &list.front() });

        // A device saved but not connected now stays listed
        if (!current.empty() && std::none_of(list.begin(), list.end(), [&current](const AudioDevice &d){ return d.name == current; }))
            choices.push_back({ deviceName(current, output), current, false });

        (output ? m_output : m_input).setChoices(choices, current);
    }
}

bool SettingsView::dirty() const noexcept
{
    const Settings &s { m_session.settings };
    return m_audio.output != s.audio.output || m_audio.input != s.audio.input || m_audio.bufferSize != s.audio.bufferSize ||
           m_delay != s.recordingDelay;
}

void SettingsView::apply() noexcept
{
    m_delayField.commit();

    if (!dirty())
        return;

    m_session.settings.audio = m_audio;
    m_session.settings.recordingDelay = m_delay;
    m_session.applySettings();
    update();
}

std::string SettingsView::deviceName(const std::string &name, bool output) const
{
    const auto &list { output ? m_devices.outputs : m_devices.inputs };
    const std::string &def { output ? m_devices.defaultOutput : m_devices.defaultInput };

    const auto describe { [&list](const std::string &n) -> std::string {
        for (const AudioDevice &d : list)
            if (d.name == n)
                return d.description;

        return {};
    } };

    if (name.empty())
    {
        const std::string d { describe(def) };
        return d.empty() ? "System Default" : "System Default (" + d + ")";
    }

    const std::string d { describe(name) };
    return d.empty() ? name + " (not connected)" : d;
}

std::string SettingsView::latencyText() const
{
    // Measured when the engine runs with what's shown; otherwise a buffer being played and one
    // being made each way
    const Engine &engine { m_session.engine };
    const int rate { std::max(1, engine.sampleRate()) };
    const double buffer { double(m_audio.bufferSize) / double(rate) };
    const bool current { engine.running() && engine.setup().output == m_audio.output && engine.setup().input == m_audio.input &&
                         engine.setup().bufferSize == m_audio.bufferSize };
    const Engine::Latency measured { current ? engine.latency() : Engine::Latency {} };
    const double output { measured.output > 0.0 ? measured.output : buffer * 2.0 };
    const double input { measured.input > 0.0 ? measured.input : buffer * 2.0 };

    char text[96];
    std::snprintf(text, sizeof(text), "%.1f ms Roundtrip (%.1f ms Output)", (input + output) * 1000.0, output * 1000.0);
    return text;
}

/* ---------------------------------------- SettingsWindow --------------------------------------- */

SettingsWindow::SettingsWindow(Session &session) noexcept : ToolWindow("Settings", 640, 480), m_view(session, &body)
{
    setMinSize(SkISize::Make(600, 480));
    setKeyboardFocusable(true);
    m_view.onTitle = [this](const std::string &title){ setWindowTitle(title); };

    // The measured latency changes as PipeWire settles
    m_refresh.setCallback([this](CZTimer *timer){
        if (!mapped())
            return;

        if (m_view.pane() == SettingsView::Pane::Audio)
            m_view.refreshLatency();
        else if (m_view.pane() == SettingsView::Pane::Midi)
            m_view.refreshMidi();

        timer->start(500);
    });
}

void SettingsWindow::open(SettingsView::Pane pane) noexcept
{
    m_view.show(pane);
    present();
    setKeyboardFocus(true);
    m_refresh.start(500);
}

void SettingsWindow::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    ToolWindow::keyboardKeyEvent(e);

    if (!e.isPressed)
        return;

    if (e.code == KEY_ESC && !typing())
        setMapped(false);
    else if ((e.code == KEY_ENTER || e.code == KEY_KPENTER) && m_view.dirty())
        m_view.apply();
}

}
