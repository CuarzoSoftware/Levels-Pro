#include <UI/ProjectSettings.h>
#include <UI/QuickHelp.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace CZ;

namespace LV
{

static constexpr float VolumeFloor { -60.f };                  // The slider's left end above -∞
static constexpr float ClickFloor { -40.f }, ClickTop { 6.f };  // dB
static constexpr int SampleRates[] { 44100, 48000, 88200, 96000, 176400, 192000 };

static std::string RateTitle(int rate)
{
    char text[32];

    if (rate % 1000 == 0)
        std::snprintf(text, sizeof(text), "%d kHz", rate / 1000);
    else
        std::snprintf(text, sizeof(text), "%.1f kHz", double(rate) / 1000.0);

    return text;
}

static std::string DbTitle(float db)
{
    if (db <= MinGainDb)
        return "-∞";

    char text[16];
    std::snprintf(text, sizeof(text), "%+.1f", double(db));
    return db == 0.f ? std::string("0.0") : std::string(text);
}

// A value's place in a slider from @p min to @p max
static float SliderPos(float value, float min, float max) noexcept
{
    return std::clamp((value - min) / (max - min), 0.f, 1.f);
}

// 0 dB marked, where a double click goes
static void SetupVolume(AKSlider &slider, Forms::Label &value, float zero) noexcept
{
    slider.setStyle(AKSlider::Style::Linear);
    slider.setTicks({ zero });
    slider.setDefaultValue(zero);
    slider.layout().setWidth(170.f);
    slider.layout().setHeight(16.f);
    value.layout().setMinWidth(56.f);
}

ProjectSettingsView::ProjectSettingsView(Session &session, AKNode *parent) noexcept :
    AKContainer(YGFlexDirectionColumn, false, parent),
    m_session(session),
    m_bar({ { "General", Forms::Glyph::Switch }, { "Smart Tempo", Forms::Glyph::Metronome }, { "Metronome", Forms::Glyph::Metronome },
            { "Audio", Forms::Glyph::Speaker } }, this)
{
    layout().setFlex(1.f);
    QuickHelp::Set(this, "Project Settings", "Saved with the project. General: the tempo, the time signature, the key, and Project End, where playback stops. "
                   "Smart Tempo: what imported audio does to the tempo. Metronome: when it clicks, and how loud. Audio: the sample rate (changing it converts the project's audio) and the playback volume.");

    m_barLine.layout().setHeight(1.f);
    m_barLine.layout().setFlexShrink(0.f);
    m_bar.onSelect = [this](size_t index){ show(Pane(index)); };
    setupGeneral();
    setupSmartTempo();
    setupMetronome();
    setupAudio();

    // The tempo or the end may change from the LCD, the Mixer or undo while it's shown
    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Tempo | Project::Regions | Project::MixerCh | Project::Meta))
            update();
    });
}

/* --------------------------------------------- Panes ------------------------------------------- */

void ProjectSettingsView::setupGeneral() noexcept
{
    m_tempo.setStep(1, 0.1);
    m_tempo.setDefaultValue(120);
    m_tempo.onValueChanged.subscribe(this, [this](double bpm){ m_session.project.setTempo(bpm); update(); });

    std::vector<Forms::Choice<int>> nums, dens, roots;

    for (int num = 1; num <= 16; num++)
        nums.push_back({ std::to_string(num), num });

    for (const int den : { 2, 4, 8, 16 })
        dens.push_back({ std::to_string(den), den });

    for (int root = 0; root < 12; root++)
    {
        const std::string name { Project::KeyName(root, false) };
        roots.push_back({ name.substr(0, name.find(' ')), root });
    }

    m_sigNum.setChoices(nums, 4);
    m_sigNum.onChoice = [this](int num){ m_session.project.setSignature(num, m_session.project.state().sigDen); update(); };
    m_sigDen.setChoices(dens, 4);
    m_sigDen.onChoice = [this](int den){ m_session.project.setSignature(m_session.project.state().sigNum, den); update(); };
    m_keyRoot.setChoices(roots, 0);
    m_keyRoot.onChoice = [this](int root){ m_session.project.setKey(root, m_session.project.state().keyMinor); update(); };
    m_keyMinor.setChoices({ { "major", false }, { "minor", true } }, false);
    m_keyMinor.onChoice = [this](bool minor){ m_session.project.setKey(m_session.project.state().keyRoot, minor); update(); };

    // The bar where it ends: the one after the last
    m_end.setStep(1, 10);
    m_end.setDefaultValue(Project::MinEndBars + 1);
    m_end.onValueChanged.subscribe(this, [this](double bar){ m_session.project.setProjectEnd(int(bar) - 1); update(); });
    m_generalNote.layout().setMargin(YGEdgeTop, 8.f);
}

void ProjectSettingsView::setupSmartTempo() noexcept
{
    m_mode.setChoices({ { "Keep Project Tempo", TempoMode::Keep }, { "Adapt Project Tempo", TempoMode::Adapt }, { "Automatic", TempoMode::Auto } }, TempoMode::Keep);
    m_mode.onChoice = [this](TempoMode mode){ m_session.project.setTempoMode(mode); update(); };
    m_follow.setChoices({ { "Off", false }, { "On", true } }, false);
    m_follow.onChoice = [this](bool on){ m_session.project.setFollowImported(on); update(); };
    m_smartTempoNote.layout().setMargin(YGEdgeTop, 8.f);
}

