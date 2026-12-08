#ifndef LV_CANVAS_H
#define LV_CANVAS_H

#include <CZ/AK/Nodes/AKBakeable.h>
#include <CZ/skia/core/SkCanvas.h>

namespace LV
{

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
    void bakeEvent(const CZ::AKBakeEvent &event) override;

private:
    uint64_t m_lastPressMs { 0 };
};

}

#endif
