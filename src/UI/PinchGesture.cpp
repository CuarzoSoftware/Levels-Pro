#include <UI/PinchGesture.h>
#include <CZ/Marco/MApp.h>
#include <wayland-client.h>
#include <cstring>
#include "pointer-gestures-unstable-v1-client-protocol.h"

using namespace CZ;

namespace LV
{

static const wl_registry_listener RegistryListener {
    .global = [](void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t) {
        if (strcmp(interface, zwp_pointer_gestures_v1_interface.name) == 0)
            static_cast<PinchGesture*>(data)->bind(registry, name);
    },
    .global_remove = [](void *, wl_registry *, uint32_t) {}
};

static const zwp_pointer_gesture_pinch_v1_listener PinchListener {
    .begin = [](void *data, zwp_pointer_gesture_pinch_v1 *, uint32_t, uint32_t, wl_surface *, uint32_t fingers) {
        static_cast<PinchGesture*>(data)->begin(fingers);
    },
    .update = [](void *data, zwp_pointer_gesture_pinch_v1 *, uint32_t, wl_fixed_t, wl_fixed_t, wl_fixed_t scale, wl_fixed_t) {
        static_cast<PinchGesture*>(data)->update(wl_fixed_to_double(scale));
    },
    .end = [](void *data, zwp_pointer_gesture_pinch_v1 *, uint32_t, uint32_t, int32_t) {
        static_cast<PinchGesture*>(data)->end();
    }
};

PinchGesture::PinchGesture() noexcept
{
    auto app { MApp::Get() };

    if (!app || !app->wl.display)
        return;

    // A registry of its own: the globals come with Marco's next dispatch
    m_registry = wl_display_get_registry(app->wl.display);

    if (m_registry)
        wl_registry_add_listener(m_registry, &RegistryListener, this);
}

PinchGesture::~PinchGesture() noexcept
{
    if (m_pinch)
        zwp_pointer_gesture_pinch_v1_destroy(m_pinch);

    if (m_gestures)
        zwp_pointer_gestures_v1_destroy(m_gestures);

    if (m_registry)
        wl_registry_destroy(m_registry);
}

void PinchGesture::bind(wl_registry *registry, uint32_t name) noexcept
{
    auto app { MApp::Get() };

    if (m_gestures || !app || !app->wl.pointer.get())
        return;

    m_gestures = static_cast<zwp_pointer_gestures_v1*>(wl_registry_bind(registry, name, &zwp_pointer_gestures_v1_interface, 1));

    if (!m_gestures)
        return;

    m_pinch = zwp_pointer_gestures_v1_get_pinch_gesture(m_gestures, app->wl.pointer.get());

    if (m_pinch)
        zwp_pointer_gesture_pinch_v1_add_listener(m_pinch, &PinchListener, this);
}

void PinchGesture::begin(uint32_t fingers) noexcept
{
    // More fingers are the desktop's gestures
    m_active = fingers == 2;
    m_scale = 1.0;

    if (m_active)
        onBegin.notify();
}

void PinchGesture::update(double scale) noexcept
{
    if (!m_active || scale <= 0.0)
        return;

    const double factor { scale / m_scale };
    m_scale = scale;

    if (factor != 1.0)
        onUpdate.notify(factor);
}

void PinchGesture::end() noexcept
{
    if (!m_active)
        return;

    m_active = false;
    onEnd.notify();
}

}
