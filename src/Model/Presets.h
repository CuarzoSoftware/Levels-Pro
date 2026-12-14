#ifndef LV_PRESETS_H
#define LV_PRESETS_H

#include <Model/Drummer.h>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace LV
{

class Json;

/// Base64 (RFC 4648), for plug-in states in project and preset files.
std::string Base64Encode(const std::vector<uint8_t> &data);
std::vector<uint8_t> Base64Decode(const std::string &text);

/**
 * @brief Settings saved by the user, like Logic's: plug-in settings (the plug-in window's Settings
 *        menu), Drummer presets (the Drummer Editor's) and patches (the Library's: a track's
 *        instrument and inserts).
 *
 * Each one is a JSON file (`{ "format": "levels-pro-preset", "kind": …, "name": … }`) in
 * `$XDG_DATA_HOME/levels-pro` (`~/.local/share/levels-pro`):
 *
 * ```
 * Plug-In Settings/<plug-in id>/<name>.json   its state (base64); "#default.json" loads with new instances
 * Drummer/<drummer id>/<name>.json            a Drummer region's settings
 * Patches/<name>.json                         an instrument and its inserts
 * ```
 */
namespace Presets
{

/// `~/.local/share/levels-pro` (honours XDG_DATA_HOME), or what LEVELS_PRO_PRESETS says (tests).
std::filesystem::path Root();

struct Item
{
    std::string name;
    std::filesystem::path path;
};

/// The name a file can have: no slashes, not hidden, not empty.
std::string FileName(const std::string &name);

/* Plug-in settings */
std::vector<Item> PluginSettings(const std::string &pluginId);
bool SavePluginSetting(const std::string &pluginId, const std::string &name, const std::vector<uint8_t> &state, std::string &error,
                       std::filesystem::path *saved = nullptr);
bool ReadPluginSetting(const std::filesystem::path &path, std::vector<uint8_t> &state, std::string &error);
std::filesystem::path DefaultPluginSetting(const std::string &pluginId);
/// The state new instances of the plug-in start with (Save Setting as Default), empty if none.
std::vector<uint8_t> DefaultPluginState(const std::string &pluginId);

/* Drummer presets */
std::vector<Item> DrummerPresets(const std::string &drummerId);
bool SaveDrummerPreset(const std::string &drummerId, const std::string &name, const DrummerParams &params, std::string &error);
bool ReadDrummerPreset(const std::filesystem::path &path, DrummerParams &params, std::string &error);

/* Patches: Project::patchOf() and applyPatch() make and read their "patch" */
std::vector<Item> Patches();
bool SavePatch(const std::string &name, const Json &patch, std::string &error);
bool ReadPatch(const std::filesystem::path &path, Json &patch, std::string &error);

/// Deletes a user preset (of any kind).
bool Delete(const std::filesystem::path &path, std::string &error);

}

}

#endif
