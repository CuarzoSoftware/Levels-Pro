#ifndef LV_TOOLKIND_H
#define LV_TOOLKIND_H

#include <cstdint>

namespace LV
{

/**
 * @brief The tools of the Tracks area (Logic's Tool menu), in the menu's order.
 *
 * There are two at once: the Left-click tool and the Control-click tool (used while ⌃ is held
 * when pressing). The pointer takes the tool's shape over the workspace.
 */
enum class Tool : uint8_t
{
    Pointer, Pencil, Eraser, Text, Scissors, Join, Solo, Mute, Zoom, Fade, Gain,
    AutoSelect, AutoCurve, Marquee, Flex, Slip, Rotate, Count
};

inline constexpr int ToolCount { int(Tool::Count) };

/// The tools at hand (Logic's Tool menus): the Left-click tool, the Control-click one (⌃ held
/// when pressing) and the Right-click one (Settings › General › Right Mouse Button: Is Assignable
/// to a Tool).
enum class ToolSlot : uint8_t { Left, Command, Right };

/// The id of the Loop pointer's image (ShowCursorImage()), after the tools'.
inline constexpr int LoopPointerImage { 100 };

struct ToolInfo
{
    const char *name;   ///< "Pencil Tool"
    const char *key;    ///< In the Tool menu: "P", "⇧T" (empty: none)
    uint32_t code;      ///< Its evdev key code (0: none)
    bool shift;         ///< With Shift
    const char *help;   ///< What it does (Quick Help)
};

}

#endif
