#ifndef LV_SETTINGSWINDOW_H
#define LV_SETTINGSWINDOW_H

#include <UI/PluginWindows.h>
#include <UI/Session.h>
#include <UI/Widgets/Forms.h>
#include <CZ/AK/Nodes/AKSegmentedControl.h>
#include <CZ/AK/Nodes/AKSlider.h>
#include <CZ/Core/CZTimer.h>
#include <functional>

namespace LV
{

/**
 * @brief The Settings window's content, like Logic's: a toolbar of panes (General, Audio, Recording,
 *        MIDI, Automation) and, in Audio, the Devices and General tabs. General is what the right
 *        mouse button does in the Tracks area and when Catch turns on. MIDI lists the MIDI inputs, each
 *        with a checkbox (as Logic's MIDI › Inputs). Automation is Logic's Automation settings:
 *
 * [ Move Track Automation with Regions: [Ask            ⌃⌄] ]
 * [                                     [x] Include trails, if possible ]
 * [                     Snap Automation: [x] Active  [Automatic ⌃⌄] ]
 * [                         Snap Offset: [0  ][⌃⌄] Ticks ]
 * [                           Ramp Time: [200][⌃⌄] ms ]
 * [               Write Mode Changes To: [Touch          ⌃⌄] ]
 * [                Write Automation For: [x] Volume [x] Send ]
 * [                                      [x] Pan    [x] Plug-in ]
 * [                                      [x] Mute ]
 *
 * [   (speaker) Audio   (o) Recording   (:) MIDI  ]
 * [             [ Devices | General ]             ]
 * [       Output Device: [System Default      ⌃⌄] ]
 * [        Input Device: [System Default      ⌃⌄] ]
 * [     I/O Buffer Size: [256 ⌃⌄] Samples         ]
 * [   Resulting Latency: 10.7 ms Roundtrip (5.3 ms Output) ]
 * [     Recording Delay: ----o---- [0][⌃⌄] Samples ]
 * [                                      (Apply)  ]
 *
 * The devices and the buffer change when Apply is clicked (the engine restarts); the rest right away.
 */
class SettingsView final : public CZ::AKContainer
{
public:
    enum class Pane { General, Audio, Recording, Midi, Automation };
    enum class Tab { Devices, General };

    SettingsView(Session &session, CZ::AKNode *parent) noexcept;

    /// Shows @p pane with the settings as they are now, and asks PipeWire for its devices again.
    void show(Pane pane) noexcept;
    Pane pane() const noexcept { return m_pane; }

    /// Lists the MIDI inputs again if some came or went (the window's timer asks).
    void refreshMidi() noexcept;

    /// The latency measured changes as PipeWire settles (the window's timer asks).
    void refreshLatency() noexcept;

    /// Whether the devices pane has changes Apply would make.
    bool dirty() const noexcept;
    void apply() noexcept;

    std::function<void(const std::string &title)> onTitle;

private:
    void setupGeneral() noexcept;
    void setupAudio() noexcept;
    void setupRecording() noexcept;
    void setupAutomation() noexcept;

    std::string deviceName(const std::string &name, bool output) const;
    std::string latencyText() const;
    void listDevices() noexcept;
    void select(Pane pane, Tab tab) noexcept;
    void save() noexcept;   // What changed, and shows it
    void update() noexcept; // The controls, from the settings

    Session &m_session;
    Pane m_pane { Pane::Audio };
    Tab m_tab { Tab::Devices };
    AudioDevices m_devices;
    AudioSetup m_audio;  // Not applied yet
    int m_delay { 0 };
    std::vector<MidiInput::Source> m_midiSources;
    uint32_t m_midiSerial { ~0u };

    static constexpr int MaxDelay { 2000 }; ///< Samples, either way
    static constexpr float LabelWidth { 172.f }, AutoLabelWidth { 230.f }; ///< The Automation pane's are longer
    using Text = Forms::Label::Kind;

    Forms::PaneBar m_bar;
    CZ::AKSolidColor m_barLine { Theme::Divider, this };

