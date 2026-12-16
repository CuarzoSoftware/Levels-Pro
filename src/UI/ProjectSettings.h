#ifndef LV_PROJECTSETTINGS_H
#define LV_PROJECTSETTINGS_H

#include <UI/PluginWindows.h>
#include <UI/Session.h>
#include <CZ/AK/Nodes/AKCanvas.h>
#include <CZ/Marco/Roles/MMenu.h>
#include <UI/MenuGuard.h>
#include <CZ/Core/CZTimer.h>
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
 *        Tempo: [⌄ 120.0 ⌃] bpm            Sample Rate: [48 kHz      ⌃⌄]
 * Time Signature: [4 ⌃⌄] / [4 ⌃⌄]      Playback Volume: ----o---- [0.0] dB
 *  Key Signature: [C ⌃⌄] [major ⌃⌄]
 *    Project End: [⌄ 129 ⌃] bar
 *
 * The sample rate converts the project (see Project::setSampleRate()); Playback Volume is the
 * Stereo Out's fader.
 */
class ProjectSettingsView final : public CZ::AKCanvas
{
public:
    enum class Pane { General, SmartTempo, Metronome, Audio };

    ProjectSettingsView(Session &session, CZ::AKNode *parent) noexcept;

    void show(Pane pane) noexcept;
    Pane pane() const noexcept { return m_pane; }

    std::function<void(const std::vector<MenuItem>&, const SkRect &below)> showMenu;
    std::function<void(const std::string &title)> onTitle;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    struct Rects
    {
        SkRect general, smartTempo, metronome, audio;                          // The toolbar
        SkRect simple, whileRecording, onlyCountIn, whilePlaying, clickVolume, clickValue; // Metronome
        SkRect tempoMode, follow;                                              // Smart Tempo
        SkRect tempo, tempoDown, tempoUp, sigNum, sigDen, keyRoot, keyMode;    // General
        SkRect end, endDown, endUp;
        SkRect rate, volume, volumeValue;                                      // Audio
    };

    Rects rects(const SkSize &size) const noexcept;
    void select(Pane pane) noexcept;
    void dragVolume() noexcept;
    void setVolume(float db) noexcept;
    void dragClickVolume() noexcept;

    Session &m_session;
    Pane m_pane { Pane::General };
    bool m_draggingVolume { false }, m_draggingClick { false };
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
    CZ::AKContainer m_anchor { YGFlexDirectionRow, false, this };
    CZ::MMenu m_menu;
    MenuGuard m_menuGuard { m_menu };
    std::function<void()> m_pending; // Run by the timer, out of the event that asked for it
    CZ::CZTimer m_timer;
};

}

#endif