void ProjectSettingsView::setupMetronome() noexcept
{
    const auto toggles { [this](Forms::CheckBox &box, bool Settings::*field) {
        box.onToggled.subscribe(this, [this, field](bool on){ m_session.settings.*field = on; m_session.applyMetronome(); update(); });
    } };

    toggles(m_simple, &Settings::clickSimple);
    toggles(m_whileRecording, &Settings::clickWhileRecording);
    toggles(m_onlyCountIn, &Settings::clickOnlyCountIn);
    toggles(m_whilePlaying, &Settings::clickWhilePlaying);

    SetupVolume(m_click, m_clickValue, SliderPos(0.f, ClickFloor, ClickTop));
    m_click.onValueChanged.subscribe(this, [this](float t){
        m_session.settings.clickVolumeDb = std::round((ClickFloor + t * (ClickTop - ClickFloor)) * 2.f) / 2.f;
        m_session.applyMetronome();
        update();
    });
    m_metronomeNote.layout().setMargin(YGEdgeTop, 8.f);
}

void ProjectSettingsView::setupAudio() noexcept
{
    std::vector<Forms::Choice<int>> rates;

    for (const int rate : SampleRates)
        rates.push_back({ RateTitle(rate), rate });

    m_rate.setChoices(rates, 0);
    m_rate.onChoice = [this](int rate){ m_session.project.setSampleRate(rate); update(); };

    // The Stereo Out's fader, in dB from -∞ (left) to +6
    SetupVolume(m_volume, m_volumeValue, SliderPos(0.f, VolumeFloor, MaxGainDb));
    m_volume.onValueChanged.subscribe(this, [this](float t){
        m_session.project.setMasterGain(t <= 0.f ? MinGainDb : std::round((VolumeFloor + t * (MaxGainDb - VolumeFloor)) * 10.f) / 10.f);
        update();
    });
    m_rateNote.layout().setFlex(1.f);
    m_volumeNote.layout().setFlex(1.f);
}

/* --------------------------------------------- State ------------------------------------------- */

void ProjectSettingsView::show(Pane pane) noexcept
{
    static constexpr const char *Titles[] { "General", "Smart Tempo", "Metronome", "Audio" };
    m_pane = pane;
    m_bar.select(size_t(pane));
    m_general.setVisible(pane == Pane::General);
    m_smartTempo.setVisible(pane == Pane::SmartTempo);
    m_metronome.setVisible(pane == Pane::Metronome);
    m_audio.setVisible(pane == Pane::Audio);

    if (onTitle)
        onTitle(Titles[size_t(pane)]);

    update();
}

void ProjectSettingsView::update() noexcept
{
    const Project &p { m_session.project };
    const ProjectState &st { p.state() };
    m_tempo.setValue(p.tempo());
    m_sigNum.setCurrent(st.sigNum);
    m_sigDen.setCurrent(st.sigDen);
    m_keyRoot.setCurrent(st.keyRoot);
    m_keyMinor.setCurrent(st.keyMinor);
    m_end.setValue(p.projectEndBars() + 1);

    m_mode.setCurrent(st.tempoMode);
    m_follow.setCurrent(st.followImported);

    const Settings &set { m_session.settings };
    m_simple.setChecked(set.clickSimple);
    m_whileRecording.setChecked(set.clickWhileRecording);
    m_whileRecording.setEnabled(!set.clickSimple);
    m_onlyCountIn.setChecked(set.clickOnlyCountIn);
    m_onlyCountIn.setEnabled(!set.clickSimple && set.clickWhileRecording);
    m_whilePlaying.setChecked(set.clickWhilePlaying);
    m_whilePlaying.setEnabled(!set.clickSimple);
    m_click.setValue(SliderPos(set.clickVolumeDb, ClickFloor, ClickTop));
    m_clickValue.setText(DbTitle(set.clickVolumeDb) + " dB");

    m_rate.setCurrent(p.sampleRate());
    m_volume.setValue(st.masterGainDb <= MinGainDb ? 0.f : SliderPos(st.masterGainDb, VolumeFloor, MaxGainDb));
    m_volumeValue.setText(DbTitle(st.masterGainDb) + " dB");
}

/* ------------------------------------ ProjectSettingsWindow ------------------------------------ */

ProjectSettingsWindow::ProjectSettingsWindow(Session &session) noexcept : ToolWindow("Project Settings", 600, 330), m_view(session, &body)
{
    setMinSize(SkISize::Make(560, 330));
    setKeyboardFocusable(true);
    m_view.onTitle = [this](const std::string &title){ setWindowTitle(title); };
}

void ProjectSettingsWindow::open(ProjectSettingsView::Pane pane) noexcept
{
    m_view.show(pane);
    present();
    setKeyboardFocus(true);
}

void ProjectSettingsWindow::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    ToolWindow::keyboardKeyEvent(e);

    if (e.isPressed && e.code == KEY_ESC && !typing())
        setMapped(false);
}

}
