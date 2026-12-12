#include <UI/QuickHelp.h>
#include <UI/Tools.h>
#include <CZ/Marco/Roles/MHelpTag.h>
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

struct TipEntry
{
    CZWeak<AKNode> node;
    std::function<std::pair<std::string, std::string>()> tip;
};

std::unordered_map<const AKNode*, TipEntry> &Tips()
{
    static std::unordered_map<const AKNode*, TipEntry> tips;
    return tips;
}

// The node with a tooltip under the pointer (or a parent of what's under it)
AKNode *TipNode(std::pair<std::string, std::string> &tip)
{
    auto app { AKApp::Get() };
    AKScene *scene { app ? app->pointer().focus() : nullptr };
    AKNode *node { scene ? scene->pointerFocus() : nullptr };
    auto &tips { Tips() };

    for (; node; node = node->parent())
    {
        const auto it { tips.find(node) };

        if (it == tips.end())
            continue;

        if (it->second.node.get() != node)
        {
            tips.erase(it);
            continue;
        }

        tip = it->second.tip();

        if (!tip.first.empty())
            return node;
    }

    return nullptr;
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

void SetTip(AKNode *node, std::string name, std::string key)
{
    SetTipDynamic(node, [tip = std::pair { std::move(name), std::move(key) }]{ return tip; });
}

void SetTipDynamic(AKNode *node, std::function<std::pair<std::string, std::string>()> tip)
{
    if (node)
        Tips()[node] = { CZWeak<AKNode>(node), std::move(tip) };
}

void UpdateTip(bool pressed)
{
    static SkPoint last { -1e9f, -1e9f };
    static CZWeak<AKNode> lastNode;

    auto app { AKApp::Get() };

    if (!app)
        return;

    std::pair<std::string, std::string> tip;
    AKNode *node { TipNode(tip) };
    const SkPoint pos { app->pointer().pos() };
    const bool moved { pos != last || node != lastNode.get() };
    last = pos;
    lastNode.reset(node);

    // A press or a key: hidden, not again until the pointer moves
    if (pressed)
    {
        HoverTag().hide();
        return;
    }

    if (!moved)
        return;

    // A move: hidden, and shown once the pointer rests (if it's on one)
    if (!node)
    {
        HoverTag().hide();
        return;
    }

    HoverTag().rest(*node, tip.first, tip.second);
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
