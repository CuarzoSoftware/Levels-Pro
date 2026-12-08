#ifndef LV_SETTINGS_H
#define LV_SETTINGS_H

#include <Audio/AudioFile.h>
#include <Audio/Engine.h>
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

    /* Recording */
    enum class FileType { Aiff, Wave };
    FileType fileType { FileType::Wave };
    WavFormat bitDepth { WavFormat::PCM24 };

    /* Record menu, control bar */
    bool countIn { false };      ///< Count in before recording
    int countInBars { 1 };       ///< 1 to 6
    bool metronome { false };    ///< The click while playing and recording

    static constexpr int BufferSizes[] { 32, 64, 128, 256, 512, 1024 };

    static std::filesystem::path Path();
    void load();
    bool save() const;
};

}

#endif
