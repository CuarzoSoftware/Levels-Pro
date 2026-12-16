#ifndef LV_SETTINGSWINDOW_H
#define LV_SETTINGSWINDOW_H

#include <UI/PluginWindows.h>
#include <UI/Session.h>
#include <CZ/Marco/Roles/MMenu.h>
#include <UI/MenuGuard.h>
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
 * [                         Snap Offset: [⌄  0 ⌃] Ticks ]
 * [                           Ramp Time: [⌄ 200 ⌃] ms ]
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
 * [     Recording Delay: ----o---- [0] Samples    ]
 * [                                      (Apply)  ]
 *
 * The devices and the buffer change when Apply is clicked (the engine restarts); the rest right away.
 * One node draws it all, as the Create New Track dialog.
 */
class SettingsView final : public CZ::AKCanvas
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

    /// Whether the devices pane has changes Apply would make.
    bool dirty() const noexcept;
    void apply() noexcept;

    std::function<void(const std::vector<MenuItem>&, const SkRect &below)> showMenu;
    std::function<void(const std::string &title)> onTitle;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    struct Rects
    {
        SkRect audio, recording, midi, devices, general;
        SkRect output, input, buffer, slider, value, stepUp, stepDown, apply;  // Audio › Devices
        SkRect software, focused;                                             // Audio › General
        SkRect fileType, bitDepth, countIn, countInBars, overlapping, overlappingMidi;                     // Recording
        SkRect automation, generalPane;                                       // The toolbar's
        SkRect rightButton, catchPlay, catchMove;                             // General
        SkRect moveAuto, trails, snapAuto, snapGrid, offset, offsetDown, offsetUp, ramp, rampDown, rampUp, writeTo; // Automation
        SkRect wVolume, wPan, wMute, wSend, wPlugin;
    };

    Rects rects(const SkSize &size) const noexcept;
    SkRect midiRow(const SkSize &size, size_t index) const noexcept;
    float contentTop() const noexcept { return m_pane == Pane::Audio ? 118.f : 84.f; }
    void drawGeneral(SkCanvas &c, const SkSize &size, const Rects &r);
    bool pressGeneral(const SkPoint &p, const Rects &r);
    void drawAutomation(SkCanvas &c, const SkSize &size, const Rects &r);
    bool pressAutomation(const SkPoint &p, const Rects &r);
    std::string deviceName(const std::string &name, bool output) const;
    std::string latencyText() const;
    void setDelay(int samples) noexcept;
    void dragDelay() noexcept; // The slider follows the pointer
    void select(Pane pane, Tab tab) noexcept;

    Session &m_session;
    Pane m_pane { Pane::Audio };
    Tab m_tab { Tab::Devices };
    AudioDevices m_devices;
    AudioSetup m_audio;  // Not applied yet
    int m_delay { 0 };
    bool m_draggingDelay { false };
    std::vector<MidiInput::Source> m_midiSources;
    uint32_t m_midiSerial { ~0u };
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
    CZ::AKContainer m_anchor { YGFlexDirectionRow, false, this };
    CZ::MMenu m_menu;
    MenuGuard m_menuGuard { m_menu };
    std::function<void()> m_pending; // Run by the timer, out of the event that asked for it
    CZ::CZTimer m_timer, m_refresh;
};

}

#endif
