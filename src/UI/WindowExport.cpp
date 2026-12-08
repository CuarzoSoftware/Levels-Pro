#include <UI/WindowExport.h>
#include <CZ/Marco/MApp.h>
#include <wayland-client.h>
#include <cstring>
#include "xdg-foreign-unstable-v2-client-protocol.h"

using namespace CZ;

namespace LV
{

static const wl_registry_listener RegistryListener {
    .global = [](void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t) {
        if (strcmp(interface, zxdg_exporter_v2_interface.name) == 0)
            static_cast<WindowExport*>(data)->bind(registry, name);
    },
    .global_remove = [](void *, wl_registry *, uint32_t) {}
};

static const zxdg_exported_v2_listener ExportedListener {
    .handle = [](void *data, zxdg_exported_v2 *, const char *handle) {
        static_cast<WindowExport*>(data)->setHandle(handle);
    }
};

WindowExport::WindowExport() noexcept
{
    auto app { MApp::Get() };

    if (!app || !app->wl.display)
        return;

    // A registry of its own: the globals come with Marco's next dispatch
    m_registry = wl_display_get_registry(app->wl.display);

    if (m_registry)
        wl_registry_add_listener(m_registry, &RegistryListener, this);
}

WindowExport::~WindowExport() noexcept
{
    if (m_exported)
        zxdg_exported_v2_destroy(m_exported);

    if (m_exporter)
        zxdg_exporter_v2_destroy(m_exporter);

    if (m_registry)
        wl_registry_destroy(m_registry);
}

void WindowExport::bind(wl_registry *registry, uint32_t name) noexcept
{
    if (!m_exporter)
        m_exporter = static_cast<zxdg_exporter_v2*>(wl_registry_bind(registry, name, &zxdg_exporter_v2_interface, 1));
}

bool WindowExport::exportSurface(wl_surface *surface) noexcept
{
    if (m_exported)
        return true;

    if (!m_exporter || !surface)
        return false;

    m_exported = zxdg_exporter_v2_export_toplevel(m_exporter, surface);

    if (m_exported)
        zxdg_exported_v2_add_listener(m_exported, &ExportedListener, this);

    return m_exported != nullptr;
}

std::string WindowExport::parentWindow() const noexcept
{
    return m_handle.empty() ? std::string() : "wayland:" + m_handle;
}

}
