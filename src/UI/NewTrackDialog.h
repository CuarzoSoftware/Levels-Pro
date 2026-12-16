#ifndef LV_NEWTRACKDIALOG_H
#define LV_NEWTRACKDIALOG_H

#include <UI/PluginWindows.h>
#include <CZ/Marco/Roles/MMenu.h>
#include <UI/MenuGuard.h>
#include <CZ/Core/CZTimer.h>
#include <functional>
#include <optional>

namespace LV
{

/// What the Create New Track dialog was asked for.
struct NewTrackChoice
{
    bool instrument { true };            ///< A software instrument track (else an audio one)
    std::string patch;                   ///< Its built-in patch (empty: the CLAP instrument below)
    std::optional<PluginInfo> clap;      ///< Or a CLAP instrument
    bool stereo { false };               ///< An audio track's format
    int count { 1 };
    bool openLibrary { false };
};

/**
 * @brief The Create New Track dialog, like Logic's: a card per kind of track (MIDI: Software
 *        Instrument; Audio: Mic or Line), the details of the one chosen, and how many to create.
 *
 * [  (♪) MIDI          (|||) Audio       ]
 * [  Software Instrument  Mic or Line     ]
 * [ Details                               ]
 * [ Instrument: [Electric Piano     ⌃⌄]   ]
 * [ Number of tracks to create: [1]  Cancel  Create ]
 *
 * One node draws it all (cards, popups and buttons are drawn, as the Mixer's slots are).
 */
class NewTrackView final : public CZ::AKCanvas
{
public:
    explicit NewTrackView(CZ::AKNode *parent) noexcept;

    NewTrackChoice choice;
    std::vector<PluginInfo> instruments;  ///< CLAP instruments to offer
    std::function<void()> onCreate, onCancel;
    std::function<void(const std::vector<MenuItem>&, const SkRect &below)> showMenu;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;

private:
    struct Rects { SkRect midi, audio, midiOption, audioOption, popup, library, mono, stereo, count, minus, plus, cancel, create; };
    Rects rects(const SkSize &size) const noexcept;
    std::string instrumentName() const;
};

class NewTrackDialog final : public ToolWindow
{
public:
    NewTrackDialog() noexcept;

    /// Shows it with @p instruments to choose from; @p onCreate gets what was chosen.
    void open(const std::vector<PluginInfo> &plugins, std::function<void(const NewTrackChoice&)> onCreate) noexcept;

protected:
    void keyboardKeyEvent(const CZ::CZKeyboardKeyEvent &e) override;

private:
    void create() noexcept;
    NewTrackView m_view { &body };
    CZ::AKContainer m_anchor { YGFlexDirectionRow, false, this };
    CZ::MMenu m_menu;
    MenuGuard m_menuGuard { m_menu };
    std::function<void(const NewTrackChoice&)> m_onCreate;
    std::function<void()> m_pending; // Run by the timer, out of the event that asked for it
    CZ::CZTimer m_timer;
};

}

#endif
