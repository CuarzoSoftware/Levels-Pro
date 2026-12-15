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

    // Tooltips (Logic's help tags): Marco's, see MHelpTag::Set()
}

}

#endif
