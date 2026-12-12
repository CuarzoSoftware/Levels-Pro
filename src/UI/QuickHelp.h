#ifndef LV_QUICKHELP_H
#define LV_QUICKHELP_H

#include <functional>
#include <string>

namespace CZ { class AKNode; }

namespace LV
{

/// What Quick Help says about something: a title, and what it does (and how).
struct HelpText
{
    std::string title, text;
    bool operator==(const HelpText &other) const noexcept = default;
};

/**
 * @brief What Quick Help says about each part of the interface.
 *
 * Views tell it once, when they're made. Quick Help then asks for the node under the pointer, or
 * the nearest of its parents that has something to say.
 */
namespace QuickHelp
{
    void Set(CZ::AKNode *node, std::string title, std::string text);

    /// For nodes made of several parts (the workspace, a ruler…): asked every time, it says what's under the pointer.
    void SetDynamic(CZ::AKNode *node, std::function<HelpText()> help);

    /// What to say about what's under the pointer now (empty if nothing).
    HelpText UnderPointer();

    /**
     * Its tooltip (Logic's help tag, Marco's MHelpTag): a name and its key, shown when the pointer
     * rests on it a second. For the controls with a key.
     */
    void SetTip(CZ::AKNode *node, std::string name, std::string key);

    /// A tooltip that changes (the tool buttons': the tool chosen).
    void SetTipDynamic(CZ::AKNode *node, std::function<std::pair<std::string, std::string>()> tip);

    /**
     * Shows the tooltip of what the pointer is on once it rests there, hides it when it moves, a
     * button is pressed or a key is. The windows call it every frame; @p pressed: a button or a
     * key went down since the last call.
     */
    void UpdateTip(bool pressed);
}

}

#endif
