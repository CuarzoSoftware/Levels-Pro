#include <UI/FileDialog.h>
#include <CZ/Core/CZBus.h>
#include <CZ/Core/CZTime.h>
#include <systemd/sd-bus.h>
#include <cstdio>
#include <cstring>

using namespace CZ;
namespace fs = std::filesystem;

namespace LV
{

static constexpr const char *PortalName { "org.freedesktop.portal.Desktop" };
static constexpr const char *PortalPath { "/org/freedesktop/portal/desktop" };

std::string UriToPath(std::string_view uri) noexcept
{
    if (!uri.starts_with("file://"))
        return {};

    uri.remove_prefix(7);

    // file://host/path: only local ones
    if (const auto slash { uri.find('/') }; slash == std::string_view::npos)
        return {};
    else
        uri.remove_prefix(slash);

    std::string path;

    for (size_t i = 0; i < uri.size(); i++)
    {
        if (uri[i] == '%' && i + 2 < uri.size() && std::isxdigit(static_cast<unsigned char>(uri[i + 1])) && std::isxdigit(static_cast<unsigned char>(uri[i + 2])))
        {
            path += char(std::stoi(std::string(uri.substr(i + 1, 2)), nullptr, 16));
            i += 2;
        }
        else
            path += uri[i];
    }

    return path;
}

FileDialog::~FileDialog() noexcept
{
    m_callback = nullptr;
    end();
}

void FileDialog::end() noexcept
{
    if (m_call)
        sd_bus_slot_unref(m_call);

    if (m_response)
        sd_bus_slot_unref(m_response);

    m_call = m_response = nullptr;
    m_requestPath.clear();
    m_busy = false;
}

bool FileDialog::open(const std::string &title, const std::string &acceptLabel, const std::vector<Filter> &filters, bool multiple, Callback callback) noexcept
{
    return request("OpenFile", title, acceptLabel, {}, filters, multiple, std::move(callback));
}

bool FileDialog::save(const std::string &title, const std::string &suggestedName, const std::vector<Filter> &filters, Callback callback,
                      const std::filesystem::path &folder) noexcept
{
    return request("SaveFile", title, "Save", suggestedName, filters, false, std::move(callback), folder);
}

bool FileDialog::request(const char *method, const std::string &title, const std::string &acceptLabel, const std::string &currentName,
                         const std::vector<Filter> &filters, bool multiple, Callback callback, const std::filesystem::path &folder) noexcept
{
    if (m_busy)
        return false;

    if (!m_bus)
        m_bus = CZBus::GetOrMakeUser();

    if (!m_bus)
    {
        fprintf(stderr, "cz-levels-pro: no session bus, can't open the file chooser\n");
        return false;
    }

    sd_bus *bus { m_bus->bus() };

    // The answer: a Response signal from the request object (its path comes with the call's reply)
    int ret { sd_bus_match_signal_async(bus, &m_response, PortalName, nullptr, "org.freedesktop.portal.Request", "Response",
        [](sd_bus_message *m, void *data, sd_bus_error*) -> int {
            static_cast<FileDialog*>(data)->response(m);
            return 0;
        }, nullptr, this) };

    sd_bus_message *m {};

    if (ret >= 0)
        ret = sd_bus_message_new_method_call(bus, &m, PortalName, PortalPath, "org.freedesktop.portal.FileChooser", method);

    // (parent window, title, options)
    if (ret >= 0) ret = sd_bus_message_append(m, "ss", parentWindow.c_str(), title.c_str());
    if (ret >= 0) ret = sd_bus_message_open_container(m, 'a', "{sv}");
    if (ret >= 0) ret = sd_bus_message_append(m, "{sv}", "handle_token", "s", ("levelspro" + std::to_string(CZTime::Ms())).c_str());
    if (ret >= 0) ret = sd_bus_message_append(m, "{sv}", "modal", "b", 1);
    if (ret >= 0) ret = sd_bus_message_append(m, "{sv}", "accept_label", "s", acceptLabel.c_str());

    if (ret >= 0 && strcmp(method, "OpenFile") == 0)
        ret = sd_bus_message_append(m, "{sv}", "multiple", "b", int(multiple));

    if (ret >= 0 && !currentName.empty())
        ret = sd_bus_message_append(m, "{sv}", "current_name", "s", currentName.c_str());

    // current_folder: a NUL terminated byte array
    if (ret >= 0 && !folder.empty())
    {
        const std::string f { folder.string() };
        ret = sd_bus_message_open_container(m, 'e', "sv");
        if (ret >= 0) ret = sd_bus_message_append(m, "s", "current_folder");
        if (ret >= 0) ret = sd_bus_message_open_container(m, 'v', "ay");
        if (ret >= 0) ret = sd_bus_message_append_array(m, 'y', f.c_str(), f.size() + 1);
        if (ret >= 0) ret = sd_bus_message_close_container(m);
        if (ret >= 0) ret = sd_bus_message_close_container(m);
    }

    // filters: a(sa(us)), each a name and its globs ((0, glob))
    if (ret >= 0 && !filters.empty())
    {
        ret = sd_bus_message_open_container(m, 'e', "sv");
        if (ret >= 0) ret = sd_bus_message_append(m, "s", "filters");
        if (ret >= 0) ret = sd_bus_message_open_container(m, 'v', "a(sa(us))");
        if (ret >= 0) ret = sd_bus_message_open_container(m, 'a', "(sa(us))");

        for (const Filter &f : filters)
        {
            if (ret >= 0) ret = sd_bus_message_open_container(m, 'r', "sa(us)");
            if (ret >= 0) ret = sd_bus_message_append(m, "s", f.name.c_str());
            if (ret >= 0) ret = sd_bus_message_open_container(m, 'a', "(us)");

            for (const std::string &glob : f.globs)
                if (ret >= 0)
                    ret = sd_bus_message_append(m, "(us)", 0u, glob.c_str());

            if (ret >= 0) ret = sd_bus_message_close_container(m);
            if (ret >= 0) ret = sd_bus_message_close_container(m);
        }

        if (ret >= 0) ret = sd_bus_message_close_container(m);
        if (ret >= 0) ret = sd_bus_message_close_container(m);
        if (ret >= 0) ret = sd_bus_message_close_container(m);
    }

    if (ret >= 0) ret = sd_bus_message_close_container(m);

    if (ret >= 0)
        ret = sd_bus_call_async(bus, &m_call, m, [](sd_bus_message *reply, void *data, sd_bus_error*) -> int {
            auto &self { *static_cast<FileDialog*>(data) };
            const char *path {};

            if (sd_bus_message_is_method_error(reply, nullptr) || sd_bus_message_read(reply, "o", &path) < 0 || !path)
            {
                const sd_bus_error *error { sd_bus_message_get_error(reply) };
                fprintf(stderr, "cz-levels-pro: the file chooser couldn't be opened: %s\n", error && error->message ? error->message : "bad reply");
                auto callback { std::move(self.m_callback) };
                self.end();

                if (callback)
                    callback({});

                return 0;
            }

            self.m_requestPath = path;
            return 0;
        }, this, 0);

    if (m)
        sd_bus_message_unref(m);

    if (ret < 0)
    {
        fprintf(stderr, "cz-levels-pro: the file chooser couldn't be asked for: %s\n", strerror(-ret));
        end();
        return false;
    }

    m_busy = true;
    m_callback = std::move(callback);
    sd_bus_flush(bus);
    return true;
}

void FileDialog::response(sd_bus_message *m) noexcept
{
    const char *path { sd_bus_message_get_path(m) };

    if (!m_busy || m_requestPath.empty() || !path || m_requestPath != path)
        return;

    UInt32 response { 2 };
    std::vector<fs::path> files;

    // (response, results): 0 if chosen, results["uris"] = as
    if (sd_bus_message_read(m, "u", &response) >= 0 && response == 0 && sd_bus_message_enter_container(m, 'a', "{sv}") >= 0)
    {
        while (sd_bus_message_enter_container(m, 'e', "sv") > 0)
        {
            const char *key {};

            if (sd_bus_message_read(m, "s", &key) >= 0 && key && std::string_view(key) == "uris" &&
                sd_bus_message_enter_container(m, 'v', "as") >= 0)
            {
                if (sd_bus_message_enter_container(m, 'a', "s") >= 0)
                {
                    const char *uri {};

                    while (sd_bus_message_read(m, "s", &uri) > 0)
                        if (const std::string file { UriToPath(uri) }; !file.empty())
                            files.emplace_back(file);

                    sd_bus_message_exit_container(m);
                }

                sd_bus_message_exit_container(m);
            }
            else
                sd_bus_message_skip(m, "v");

            sd_bus_message_exit_container(m);
        }
    }

    auto callback { std::move(m_callback) };
    end();

    if (callback)
        callback(files);
}

}
