#ifndef LV_NEWTRACKDIALOG_H
#define LV_NEWTRACKDIALOG_H

#include <UI/PluginWindows.h>
#include <UI/Widgets/Forms.h>
#include <CZ/AK/Nodes/AKSegmentedControl.h>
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

/// A kind of track to create: its glyph and its options, framed in its color while chosen.
class TrackCard final : public CZ::AKCanvas
{
public:
    TrackCard(bool midi, CZ::AKNode *parent) noexcept;
    void setChosen(bool chosen) noexcept;

    CZ::CZSignal<> onChosen;
    CZ::CZSignal<> onDoubleClick;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;

private:
    bool m_midi, m_chosen { false };
};

/**
 * @brief The Create New Track dialog, like Logic's: a card per kind of track (MIDI: Software
 *        Instrument; Audio: Mic or Line), the details of the one chosen, and how many to create.
 *
 * [  (♪) MIDI          (|||) Audio       ]
 * [  Software Instrument  Mic or Line     ]
 * [ Details                               ]
 * [ Instrument: [Electric Piano     ⌃⌄]   ]
 * [ Number of tracks to create: [1][⌃⌄]  Cancel  Create ]
 */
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
    void choose(bool instrument) noexcept;
    void listInstruments() noexcept;

    NewTrackChoice m_choice;
    std::vector<PluginInfo> m_instruments; ///< CLAP instruments to offer
    std::function<void(const NewTrackChoice&)> m_onCreate;

    using Text = Forms::Label::Kind;
    CZ::AKContainer m_cards { YGFlexDirectionRow, false, &body };
    TrackCard m_midi { true, &m_cards }, m_audio { false, &m_cards };

    CZ::AKSolidColor m_details { 0xFF333333, &body };
    Forms::Label m_detailsTitle { "Details", Text::Title, &m_details };
    CZ::AKContainer m_columns { YGFlexDirectionRow, false, &m_details };
    CZ::AKContainer m_instrumentBox { YGFlexDirectionColumn, false, &m_columns };
    Forms::Label m_instrumentLabel { "Instrument:", Text::Normal, &m_instrumentBox };
    Forms::PopUp<std::pair<bool, std::string>> m_instrument { 250.f, &m_instrumentBox }; ///< Whether it's a CLAP one, and its id (else the patch's name)
    Forms::CheckBox m_library { "Open Library", &m_instrumentBox };
    CZ::AKContainer m_formatBox { YGFlexDirectionColumn, false, &m_columns };
    Forms::Label m_formatLabel { "Format:", Text::Normal, &m_formatBox };
    CZ::AKSegmentedControl m_format { { "Mono", "Stereo" }, &m_formatBox };
    CZ::AKContainer m_outputBox { YGFlexDirectionColumn, false, &m_columns };
    Forms::Label m_outputLabel { "Audio Output:", Text::Normal, &m_outputBox };
    Forms::Label m_output { "Stereo Out", Text::Value, &m_outputBox };

    CZ::AKSolidColor m_footerLine { Theme::Divider, &body };
    CZ::AKContainer m_footer { YGFlexDirectionRow, false, &body };
    Forms::Label m_countLabel { "Number of tracks to create:", Text::Normal, &m_footer };
    CZ::AKNumberField m_count { 1, 32, 0, &m_footer };
    CZ::AKContainer m_footerSpace { YGFlexDirectionRow, false, &m_footer };
    Forms::Button m_cancel { "Cancel", false, &m_footer };
    Forms::Button m_create { "Create", true, &m_footer };
};

}

#endif