    /* General */
    Forms::Pane m_general { this };
    Forms::Label m_editingTitle { "Editing", Text::Title, &m_general };
    Forms::Row m_rightButtonRow { "Right Mouse Button:", LabelWidth, &m_general };
    Forms::PopUp<Settings::RightButton> m_rightButton { 230.f, &m_rightButtonRow.controls };
    Forms::Row m_rightButtonNoteRow { "", LabelWidth, &m_general };
    Forms::Label m_rightButtonNote { "", Text::Note, &m_rightButtonNoteRow.controls };
    Forms::Label m_catchTitle { "Catch", Text::Title, &m_general };
    Forms::Row m_catchPlayRow { "Catch:", LabelWidth, &m_general };
    Forms::CheckBox m_catchPlay { "When playback starts", &m_catchPlayRow.controls };
    Forms::Row m_catchMoveRow { "", LabelWidth, &m_general };
    Forms::CheckBox m_catchMove { "When the playhead is moved", &m_catchMoveRow.controls };
    Forms::Label m_catchNote { "Catch makes the Tracks area and the Piano Roll follow the playhead (their Catch buttons, or `). "
                               "Scrolling one of them by hand while playing turns its Catch off; these turn it on again.", Text::Note, &m_general };

    /* Audio */
    Forms::Pane m_audioPane { this };
    CZ::AKSegmentedControl m_tabs { { "Devices", "General" }, &m_audioPane };

    Forms::Row m_outputRow { "Output Device:", LabelWidth, &m_audioPane };
    Forms::PopUp<std::string> m_output { 300.f, &m_outputRow.controls };
    Forms::Row m_inputRow { "Input Device:", LabelWidth, &m_audioPane };
    Forms::PopUp<std::string> m_input { 300.f, &m_inputRow.controls };
    Forms::Row m_bufferRow { "I/O Buffer Size:", LabelWidth, &m_audioPane };
    Forms::PopUp<int> m_buffer { 90.f, &m_bufferRow.controls };
    Forms::Label m_bufferUnit { "Samples", Text::Normal, &m_bufferRow.controls };
    Forms::Row m_latencyRow { "Resulting Latency:", LabelWidth, &m_audioPane };
    Forms::Label m_latency { "", Text::Value, &m_latencyRow.controls };
    Forms::Row m_delayRow { "Recording Delay:", LabelWidth, &m_audioPane };
    CZ::AKSlider m_delaySlider { &m_delayRow.controls };
    CZ::AKNumberField m_delayField { -MaxDelay, MaxDelay, 0, &m_delayRow.controls };
    Forms::Label m_delayUnit { "Samples", Text::Normal, &m_delayRow.controls };
    Forms::Row m_delayNoteRow { "", LabelWidth, &m_audioPane };
    Forms::Label m_delayNote { "Moves recordings earlier, for latency PipeWire doesn't report (later if negative).", Text::Note, &m_delayNoteRow.controls };

    Forms::Row m_softwareRow { "Monitoring:", LabelWidth, &m_audioPane };
    Forms::CheckBox m_software { "Software monitoring", &m_softwareRow.controls };
    Forms::Row m_focusedRow { "", LabelWidth, &m_audioPane };
    Forms::CheckBox m_focused { "Input monitoring only for the selected track (as in GarageBand)", &m_focusedRow.controls };
    Forms::Row m_softwareNoteRow { "", LabelWidth, &m_audioPane };
    Forms::Label m_softwareNote { "With software monitoring, tracks with Input Monitoring (I) on are heard through their channel strip "
                                  "(with its plug-ins). Off: use your interface's direct monitoring.", Text::Note, &m_softwareNoteRow.controls };

    /* Recording */
    Forms::Pane m_recording { this };
    Forms::Label m_fileTitle { "Audio Recording", Text::Title, &m_recording };
    Forms::Row m_fileTypeRow { "File Type:", LabelWidth, &m_recording };
    Forms::PopUp<Settings::FileType> m_fileType { 170.f, &m_fileTypeRow.controls };
    Forms::Row m_bitDepthRow { "Bit Depth:", LabelWidth, &m_recording };
    Forms::PopUp<WavFormat> m_bitDepth { 170.f, &m_bitDepthRow.controls };
    Forms::Row m_pathRow { "Audio Recording Path:", LabelWidth, &m_recording };
    Forms::Label m_path { "The project's Audio Files folder", Text::Value, &m_pathRow.controls };
    Forms::Label m_countInTitle { "Count-in", Text::Title, &m_recording };
    Forms::Row m_countInRow { "When Beginning:", LabelWidth, &m_recording };
    Forms::CheckBox m_countIn { "Count-in", &m_countInRow.controls };
    Forms::PopUp<int> m_countInBars { 100.f, &m_countInRow.controls };
    Forms::Label m_overlapTitle { "Overlapping Audio Recordings", Text::Title, &m_recording };
    Forms::Row m_overlapRow { "Cycle On or Off:", LabelWidth, &m_recording };
    Forms::PopUp<bool> m_overlap { 190.f, &m_overlapRow.controls };
    Forms::Label m_midiOverlapTitle { "Overlapping MIDI Recordings", Text::Title, &m_recording };
    Forms::Row m_midiOverlapRow { "Cycle On or Off:", LabelWidth, &m_recording };
    Forms::PopUp<MidiOverlap> m_midiOverlap { 190.f, &m_midiOverlapRow.controls };

