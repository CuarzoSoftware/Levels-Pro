#ifndef LV_CANVAS_H
#define LV_CANVAS_H

#include <CZ/AK/Nodes/AKBakeable.h>
#include <CZ/skia/core/SkCanvas.h>
#include <CZ/skia/core/SkRegion.h>

namespace LV
{

/// The pointer's position relative to @p node.
SkPoint PointerPos(const CZ::AKNode &node) noexcept;

/// Keeps the pointer events coming to @p node while dragging, wherever the pointer goes.
void GrabPointer(CZ::AKNode &node, bool grab) noexcept;

/// Tells the second press of a double click (call it once per press).
class DoubleClick
{
public:
    bool operator()() noexcept;
private:
    uint64_t m_lastPressMs { 0 };
};

/**
 * @brief A node drawn with Skia by its draw(), only when redraw() was called or it was resized.
 *
 * The base of every custom control: Kay keeps the result in a texture and composites it for free
 * while nothing changes (see AKBakeable).
 */
class Canvas : public CZ::AKBakeable
{
public:
    enum Changes
    {
        CHRedraw = AKBakeable::CHLast, ///< redraw() was called
        CHLast                         ///< Marker for subclass chaining.
    };

    explicit Canvas(CZ::AKNode *parent = nullptr) noexcept : AKBakeable(parent) {}

    /// Asks for draw() to be called on the next frame.
    void redraw() noexcept { addChange(CHRedraw); }

    /// The pointer's position relative to the node.
    SkPoint pointerPos() const noexcept;

    /// The node's size, in points.
    SkSize size() const noexcept { return SkSize::Make(SkIntToScalar(worldRect().width()), SkIntToScalar(worldRect().height())); }

    /// Keeps the pointer events coming to this node while dragging, wherever the pointer goes.
    void grabPointer(bool grab) noexcept;

    /// True for the second press of a double click on this node (call it once per press).
    bool doubleClick() noexcept;

    /// Whether a modifier key is held.
    static bool Ctrl() noexcept;
    static bool Shift() noexcept;
    static bool Alt() noexcept;

protected:
    /// Draws the whole node, in points (the canvas is scaled for the screen), over a transparent background.
    virtual void draw(SkCanvas &canvas, const SkSize &size) = 0;

    /**
     * @brief From draw(): what it painted opaque, so the scene draws nothing under it and doesn't
     *        blend it there.
     *
     * @p rect in points (by default the whole node), its corners rounded by @p radius (left out).
     * Forgotten each time it's drawn: call it again on each draw() that paints it.
     *
     * Worth it for large areas. Small controls are better left without: the scene works out the
     * regions of every node on each frame (more so as they move), which costs more than blending
     * a few pixels (measured on the Tracks area's headers).
     */
    void setOpaque(float radius = 0.f) noexcept;
    void setOpaque(const SkRect &rect, float radius = 0.f) noexcept;

    /// From draw(): it painted nothing this time (the scene skips it). Forgotten each time it's drawn.
    void setInvisible() noexcept { m_invisible = true; }
    void bakeEvent(const CZ::AKBakeEvent &event) override;

private:
    DoubleClick m_doubleClick;
    SkRegion m_opaque;
    bool m_invisible { false };
};

}

#endif
