#ifndef LV_TOOLS_H
#define LV_TOOLS_H

#include <UI/ToolKind.h>
#include <CZ/Marco/Roles/MMenu.h>
#include <CZ/skia/core/SkCanvas.h>
#include <cstdint>
#include <functional>
#include <memory>

namespace CZ { class RImage; }

namespace LV
{

const ToolInfo &Info(Tool tool) noexcept;

/// The tool a key chooses while the Tool menu is open, or Tool::Count.
Tool ToolForKey(uint32_t code, bool shift) noexcept;

/// The tool's icon, drawn to fit @p box: white with a dark outline (on any background, like the cursor).
void DrawToolIcon(SkCanvas &c, Tool tool, const SkRect &box);

/// The icon as an image for menus (16 pt at the densest screen's scale).
std::shared_ptr<CZ::RImage> ToolIconImage(Tool tool);

/// A menu icon: a rounded square of @p color (the Color menus).
std::shared_ptr<CZ::RImage> SwatchImage(SkColor color);

/// A track icon (TrackIcon::Kind @p kind, as an int) in @p color, for menus.
std::shared_ptr<CZ::RImage> TrackIconImage(int kind, SkColor color);

/**
 * @brief Sets the pointer to the tool's shape (an image; the Pointer tool clears it). The Marquee
 *        tool is a crosshair, the Text tool an I-beam and the Zoom tool a magnifier: standard shapes
 *        when there's no cursor image support.
 */
void ShowToolCursor(Tool tool);

/// Sets the cursor to an image drawn by @p draw in a 24 pt box, pointing at @p hotspot. @p id
/// says what it is: shown already, it isn't drawn again.
void ShowCursorImage(int id, const std::function<void(SkCanvas &)> &draw, SkIPoint hotspot);

/// Back to the cursor shapes of the nodes.
void ClearCursorImage();

/// The app's help tag (macOS's tooltip): a control's name and key after the pointer rests on it a second.
CZ::MHelpTag &HoverTag();

/// The cursor shape to use for @p tool where images aren't set.
CZ::CZCursorShape ToolCursorShape(Tool tool) noexcept;

/// The Tool menu: a key chooses a tool while it's open (Logic's: P for the Pencil…).
class ToolMenu final : public CZ::MMenu
{
public:
    std::function<bool(uint32_t code, bool shift)> onKey;

protected:
    void keyboardKeyEvent(const CZ::CZKeyboardKeyEvent &e) override;
};

}

#endif
