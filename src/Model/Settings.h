#ifndef LV_SETTINGS_H
#define LV_SETTINGS_H

#include <Audio/AudioFile.h>
#include <Audio/Engine.h>
#include <Audio/Automation.h>
#include <filesystem>
#include <set>
#include <string>

namespace LV
{

/**
 * @brief The app's settings (Settings › Audio, MIDI and Recording, the metronome and the count-in), kept
 *        in ~/.config/levels-pro/settings.json.
 */
struct Settings
{
    /* Audio › Devices */
    AudioSetup audio;            ///< Output and input devices, I/O buffer size
    int recordingDelay { 0 };    ///< Samples: recordings are moved this much earlier (later if negative)

    /* Audio › General */
    bool softwareMonitoring { true }; ///< Inputs can be heard through Levels Pro (tracks with I on)
    bool focusedMonitoring { false }; ///< Input monitoring only for the selected track (as in GarageBand)

    /* MIDI › Inputs */
    std::set<std::string> midiDisabled; ///< The MIDI sources not listened to (by name): all the others are

    /* General › Editing: what the right mouse button does in the Tracks area (Logic's) */
    enum class RightButton { Tool, ToolMenu, ShortcutMenu, ToolAndShortcutMenu };
    RightButton rightButton { RightButton::ShortcutMenu };

    /* General › Catch: when the Tracks area and the Piano Roll start following the playhead */
    bool catchOnPlay { true };   ///< When playback starts
    bool catchOnMove { true };   ///< When the playhead is moved

    /* Recording */
    enum class FileType { Aiff, Wave };
    FileType fileType { FileType::Wave };
    WavFormat bitDepth { WavFormat::PCM24 };
    /// Overlapping audio recordings (and cycle recording): take folders (Logic's Create Take
    /// Folders), or the new recording replaces what it covers.
    bool takeFolders { true };
    /// Overlapping MIDI recordings: merged in the regions already there (Logic's default),
    /// on new tracks, or replacing what they cover.
    MidiOverlap midiOverlap { MidiOverlap::Merge };

    /* Record menu, control bar */
    bool countIn { false };      ///< Count in before recording
    int countInBars { 1 };       ///< 1 to 6
    bool metronome { false };    ///< The click while playing and recording
    /* The metronome's menu (Logic's): Simple Mode clicks whenever the metronome is on; without it,
       the three below say when */
    bool clickSimple { true };
    bool clickWhileRecording { true };
    bool clickOnlyCountIn { false };   ///< While recording, only the count-in clicks
    bool clickWhilePlaying { true };
    float clickVolumeDb { 0.f };       ///< -40 … +6

    /* The Tuner (control bar) */
    double tunerReference { 440.0 };   ///< A4, in Hz: 410 … 470 (Logic's Reference Tuning)

    /* Automation (like Logic's Settings › Automation) */
    enum class MoveAutomation { Never, Always, Ask };
    MoveAutomation moveAutomation { MoveAutomation::Ask }; ///< Track automation under regions moved goes with them
    bool automationTrails { true };   ///< …with the points after them, up to the next region
    bool snapAutomation { false };    ///< Points added and moved snap to the grid (Snap Automation › Active)
    int snapAutomationNote { 0 };     ///< Its grid: 0 the zoom's (Automatic), 1 a bar, else 1/n notes
    bool snapAutomationTriplet { false };
    int snapAutomationOffset { 0 };   ///< Ticks added to the snapped positions (-960 … 960)
    int automationRampMs { 200 };     ///< Touch: how long it takes to go back to what was there; moved regions too
    AutoMode writeModeChangesTo { AutoMode::Touch }; ///< What Write turns into once it played
    bool writeVolume { true }, writePan { true }, writeMute { true }, writeSend { true }, writePlugin { true }; ///< What Touch, Latch and Write record
    bool autoselectParameter { false }; ///< Read: a control clicked shows its automation on its track's lane

    /// Whether Touch, Latch and Write record what moves @p kind (Write Automation For).
    bool writesAutomation(AutoTarget::Kind kind) const noexcept
    {
        switch (kind)
        {
        case AutoTarget::Kind::Volume: return writeVolume;
        case AutoTarget::Kind::Pan:    return writePan;
        case AutoTarget::Kind::Mute:   return writeMute;
        case AutoTarget::Kind::Send:   return writeSend;
        case AutoTarget::Kind::Plugin: return writePlugin;
        }

        return true;
    }

    static constexpr int BufferSizes[] { 32, 64, 128, 256, 512, 1024 };

    static std::filesystem::path Path();
    void load();
    bool save() const;
};

}

#endif
