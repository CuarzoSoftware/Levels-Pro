#include <UI/Widgets/Canvas.h>
#include <CZ/AK/AKApp.h>
#include <CZ/AK/AKScene.h>
#include <CZ/AK/Events/AKBakeEvent.h>
#include <CZ/Core/CZCore.h>
#include <CZ/Core/CZKeymap.h>
#include <CZ/Core/CZMouseSettings.h>
#include <CZ/Core/CZTime.h>
#include <CZ/Ream/RPass.h>
#include <linux/input-event-codes.h>
#include <cmath>

using namespace CZ;

namespace LV
{

void Canvas::bakeEvent(const AKBakeEvent &e)
{
    if (e.damage.isEmpty() && !e.changes.test(CHRedraw))
        return;

    const SkIRect full { SkIRect::MakeSize(worldRect().size()) };

    if (full.isEmpty())
        return;

    auto pass { e.surface->beginPass() };
    auto *c { pass->getCanvas() };
    c->save();
    c->clipIRect(full);
    c->clear(SK_ColorTRANSPARENT);
    m_opaque.setEmpty();
    m_invisible = false;
    draw(*c, SkSize::Make(SkIntToScalar(full.width()), SkIntToScalar(full.height())));
    c->restore();

    // What draw() said it painted (node coordinates, as the scene reads them)
    m_opaque.op(full, SkRegion::kIntersect_Op);
    opaqueRegion = m_opaque;

    if (m_invisible)
        invisibleRegion.setRect(full);
    else
        invisibleRegion.setEmpty();
    e.damage.op(full, SkRegion::kUnion_Op);
}

void Canvas::setOpaque(float radius) noexcept
{
    setOpaque(SkRect::Make(SkIRect::MakeSize(worldRect().size())), radius);
}

void Canvas::setOpaque(const SkRect &rect, float radius) noexcept
{
    // The whole pixels inside it, without its corners: a cross (as AKRoundSolidColor's)
    SkIRect in;
    rect.roundIn(&in);
    const int r { int(std::ceil(std::max(0.f, radius))) };

    if (in.isEmpty())
        return;

    if (r == 0)
    {
        m_opaque.op(in, SkRegion::kUnion_Op);
        return;
    }

    if (in.width() > 2 * r)
        m_opaque.op(SkIRect::MakeLTRB(in.left() + r, in.top(), in.right() - r, in.bottom()), SkRegion::kUnion_Op);

    if (in.height() > 2 * r)
        m_opaque.op(SkIRect::MakeLTRB(in.left(), in.top() + r, in.right(), in.bottom() - r), SkRegion::kUnion_Op);
}

SkPoint PointerPos(const AKNode &node) noexcept
{
    const SkPoint p { AKApp::Get()->pointer().pos() };
    return { p.x() - SkIntToScalar(node.worldRect().x()), p.y() - SkIntToScalar(node.worldRect().y()) };
}

void GrabPointer(AKNode &node, bool grab) noexcept
{
    if (!node.scene())
        return;

    if (grab)
        node.scene()->setPointerGrab(&node);
    else if (node.scene()->pointerGrab() == &node)
        node.scene()->setPointerGrab(nullptr);
}

bool DoubleClick::operator()() noexcept
{
    const UInt64 now { CZTime::Ms() };
    const bool twice { now - m_lastPressMs < CZMouseSettings::DoubleClickMs() };
    m_lastPressMs = twice ? 0 : now;
    return twice;
}

SkPoint Canvas::pointerPos() const noexcept
{
    return PointerPos(*this);
}

void Canvas::grabPointer(bool grab) noexcept
{
    GrabPointer(*this, grab);
}

bool Canvas::doubleClick() noexcept
{
    return m_doubleClick();
}

static bool Pressed(UInt32 a, UInt32 b) noexcept
{
    auto keymap { CZCore::Get()->keymap() };
    return keymap && (keymap->pressedKeys().contains(a) || keymap->pressedKeys().contains(b));
}

bool Canvas::Ctrl() noexcept { return Pressed(KEY_LEFTCTRL, KEY_RIGHTCTRL); }
bool Canvas::Shift() noexcept { return Pressed(KEY_LEFTSHIFT, KEY_RIGHTSHIFT); }
bool Canvas::Alt() noexcept { return Pressed(KEY_LEFTALT, KEY_RIGHTALT); }

}
