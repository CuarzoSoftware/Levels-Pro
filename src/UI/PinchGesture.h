#ifndef LV_PINCHGESTURE_H
#define LV_PINCHGESTURE_H

#include <CZ/Core/CZObject.h>
#include <CZ/Core/CZSignal.h>

struct wl_registry;
struct zwp_pointer_gestures_v1;
struct zwp_pointer_gesture_pinch_v1;

namespace LV
{

/**
 * @brief Two finger pinches on the touchpad (the pointer-gestures protocol, which Marco doesn't
 *        deliver yet): onUpdate says by how much the fingers spread since the last time.
 *
 * Without the protocol nothing is ever notified.
 */
class PinchGesture final : public CZ::CZObject
{
public:
    PinchGesture() noexcept;
    ~PinchGesture() noexcept;

    CZ::CZSignal<> onBegin;
    CZ::CZSignal<double> onUpdate; ///< The factor since the last update (> 1: spreading)
    CZ::CZSignal<> onEnd;

    /* Used by the protocol's listeners */
    void bind(wl_registry *registry, uint32_t name) noexcept;
    void begin(uint32_t fingers) noexcept;
    void update(double scale) noexcept;
    void end() noexcept;

private:
    wl_registry *m_registry {};
    zwp_pointer_gestures_v1 *m_gestures {};
    zwp_pointer_gesture_pinch_v1 *m_pinch {};
    double m_scale { 1.0 };
    bool m_active { false };
};

}

#endif
