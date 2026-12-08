#ifndef LV_SOURCE_H
#define LV_SOURCE_H

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace LV
{

/**
 * @brief An audio file in memory, already at the project's sample rate, and its waveform overview.
 *
 * Immutable once loaded: regions, the audio thread and the views share it through
 * `std::shared_ptr<const Source>` without locks.
 */
class Source
{
public:
    /// Reads @p path and converts it to @p projectRate. Slow (decoding, resampling): meant for a worker thread.
    static std::shared_ptr<Source> Load(const std::filesystem::path &path, int projectRate, std::string &error);

    /// From samples already at the project's rate (tests, generated audio).
    static std::shared_ptr<Source> FromSamples(std::vector<std::vector<float>> channels, int rate, const std::string &name);

    std::filesystem::path path; ///< The file it was read from (empty: generated)
    std::string name;           ///< The file's name without its extension
    int sampleRate { 0 };       ///< The project's
    int fileRate { 0 };         ///< The file's own
    int channels { 0 };         ///< 1 or 2
    int64_t frames { 0 };
    std::vector<float> data[2]; ///< data[1] is empty for mono sources

    /// The samples of channel @p ch (a mono source gives its only channel for both).
    const float *channel(int ch) const noexcept { return data[ch < channels ? ch : 0].data(); }

    /**
     * @brief The lowest and highest sample of both channels in [start, end) (frames), for waveforms.
     *
     * Wide ranges are answered from the overview (min/max pairs per block of 64 frames, and of 4
     * times as many frames per level above), so the cost doesn't depend on the zoom.
     */
    void peak(int64_t start, int64_t end, float &min, float &max) const noexcept;

    /// The highest absolute sample.
    float maxAmplitude() const noexcept { return m_maxAmplitude; }

private:
    struct Peak { float min, max; };
    static constexpr int BaseBlock { 64 }, Factor { 4 }, Levels { 5 };
    std::vector<Peak> m_levels[Levels];
    float m_maxAmplitude { 0.f };
    void buildPeaks();
};

}

#endif