    /* MIDI */
    Forms::Pane m_midi { this };
    Forms::Label m_midiTitle { "Inputs", Text::Title, &m_midi };
    CZ::AKRoundSolidColor m_midiBox { 0xFF262626, CZ::CZBorderRadius::Make(5), &m_midi };
    Forms::Label m_midiEmpty { "No MIDI inputs: connect a MIDI keyboard or controller.", Text::Value, &m_midiBox };
    std::vector<std::unique_ptr<Forms::CheckBox>> m_midiInputs;
    Forms::Label m_midiNote { "Notes from the inputs checked play the selected software instrument track; a sustain pedal holds them. "
                              "Keyboards plugged in later are added to the list, checked.", Text::Note, &m_midi };

    /* Automation */
    Forms::Pane m_automation { this };
    Forms::Row m_moveRow { "Move Track Automation with Regions:", AutoLabelWidth, &m_automation };
    Forms::PopUp<Settings::MoveAutomation> m_move { 200.f, &m_moveRow.controls };
    Forms::Row m_trailsRow { "", AutoLabelWidth, &m_automation };
    Forms::CheckBox m_trails { "Include trails, if possible", &m_trailsRow.controls };
    Forms::Row m_snapRow { "Snap Automation:", AutoLabelWidth, &m_automation };
    Forms::CheckBox m_snap { "Active", &m_snapRow.controls };
    Forms::PopUp<std::pair<int, bool>> m_snapGrid { 126.f, &m_snapRow.controls }; ///< The note, and whether it's a triplet
    Forms::Row m_offsetRow { "Snap Offset:", AutoLabelWidth, &m_automation };
    CZ::AKNumberField m_offset { -960, 960, 0, &m_offsetRow.controls };
    Forms::Label m_offsetUnit { "Ticks", Text::Normal, &m_offsetRow.controls };
    Forms::Row m_rampRow { "Ramp Time:", AutoLabelWidth, &m_automation };
    CZ::AKNumberField m_ramp { 0, 2000, 0, &m_rampRow.controls };
    Forms::Label m_rampUnit { "ms", Text::Normal, &m_rampRow.controls };
    Forms::Row m_writeToRow { "Write Mode Changes To:", AutoLabelWidth, &m_automation };
    Forms::PopUp<AutoMode> m_writeTo { 200.f, &m_writeToRow.controls };
    Forms::Row m_writeRow { "Write Automation For:", AutoLabelWidth, &m_automation };
    CZ::AKContainer m_writeLeft { YGFlexDirectionColumn, false, &m_writeRow.controls };
    CZ::AKContainer m_writeRight { YGFlexDirectionColumn, false, &m_writeRow.controls };
    Forms::CheckBox m_writeVolume { "Volume", &m_writeLeft }, m_writePan { "Pan", &m_writeLeft }, m_writeMute { "Mute", &m_writeLeft };
    Forms::CheckBox m_writeSend { "Send", &m_writeRight }, m_writePlugin { "Plug-in", &m_writeRight };
    Forms::Label m_automationNote { "Ramp Time: how long Touch takes to go back to the automation that was there, and moved regions' automation "
                                    "to what follows them. Shift-click the arrows: ten at a time.", Text::Note, &m_automation };

    /* Audio › Devices: the changes are made together */
    CZ::AKSolidColor m_footerLine { Theme::Divider, this };
    CZ::AKContainer m_footer { YGFlexDirectionRow, false, this };
    Forms::Button m_apply { "Apply", true, &m_footer };
};

/// The Settings window (Levels Pro › Settings…, ⌃,).
class SettingsWindow final : public ToolWindow
{
public:
    explicit SettingsWindow(Session &session) noexcept;
    void open(SettingsView::Pane pane) noexcept;

protected:
    void keyboardKeyEvent(const CZ::CZKeyboardKeyEvent &e) override;

private:
    SettingsView m_view;
    CZ::CZTimer m_refresh;
};

}

#endif
