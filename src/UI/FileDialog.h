#ifndef LV_FILEDIALOG_H
#define LV_FILEDIALOG_H

#include <CZ/Core/CZObject.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace CZ { class CZBus; }
struct sd_bus_slot;
struct sd_bus_message;

namespace LV
{

/// The local path of a file:// URI (empty for anything else).
std::string UriToPath(std::string_view uri) noexcept;

/**
 * @brief The desktop's file chooser (the XDG desktop portal's FileChooser), to open and save files.
 *
 * One request at a time. The answer comes later, through the callback: the chosen files, or none
 * if the user cancelled (or there's no portal).
 */
class FileDialog final : public CZ::CZObject
{
public:
    struct Filter
    {
        std::string name;
        std::vector<std::string> globs; ///< "*.wav"…
    };

    using Callback = std::function<void(const std::vector<std::filesystem::path> &files)>;

    ~FileDialog() noexcept;

    bool open(const std::string &title, const std::string &acceptLabel, const std::vector<Filter> &filters, bool multiple, Callback callback) noexcept;
    /// @p folder: where it starts (empty: wherever the chooser likes).
    bool save(const std::string &title, const std::string &suggestedName, const std::vector<Filter> &filters, Callback callback,
              const std::filesystem::path &folder = {}) noexcept;
    bool busy() const noexcept { return m_busy; }

    /// The window the chooser opens over, as the portal names it ("wayland:<handle>"); empty: none
    std::string parentWindow;

private:
    bool request(const char *method, const std::string &title, const std::string &acceptLabel, const std::string &currentName,
                 const std::vector<Filter> &filters, bool multiple, Callback callback, const std::filesystem::path &folder = {}) noexcept;
    void response(sd_bus_message *m) noexcept;
    void end() noexcept;

    std::shared_ptr<CZ::CZBus> m_bus;
    sd_bus_slot *m_call {}, *m_response {};
    std::string m_requestPath;
    Callback m_callback;
    bool m_busy { false };
};

}

#endif
