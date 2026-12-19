#ifndef LV_PROJECTCHOOSER_H
#define LV_PROJECTCHOOSER_H

#include <UI/PluginWindows.h>
#include <UI/Widgets/Forms.h>
#include <CZ/AK/Nodes/AKScroll.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace LV
{

/// A track of a template: a software instrument with a built-in patch, an audio track, or a Drummer.
struct TemplateTrack
{
    enum class Kind { Instrument, Audio, Drummer };
    Kind kind;
    std::string name;  ///< Empty: the patch's (or the kind's) name
    std::string patch; ///< An instrument's built-in patch (if the CLAP one below is missing), or the drummer's id
    std::string clap {};  ///< An instrument's CLAP plug-in (its id), if it's installed
    std::string state {}; ///< Its state, loaded after it's made (e.g. ABSynth's "p preset" line)
};

/// What a new project starts with (Logic's templates), drawn as a tile of the Project Chooser.
struct ProjectTemplate
{
    enum class Glyph { Empty, Songwriter, Electronic, HipHop };
    std::string name;
    Glyph glyph;
    SkColor color;
    double tempo;
    std::vector<TemplateTrack> tracks; ///< None: the Create New Track dialog opens (Empty Project)

    static const std::vector<ProjectTemplate> &All();
};

/// A new project as chosen: its template and the Details.
struct NewProjectChoice
{
    const ProjectTemplate *projectTemplate { nullptr };
    double tempo { 120.0 };
    int sigNum { 4 }, sigDen { 4 };
    int keyRoot { 0 };
    bool keyMinor { false };
};

/**
 * @brief The Project Chooser, like Logic's: shown when the app starts without a project to open,
 *        and by File › New….
 *
 * [ New Project ][ (+)  (♪)  (≋)  (▦)                                    ]
 * [ Recent      ][ Empty Songwriter Electronic Hip Hop                   ]
 * [             ][                                                       ]
 * [ ▸ Details  (tempo, time signature, key)                              ]
 * [ Open an existing project…                        Cancel    Choose    ]
 *
 * Recent lists the projects opened or saved last (RecentProjects): a double click opens one.
 */
class ProjectChooser final : public ToolWindow
{
public:
    enum class Section { NewProject, Recent };

    ProjectChooser() noexcept;
    ~ProjectChooser() noexcept;

    /// Shows it at @p section (the recent projects listed again).
    void open(Section section) noexcept;

    /// A template was chosen (Choose, Enter or a double click).
    std::function<void(const NewProjectChoice &choice)> onNew;
    /// A recent project was chosen.
    std::function<void(const std::filesystem::path &path)> onOpen;
    /// Open an existing project… (the chooser stays open until one is opened).
    std::function<void()> onOpenOther;
    /// Cancel, Escape or the close button: closed without a choice.
    std::function<void()> onCancel;

    /// Closes it after a choice (onCancel isn't called).
    void finish() noexcept;

protected:
    void keyboardKeyEvent(const CZ::CZKeyboardKeyEvent &e) override;

private:
    class SidebarItem;
    class TemplateTile;
    class RecentRow;
    class DetailsHeader;

    void select(Section section) noexcept;
    void selectTemplate(size_t index) noexcept;
    void selectRecent(size_t index) noexcept;
    void listRecent() noexcept;
    void setDetailsShown(bool shown) noexcept;
    void choose() noexcept;
    void updateChoose() noexcept;
    void updateDetails() noexcept;

    Section m_section { Section::NewProject };
    size_t m_template { 0 };
    size_t m_recent { 0 };
    std::vector<std::filesystem::path> m_recentPaths;
    bool m_finishing { false };

    using Text = Forms::Label::Kind;

    CZ::AKContainer m_main { YGFlexDirectionRow, false, &body };
    CZ::AKSolidColor m_sidebar { 0xFF2B2B2B, &m_main };
    std::vector<std::unique_ptr<SidebarItem>> m_items;
    CZ::AKSolidColor m_sidebarLine { Theme::Divider, &m_main };

    CZ::AKContainer m_content { YGFlexDirectionColumn, false, &m_main };
    Forms::Label m_heading { "", Text::Title, &m_content };

    // New Project: the templates
    CZ::AKContainer m_templates { YGFlexDirectionRow, false, &m_content };
    std::vector<std::unique_ptr<TemplateTile>> m_tiles;

    // Recent
    CZ::AKScroll m_recentScroll { &m_content };
    CZ::AKContainer m_recentList { YGFlexDirectionColumn, false, &m_recentScroll };
    std::vector<std::unique_ptr<RecentRow>> m_rows;
    Forms::Label m_noRecent { "No Recent Projects", Text::Note, &m_content };

    // Details (New Project only)
    CZ::AKSolidColor m_detailsLine { Theme::Divider, &body };
    CZ::AKSolidColor m_details { 0xFF333333, &body };
    std::unique_ptr<DetailsHeader> m_detailsHeader; // ▸ Details, and what they are while closed
    CZ::AKContainer m_detailsBody { YGFlexDirectionColumn, false, &m_details };
    Forms::Row m_tempoRow { "Tempo:", 110.f, &m_detailsBody };
    CZ::AKNumberField m_tempo { 20, 400, 1, &m_tempoRow.controls };
    Forms::Label m_tempoUnit { "bpm", Text::Normal, &m_tempoRow.controls };
    Forms::Row m_signatureRow { "Time Signature:", 110.f, &m_detailsBody };
    Forms::PopUp<int> m_sigNum { 60.f, &m_signatureRow.controls };
    Forms::Label m_sigSlash { "/", Text::Normal, &m_signatureRow.controls };
    Forms::PopUp<int> m_sigDen { 60.f, &m_signatureRow.controls };
    Forms::Row m_keyRow { "Key Signature:", 110.f, &m_detailsBody };
    Forms::PopUp<int> m_keyRoot { 70.f, &m_keyRow.controls };
    Forms::PopUp<bool> m_keyMinor { 90.f, &m_keyRow.controls };
    bool m_detailsShown { false };

    CZ::AKSolidColor m_footerLine { Theme::Divider, &body };
    CZ::AKContainer m_footer { YGFlexDirectionRow, false, &body };
    Forms::Button m_openOther { "Open an existing project…", false, &m_footer };
    CZ::AKContainer m_footerSpace { YGFlexDirectionRow, false, &m_footer };
    Forms::Button m_cancel { "Cancel", false, &m_footer };
    Forms::Button m_choose { "Choose", true, &m_footer };

    NewProjectChoice m_choice; // The Details
};

}

#endif
