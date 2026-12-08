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
    draw(*c, SkSize::Make(SkIntToScalar(full.width()), SkIntToScalar(full.height())));
    c->restore();
    e.damage.op(full, SkRegion::kUnion_Op);
}

SkPoint Canvas::pointerPos() const noexcept
{
    const SkPoint p { AKApp::Get()->pointer().pos() };
    return { p.x() - SkIntToScalar(worldRect().x()), p.y() - SkIntToScalar(worldRect().y()) };
}

void Canvas::grabPointer(bool grab) noexcept
{
    if (!scene())
        return;

    if (grab)
        scene()->setPointerGrab(this);
    else if (scene()->pointerGrab() == this)
        scene()->setPointerGrab(nullptr);
}

bool Canvas::doubleClick() noexcept
{
    const UInt64 now { CZTime::Ms() };
    const bool twice { now - m_lastPressMs < CZMouseSettings::DoubleClickMs() };
    m_lastPressMs = twice ? 0 : now;
    return twice;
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
