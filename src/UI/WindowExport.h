#ifndef LV_WINDOWEXPORT_H
#define LV_WINDOWEXPORT_H

#include <cstdint>
#include <string>

struct wl_registry;
struct wl_surface;
struct zxdg_exporter_v2;
struct zxdg_exported_v2;

namespace LV
{

/**
 * @brief Exports a window (xdg-foreign v2) so other apps' windows can be its children.
 *
 * The portal's file chooser is one: given the handle ("wayland:<handle>" as its parent window),
 * the compositor keeps it over this window, as a child of it. Marco only imports handles.
 */
class WindowExport
{
public:
    WindowExport() noexcept;
    ~WindowExport() noexcept;

    /// Exports @p surface, the wl_surface of a mapped toplevel (again: nothing). False if not possible yet
    bool exportSurface(wl_surface *surface) noexcept;

    /// "wayland:<handle>", or empty until the compositor sends it (or if it can't export)
    std::string parentWindow() const noexcept;

    void bind(wl_registry *registry, uint32_t name) noexcept;
    void setHandle(const char *handle) noexcept { m_handle = handle ? handle : ""; }

private:
    wl_registry *m_registry {};
    zxdg_exporter_v2 *m_exporter {};
    zxdg_exported_v2 *m_exported {};
    std::string m_handle;
};

}

#endif
