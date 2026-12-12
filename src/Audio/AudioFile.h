#ifndef LV_AUDIOFILE_H
#define LV_AUDIOFILE_H

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace LV
{

/**
 * @brief Decoded audio: one float vector per channel (at most two are kept), in [-1, 1].
 */
struct AudioData
{
    int sampleRate { 0 };
    std::vector<std::vector<float>> channels;
    int64_t frames() const noexcept { return channels.empty() ? 0 : int64_t(channels[0].size()); }
};

/**
 * @brief Reads a whole audio file.
 *
 * WAV (PCM 8/16/24/32 bit, float 32/64 bit, extensible) and AIFF/AIFC (PCM, sowt, fl32, fl64) are
 * read natively. Anything else (MP3, FLAC, Ogg, M4A…) is converted with the `ffmpeg` command, if
 * it's installed. Files with more than two channels keep the first two.
 */
bool ReadAudioFile(const std::filesystem::path &path, AudioData &out, std::string &error);

/**
 * @brief How long an audio file is, without decoding it: its frames at its own @p sampleRate. WAV
 *        and AIFF from their headers, anything else asked to `ffprobe` (if it's installed). Slow
 *        enough (ffprobe) to be called off the main thread.
 */
bool ReadAudioFileLength(const std::filesystem::path &path, int &sampleRate, int64_t &frames);

/** @brief Sample formats WriteWav() can write. */
enum class WavFormat { PCM16, PCM24, Float32 };

/** @brief Writes a WAV file from one buffer per channel. PCM formats are clipped to [-1, 1]. */
bool WriteWav(const std::filesystem::path &path, const float *const *channels, int channelCount,
              int64_t frames, int sampleRate, WavFormat format, std::string &error);

/** @brief Writes an AIFF file (AIFF-C with 32 bit floats), as WriteWav(). */
bool WriteAiff(const std::filesystem::path &path, const float *const *channels, int channelCount,
               int64_t frames, int sampleRate, WavFormat format, std::string &error);

/**
 * @brief Converts between sample rates with a Kaiser windowed sinc (band limited when going down).
 */
std::vector<float> Resample(const std::vector<float> &in, int inRate, int outRate);

}

#endif
