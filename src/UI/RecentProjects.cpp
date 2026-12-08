#include <UI/RecentProjects.h>
#include <Core/Json.h>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace LV::RecentProjects
{

static fs::path File()
{
    const char *home { getenv("HOME") }, *xdg { getenv("XDG_STATE_HOME") };
    return (xdg && *xdg ? fs::path(xdg) : fs::path(home ? home : "/tmp") / ".local" / "state") / "levels-pro" / "recent.json";
}

static std::vector<fs::path> Read()
{
    std::ifstream in { File() };
    std::stringstream text;
    text << in.rdbuf();
    std::string error;
    const Json root { Json::Parse(text.str(), error) };
    std::vector<fs::path> paths;

    for (const Json &item : root["projects"].items())
        if (const std::string path { item.string() }; !path.empty())
            paths.emplace_back(path);

    return paths;
}

static void Write(const std::vector<fs::path> &paths)
{
    Json list { Json::Array() };

    for (const fs::path &p : paths)
        list.push(p.string());

    Json root { Json::Object() };
    root.set("projects", std::move(list));

    std::error_code ec;
    fs::create_directories(File().parent_path(), ec);
    std::ofstream { File() } << root.dump();
}

std::vector<fs::path> Get()
{
    std::vector<fs::path> paths { Read() };
    std::erase_if(paths, [](const fs::path &p){ std::error_code ec; return !fs::is_regular_file(p, ec); });
    return paths;
}

void Add(const fs::path &path)
{
    std::error_code ec;
    fs::path abs { fs::weakly_canonical(fs::absolute(path, ec), ec) };

    if (abs.empty())
        abs = path;

    std::vector<fs::path> paths { Read() };
    std::erase(paths, abs);
    paths.insert(paths.begin(), abs);

    if (paths.size() > Max)
        paths.resize(Max);

    Write(paths);
}

void Clear()
{
    Write({});
}

}
