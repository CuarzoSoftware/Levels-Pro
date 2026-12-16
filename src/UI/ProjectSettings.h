#ifndef LV_PROJECTSETTINGS_H
#define LV_PROJECTSETTINGS_H

#include <UI/PluginWindows.h>
#include <UI/Session.h>
#include <UI/Widgets/Forms.h>
#include <CZ/AK/Nodes/AKSlider.h>
#include <functional>

namespace LV
{

/**
 * @brief The Project Settings window's content, like Logic's (File › Project Settings…, ⌥P): a
 *        toolbar of panes, General, Smart Tempo, Metronome and Audio, with the project's properties. Unlike the Settings
 *        window's, these are saved with the project, and changing them is an undo step (but the
 *        tempo and the time signature, as in the LCD).
 *
 * [   (≡) General   (♩) Smart Tempo   (♩) Metronome   (speaker) Audio   ]
 *
 *        Tempo: [120.0][⌃⌄] bpm           Sample Rate: [48 kHz      ⌃⌄]
 * Time Signature: [4 ⌃⌄] / [4 ⌃⌄]      Playback Volume: ----o---- [0.0] dB
 *  Key Signature: [C ⌃⌄] [major ⌃⌄]
 *    Project End: [129][⌃⌄] bar
 *
 * The sample rate converts the project (see Project::setSampleRate()); Playback Volume is the
 * Stereo Out's fader.
 */
class ProjectSettingsView final : public CZ::AKContainer
{
public:
    enum class Pane { General, SmartTempo, Metronome, Audio };

    ProjectSettingsView(Session &session, CZ::AKNode *parent) noexcept;

    void show(Pane pane) noexcept;
    Pane pane() const noexcept { return m_pane; }

    std::function<void(const std::string &title)> onTitle;

private:
    void setupGeneral() noexcept;
    void setupSmartTempo() noexcept;
    void setupMetronome() noexcept;
    void setupAudio() noexcept;
    void update() noexcept; // The controls, from the project

    Session &m_session;
    Pane m_pane { Pane::General };

    static constexpr float LabelWidth { 172.f }, TempoLabelWidth { 226.f }; ///< Smart Tempo's are longer
    using Text = Forms::Label::Kind;

    Forms::PaneBar m_bar;
    CZ::AKSolidColor m_barLine { Theme::Divider, this };

    /* General */
    Forms::Pane m_general { this };
    Forms::Row m_tempoRow { "Tempo:", LabelWidth, &m_general };
    CZ::AKNumberField m_tempo { 20, 400, 1, &m_tempoRow.controls };
    Forms::Label m_tempoUnit { "bpm", Text::Normal, &m_tempoRow.controls };
    Forms::Row m_signatureRow { "Time Signature:", LabelWidth, &m_general };
    Forms::PopUp<int> m_sigNum { 60.f, &m_signatureRow.controls };
    Forms::Label m_sigSlash { "/", Text::Normal, &m_signatureRow.controls };
    Forms::PopUp<int> m_sigDen { 60.f, &m_signatureRow.controls };
    Forms::Row m_keyRow { "Key Signature:", LabelWidth, &m_general };
    Forms::PopUp<int> m_keyRoot { 70.f, &m_keyRow.controls };
    Forms::PopUp<bool> m_keyMinor { 90.f, &m_keyRow.controls };
    Forms::Row m_endRow { "Project End:", LabelWidth, &m_general };
    CZ::AKNumberField m_end { 2, 10000, 0, &m_endRow.controls };
    Forms::Label m_endUnit { "bar", Text::Normal, &m_endRow.controls };
    Forms::Label m_generalNote { "Playback stops at Project End (unless recording, or with the cycle on), and looped regions with nothing after "
                                 "them repeat up to it. It's never before the end of the last region. Shift-click the arrows: tenths of a bpm, "
                                 "or ten bars at a time.", Text::Note, &m_general };

    /* Smart Tempo */
    Forms::Pane m_smartTempo { this };
    Forms::Row m_modeRow { "Project Tempo Mode:", TempoLabelWidth, &m_smartTempo };
    Forms::PopUp<TempoMode> m_mode { 190.f, &m_modeRow.controls };
    Forms::Row m_followRow { "Set imported audio to Flex & Follow:", TempoLabelWidth, &m_smartTempo };
    Forms::PopUp<bool> m_follow { 190.f, &m_followRow.controls };
    Forms::Label m_smartTempoNote { "Smart Tempo finds the tempo of audio you import. Keep: the project keeps its tempo (with Flex & Follow, the audio "
                                    "is stretched to it). Adapt: the project takes the audio's tempo, its first downbeat on a bar. Automatic: Adapt "
                                    "while the project has nothing else in it, else Keep. Also in the LCD, under the tempo.", Text::Note, &m_smartTempo };

    /* Metronome: the app's settings, as the menu of the control bar's button */
    Forms::Pane m_metronome { this };
    Forms::Row m_simpleRow { "Metronome:", LabelWidth, &m_metronome };
    Forms::CheckBox m_simple { "Simple Mode", &m_simpleRow.controls };
    Forms::Row m_recordingRow { "", LabelWidth + 18.f, &m_metronome };
    Forms::CheckBox m_whileRecording { "Click while recording", &m_recordingRow.controls };
    Forms::Row m_countInRow { "", LabelWidth + 36.f, &m_metronome };
    Forms::CheckBox m_onlyCountIn { "Only during count-in", &m_countInRow.controls };
    Forms::Row m_playingRow { "", LabelWidth + 18.f, &m_metronome };
    Forms::CheckBox m_whilePlaying { "Click while playing", &m_playingRow.controls };
    Forms::Row m_clickRow { "Volume:", LabelWidth, &m_metronome };
    CZ::AKSlider m_click { &m_clickRow.controls };
    Forms::Label m_clickValue { "", Text::Normal, &m_clickRow.controls };
    Forms::Label m_metronomeNote { "Simple Mode clicks whenever the metronome is on (K). The count-in always clicks. Also in the menu of the metronome's "
                                   "button in the control bar. Double-click the slider: 0 dB.", Text::Note, &m_metronome };

    /* Audio */
    Forms::Pane m_audio { this };
    Forms::Row m_rateRow { "Sample Rate:", LabelWidth, &m_audio };
    Forms::PopUp<int> m_rate { 140.f, &m_rateRow.controls };
    Forms::Row m_rateNoteRow { "", LabelWidth, &m_audio };
    Forms::Label m_rateNote { "Changing it converts the project: its audio is resampled, and everything keeps its time. An undo step.",
                              Text::Note, &m_rateNoteRow.controls };
    Forms::Row m_volumeRow { "Playback Volume:", LabelWidth, &m_audio };
    CZ::AKSlider m_volume { &m_volumeRow.controls };
    Forms::Label m_volumeValue { "", Text::Normal, &m_volumeRow.controls };
    Forms::Row m_volumeNoteRow { "", LabelWidth, &m_audio };
    Forms::Label m_volumeNote { "The Stereo Out's volume (its fader in the Mixer). Double-click the slider: 0 dB.", Text::Note, &m_volumeNoteRow.controls };
};

/// The Project Settings window (File › Project Settings…, ⌥P).
class ProjectSettingsWindow final : public ToolWindow
{
public:
    explicit ProjectSettingsWindow(Session &session) noexcept;
    void open(ProjectSettingsView::Pane pane) noexcept;

protected:
    void keyboardKeyEvent(const CZ::CZKeyboardKeyEvent &e) override;

private:
    ProjectSettingsView m_view;
};

}

#endif
