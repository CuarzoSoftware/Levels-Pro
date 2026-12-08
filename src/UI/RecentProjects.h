#ifndef LV_RECENTPROJECTS_H
#define LV_RECENTPROJECTS_H

#include <filesystem>
#include <vector>

namespace LV
{

/**
 * @brief The projects opened or saved last, most recent first (File > Open Recent).
 *
 * Kept in $XDG_STATE_HOME/levels-pro/recent.json (~/.local/state), read again each time, so every
 * window and instance shares the same list.
 */
namespace RecentProjects
{
    inline constexpr size_t Max { 10 };

    /// The list, without the files that no longer exist
    std::vector<std::filesystem::path> Get();

    /// Puts @p path first (moving it if it was listed)
    void Add(const std::filesystem::path &path);

    void Clear();
}

}

#endif
