#include <Model/Presets.h>
#include <Core/Json.h>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace LV::Presets
{

static constexpr const char *Format { "levels-pro-preset" };

fs::path Root()
{
    if (const char *dir { getenv("LEVELS_PRO_PRESETS") }; dir && *dir)
        return dir;

    const char *data { getenv("XDG_DATA_HOME") };
    const char *home { getenv("HOME") };
    const fs::path base { data && *data ? fs::path(data) : fs::path(home ? home : "/tmp") / ".local/share" };
    return base / "levels-pro";
}

std::string FileName(const std::string &name)
{
    std::string out;

    for (const char c : name)
        out += c == '/' || c == '\\' || (unsigned char)(c) < 32 ? '-' : c;

    while (!out.empty() && (out.front() == '.' || out.front() == ' '))
        out.erase(out.begin());

    while (!out.empty() && out.back() == ' ')
        out.pop_back();

    return out.empty() ? "Untitled" : out.substr(0, 120);
}

// A plug-in's id as a folder name ("org.cuarzo.audiobox.eq")
static fs::path PluginFolder(const std::string &pluginId)
{
    return Root() / "Plug-In Settings" / FileName(pluginId);
}

static std::vector<Item> List(const fs::path &folder)
{
    std::vector<Item> items;
    std::error_code ec;

    for (const auto &entry : fs::directory_iterator(folder, ec))
    {
        const fs::path &p { entry.path() };

        if (!entry.is_regular_file(ec) || p.extension() != ".json" || p.stem().string().starts_with('#'))
            continue;

        items.push_back({ p.stem().string(), p });
    }

    std::ranges::sort(items, [](const Item &a, const Item &b) {
        return std::lexicographical_compare(a.name.begin(), a.name.end(), b.name.begin(), b.name.end(),
                                            [](char x, char y){ return std::tolower((unsigned char)x) < std::tolower((unsigned char)y); });
    });
    return items;
}

static bool Write(const fs::path &path, const Json &j, std::string &error)
{
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    const fs::path tmp { path.string() + ".tmp" };

    {
        std::ofstream out { tmp, std::ios::binary | std::ios::trunc };

        if (!out)
        {
            error = "Couldn't write " + path.string();
            return false;
        }

        out << j.dump() << '\n';

        if (!out)
        {
            error = "Couldn't write " + path.string();
            return false;
        }
    }

    fs::rename(tmp, path, ec);

    if (ec)
    {
        error = ec.message();
        fs::remove(tmp, ec);
        return false;
    }

    return true;
}

static bool Read(const fs::path &path, const char *kind, Json &j, std::string &error)
{
    std::ifstream in { path, std::ios::binary };

    if (!in)
    {
        error = "Couldn't open " + path.string();
        return false;
    }

    std::stringstream text;
    text << in.rdbuf();
    error.clear();
    j = Json::Parse(text.str(), error);

    if (!error.empty())
        return false;

    if (j["format"].string() != Format || j["kind"].string() != kind)
    {
        error = path.filename().string() + " isn't a " + kind + " preset";
        return false;
    }

    return true;
}

static Json Header(const char *kind, const std::string &name)
{
    Json j { Json::Object() };
    j.set("format", Format);
    j.set("version", 1);
    j.set("kind", kind);
    j.set("name", name);
    return j;
}

/* ---------------------------------------- Plug-in settings ------------------------------------- */

std::vector<Item> PluginSettings(const std::string &pluginId)
{
    return List(PluginFolder(pluginId));
}

static bool SaveState(const fs::path &path, const std::string &pluginId, const std::string &name, const std::vector<uint8_t> &state, std::string &error)
{
    Json j { Header("plugin", name) };
    j.set("plugin", pluginId);
    j.set("state", Base64Encode(state));
    return Write(path, j, error);
}

bool SavePluginSetting(const std::string &pluginId, const std::string &name, const std::vector<uint8_t> &state, std::string &error, fs::path *saved)
{
    const fs::path path { PluginFolder(pluginId) / (FileName(name) + ".json") };

    if (!SaveState(path, pluginId, name, state, error))
        return false;

    if (saved)
        *saved = path;

    return true;
}

bool ReadPluginSetting(const fs::path &path, std::vector<uint8_t> &state, std::string &error)
{
    Json j;

    if (!Read(path, "plugin", j, error))
        return false;

    state = Base64Decode(j["state"].string());
    return true;
}

fs::path DefaultPluginSetting(const std::string &pluginId)
{
    return PluginFolder(pluginId) / "#default.json";
}

std::vector<uint8_t> DefaultPluginState(const std::string &pluginId)
{
    std::vector<uint8_t> state;
    std::string error;
    std::error_code ec;

    if (fs::exists(DefaultPluginSetting(pluginId), ec))
        ReadPluginSetting(DefaultPluginSetting(pluginId), state, error);

    return state;
}

/* ---------------------------------------- Drummer presets -------------------------------------- */

std::vector<Item> DrummerPresets(const std::string &drummerId)
{
    return List(Root() / "Drummer" / FileName(drummerId));
}

bool SaveDrummerPreset(const std::string &drummerId, const std::string &name, const DrummerParams &params, std::string &error)
{
    DrummerParams p { params };
    p.preset = name;
    Json j { Header("drummer", name) };
    j.set("drummer", drummerId);
    j.set("settings", DrummerParamsToJson(p));
    return Write(Root() / "Drummer" / FileName(drummerId) / (FileName(name) + ".json"), j, error);
}

bool ReadDrummerPreset(const fs::path &path, DrummerParams &params, std::string &error)
{
    Json j;

    if (!Read(path, "drummer", j, error))
        return false;

    params = DrummerFromJson(j["settings"]);
    params.preset = j["name"].string(path.stem().string());
    return true;
}

/* -------------------------------------------- Patches ------------------------------------------ */

std::vector<Item> Patches()
{
    return List(Root() / "Patches");
}

bool SavePatch(const std::string &name, const Json &patch, std::string &error)
{
    Json j { Header("patch", name) };
    j.set("patch", patch);
    return Write(Root() / "Patches" / (FileName(name) + ".json"), j, error);
}

bool ReadPatch(const fs::path &path, Json &patch, std::string &error)
{
    Json j;

    if (!Read(path, "patch", j, error))
        return false;

    patch = j["patch"];
    return true;
}

bool Delete(const fs::path &path, std::string &error)
{
    std::error_code ec;

    // Only what's ours
    const std::string root { fs::weakly_canonical(Root(), ec).string() + "/" };

    if (!fs::weakly_canonical(path, ec).string().starts_with(root) || path.extension() != ".json")
    {
        error = "Not a preset: " + path.string();
        return false;
    }

    if (!fs::remove(path, ec))
    {
        error = ec ? ec.message() : "It isn't there";
        return false;
    }

    return true;
}

}
