#ifndef LV_BOUNCE_H
#define LV_BOUNCE_H

#include <Audio/AudioFile.h>
#include <Audio/Engine.h>
#include <filesystem>
#include <string>

namespace LV
{

/**
 * @brief Renders @p snapshot from @p start to @p end (frames) into a stereo WAVE file, faster than
 *        real time, with the same Mixer the audio thread uses.
 *
 * The snapshot must be one made for this (Project::makeSnapshot() and DetachParams()): mixing it
 * moves the smoothed gains of its channels, which the audio thread owns for the one being played.
 */
bool Bounce(MixSnapshot &snapshot, int64_t start, int64_t end, const std::filesystem::path &path, WavFormat format, std::string &error);

/// Gives @p snapshot channel states of its own (copies of the current controls), for Bounce().
void DetachParams(MixSnapshot &snapshot);

}

#endif
