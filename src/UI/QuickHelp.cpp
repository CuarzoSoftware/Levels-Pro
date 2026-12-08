#include <UI/QuickHelp.h>
#include <CZ/AK/AKApp.h>
#include <CZ/AK/AKScene.h>
#include <CZ/AK/Nodes/AKNode.h>
#include <CZ/Core/CZWeak.h>
#include <unordered_map>

using namespace CZ;

namespace LV::QuickHelp
{

namespace
{

struct Entry
{
    CZWeak<AKNode> node; // To tell a node gone from another made at the same address
    std::function<HelpText()> help;
};

std::unordered_map<const AKNode*, Entry> &Entries()
{
    static std::unordered_map<const AKNode*, Entry> entries;
    return entries;
}

}

void Set(AKNode *node, std::string title, std::string text)
{
    SetDynamic(node, [help = HelpText { std::move(title), std::move(text) }]{ return help; });
}

void SetDynamic(AKNode *node, std::function<HelpText()> help)
{
    if (node)
        Entries()[node] = { CZWeak<AKNode>(node), std::move(help) };
}

HelpText UnderPointer()
{
    auto app { AKApp::Get() };
    AKScene *scene { app ? app->pointer().focus() : nullptr };
    AKNode *node { scene ? scene->pointerFocus() : nullptr };
    auto &entries { Entries() };

    for (; node; node = node->parent())
    {
        const auto it { entries.find(node) };

        if (it == entries.end())
            continue;

        // A node that's gone: whatever is at its address now isn't it
        if (it->second.node.get() != node)
        {
            entries.erase(it);
            continue;
        }

        if (HelpText help { it->second.help() }; !help.title.empty() || !help.text.empty())
            return help;
    }

    return {};
}

}
