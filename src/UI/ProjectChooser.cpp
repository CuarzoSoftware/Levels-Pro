#include <UI/ProjectChooser.h>
#include <UI/QuickHelp.h>
#include <UI/RecentProjects.h>
#include <Model/Project.h>
#include <CZ/Core/CZTimer.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkRRect.h>
#include <linux/input-event-codes.h>
#include <cstdlib>
#include <format>

using namespace CZ;
using namespace LV::Theme;
namespace fs = std::filesystem;

namespace LV
{

static constexpr float SidebarWidth { 180.f };
static constexpr float TileSize     { 112.f }; // The icon
static constexpr float TileWidth    { 132.f }; // With room for the name
static constexpr float RowHeight    { 46.f };
static constexpr SkColor WindowBackground { 0xFF3C3C3C }; // ToolWindow's
static constexpr SkColor Selection  { 0xFF4A4A4C };
static constexpr SkColor SelectionFocused { 0xFF2F5F99 };

/* ------------------------------------------ Templates ------------------------------------------ */

const std::vector<ProjectTemplate> &ProjectTemplate::All()
{
    using K = TemplateTrack::Kind;
    using G = ProjectTemplate::Glyph;

    // Logic's: an empty project (then the Create New Track dialog), and a few to start a song with
    static const std::vector<ProjectTemplate> all {
        { "Empty Project", G::Empty, 0xFF5A5A5C, 120.0, {} },
        { "Songwriter", G::Songwriter, 0xFFC9822B, 92.0, {
            { K::Drummer, "", "nora" },
            { K::Instrument, "Piano", "Electric Piano", "org.cuarzo.audiobox.piano" },  // ABSampledPiano
            { K::Instrument, "Bass", "Synth Bass", "org.cuarzo.audiobox.synth", "audiobox-synth 1\np Finger Bass\n" }, // ABSynth
            { K::Audio, "Guitar", "" },
            { K::Audio, "Vocals", "" } } },
        { "Electronic", G::Electronic, 0xFF7A49D6, 124.0, {
            { K::Instrument, "Drums", "Electronic Kit" },
            { K::Instrument, "Bass", "Sub Bass" },
            { K::Instrument, "Pad", "Warm Pad" },
            { K::Instrument, "Lead", "Pluck" } } },
        { "Hip Hop", G::HipHop, 0xFFD0453A, 90.0, {
            { K::Instrument, "Drums", "Tight Kit" },
            { K::Instrument, "808", "Sub Bass" },
            { K::Instrument, "Keys", "Bell Piano" },
            { K::Audio, "Vocals", "" } } },
    };

    return all;
}

static void DrawGlyph(SkCanvas &c, ProjectTemplate::Glyph glyph, const SkRect &r)
{
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(SK_ColorWHITE);
    const float cx { r.centerX() }, cy { r.centerY() }, u { r.width() / 112.f };

    switch (glyph)
    {
    case ProjectTemplate::Glyph::Empty:
    {
        // A blank page with a plus
        SkPaint page { p };
        page.setColor(0xFFEDEDED);
        const SkRect sheet { SkRect::MakeXYWH(cx - 26.f * u, cy - 34.f * u, 52.f * u, 68.f * u) };
        c.drawRRect(SkRRect::MakeRectXY(sheet, 4.f * u, 4.f * u), page);
        p.setColor(0xFF8A8A8C);
        p.setStrokeWidth(4.f * u);
        p.setStrokeCap(SkPaint::kRound_Cap);
        c.drawLine(cx, cy - 12.f * u, cx, cy + 12.f * u, p);
        c.drawLine(cx - 12.f * u, cy, cx + 12.f * u, cy, p);
        break;
    }
    case ProjectTemplate::Glyph::Songwriter:
    {
        // A microphone
        c.drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(cx - 12.f * u, cy - 34.f * u, 24.f * u, 42.f * u), 12.f * u, 12.f * u), p);
        SkPaint stroke { p };
        stroke.setStyle(SkPaint::kStroke_Style);
        stroke.setStrokeWidth(4.f * u);
        stroke.setStrokeCap(SkPaint::kRound_Cap);
        c.drawArc(SkRect::MakeXYWH(cx - 20.f * u, cy - 14.f * u, 40.f * u, 36.f * u), 0.f, 180.f, false, stroke);
        c.drawLine(cx, cy + 22.f * u, cx, cy + 32.f * u, stroke);
        c.drawLine(cx - 12.f * u, cy + 33.f * u, cx + 12.f * u, cy + 33.f * u, stroke);
        break;
    }
    case ProjectTemplate::Glyph::Electronic:
    {
        // A wave over keys
        SkPaint stroke { p };
        stroke.setStyle(SkPaint::kStroke_Style);
        stroke.setStrokeWidth(4.f * u);
        stroke.setStrokeCap(SkPaint::kRound_Cap);
        stroke.setStrokeJoin(SkPaint::kRound_Join);
        SkPathBuilder wave;
        wave.moveTo(cx - 32.f * u, cy - 14.f * u);
        wave.lineTo(cx - 16.f * u, cy - 30.f * u);
        wave.lineTo(cx, cy - 14.f * u);
        wave.lineTo(cx + 16.f * u, cy - 30.f * u);
        wave.lineTo(cx + 32.f * u, cy - 14.f * u);
        c.drawPath(wave.detach(), stroke);

        for (int i = 0; i < 5; i++)
            c.drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(cx - 33.f * u + float(i) * 13.5f * u, cy - 2.f * u, 12.f * u, 32.f * u), 2.f * u, 2.f * u), p);

        SkPaint black { p };
        black.setColor(0xFF2A2A2A);

        for (int i : { 0, 1, 3 })
            c.drawRect(SkRect::MakeXYWH(cx - 24.f * u + float(i) * 13.5f * u, cy - 2.f * u, 7.f * u, 18.f * u), black);
        break;
    }
    case ProjectTemplate::Glyph::HipHop:
    {
        // Pads
        for (int row = 0; row < 3; row++)
            for (int col = 0; col < 3; col++)
            {
                SkPaint pad { p };
                pad.setColor((row + col) % 3 == 0 ? 0xFFFFFFFF : 0xB3FFFFFF);
                c.drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(cx - 30.f * u + float(col) * 21.f * u, cy - 30.f * u + float(row) * 21.f * u,
                                                                 18.f * u, 18.f * u), 4.f * u, 4.f * u), pad);
            }
        break;
    }
    }
}

/* ----------------------------------------- SidebarItem ----------------------------------------- */

class ProjectChooser::SidebarItem final : public AKCanvas
{
public:
    SidebarItem(const std::string &title, Section section, ProjectChooser &chooser, AKNode *parent) noexcept :
        AKCanvas(parent), m_title(title), m_section(section), m_chooser(chooser)
    {
        layout().setHeight(28.f);
        layout().setFlexShrink(0.f);
    }

    void setSelected(bool selected) noexcept { if (m_selected != selected) { m_selected = selected; redraw(); } }

protected:
    void draw(SkCanvas &c, const SkSize &s) override
    {
        c.clear(0xFF2B2B2B);

        if (m_selected)
            FillRRect(c, SkRect::MakeXYWH(8.f, 2.f, s.width() - 16.f, s.height() - 4.f), 5.f, Selection);

        // Its icon: a plus (New Project) or a clock (Recent), in a circle's outline
        SkPaint p;
        p.setAntiAlias(true);
        p.setColor(m_selected ? Theme::Text : Theme::Glyph);
        p.setStyle(SkPaint::kStroke_Style);
        p.setStrokeWidth(1.5f);
        p.setStrokeCap(SkPaint::kRound_Cap);
        const float cx { 27.f }, cy { s.height() * 0.5f };
        c.drawCircle(cx, cy, 7.5f, p);

        if (m_section == Section::NewProject)
        {
            c.drawLine(cx - 3.5f, cy, cx + 3.5f, cy, p);
            c.drawLine(cx, cy - 3.5f, cx, cy + 3.5f, p);
        }
        else
        {
            c.drawLine(cx, cy, cx, cy - 4.5f, p);
            c.drawLine(cx, cy, cx + 3.f, cy + 1.5f, p);
        }

        const SkFont font { Font(13.f, m_selected ? Weight::Medium : Weight::Regular) };
        DrawText(c, m_title, 42.f, CenterBaseline(font, 0.f, s.height()), font, Theme::Text);
    }

    void pointerButtonEvent(const CZPointerButtonEvent &e) override
    {
        AKCanvas::pointerButtonEvent(e);

        if (e.pressed && e.button == BTN_LEFT)
            m_chooser.select(m_section);
    }

private:
    std::string m_title;
    Section m_section;
    ProjectChooser &m_chooser;
    bool m_selected { false };
};

/* ----------------------------------------- TemplateTile ---------------------------------------- */

class ProjectChooser::TemplateTile final : public AKCanvas
{
public:
    TemplateTile(size_t index, ProjectChooser &chooser, AKNode *parent) noexcept :
        AKCanvas(parent), m_index(index), m_chooser(chooser)
    {
        layout().setWidth(TileWidth);
        layout().setHeight(TileSize + 40.f);
        layout().setFlexShrink(0.f);
    }

    void setSelected(bool selected) noexcept { if (m_selected != selected) { m_selected = selected; redraw(); } }

protected:
    void draw(SkCanvas &c, const SkSize &s) override
    {
        c.clear(WindowBackground);
        const ProjectTemplate &t { ProjectTemplate::All()[m_index] };
        const SkRect icon { SkRect::MakeXYWH((s.width() - TileSize) * 0.5f, 4.f, TileSize, TileSize) };

        // Selected: a rounded highlight behind the icon and its name, as in Logic
        if (m_selected)
            FillRRect(c, SkRect::MakeXYWH(0.f, 0.f, s.width(), s.height()), 8.f, Selection);

        FillRRect(c, icon.makeInset(6.f, 6.f), 14.f, t.color);
        DrawGlyph(c, t.glyph, icon.makeInset(6.f, 6.f));

        const SkFont font { Font(12.f, m_selected ? Weight::Medium : Weight::Regular) };
        const SkRect name { SkRect::MakeXYWH(6.f, TileSize + 12.f, s.width() - 12.f, 20.f) };

        if (m_selected)
            FillRRect(c, SkRect::MakeXYWH(name.centerX() - TextWidth(t.name, font) * 0.5f - 6.f, name.top(), TextWidth(t.name, font) + 12.f, name.height()), 5.f, SelectionFocused);

        DrawText(c, t.name, name.centerX(), CenterBaseline(font, name.top(), name.height()), font, Theme::Text, Align::Center);
    }

    void pointerButtonEvent(const CZPointerButtonEvent &e) override
    {
        AKCanvas::pointerButtonEvent(e);

        if (!e.pressed || e.button != BTN_LEFT)
            return;

        m_chooser.selectTemplate(m_index);

        if (doubleClick())
            m_chooser.choose();
    }

private:
    size_t m_index;
    ProjectChooser &m_chooser;
    bool m_selected { false };
};

/* ------------------------------------------ RecentRow ------------------------------------------ */

class ProjectChooser::RecentRow final : public AKCanvas
{
public:
    RecentRow(size_t index, const fs::path &path, ProjectChooser &chooser, AKNode *parent) noexcept :
        AKCanvas(parent), m_index(index), m_path(path), m_chooser(chooser)
    {
        layout().setHeight(RowHeight);
        layout().setFlexShrink(0.f);
    }

    void setSelected(bool selected) noexcept { if (m_selected != selected) { m_selected = selected; redraw(); } }

protected:
    void draw(SkCanvas &c, const SkSize &s) override
    {
        c.clear(WindowBackground);

        if (m_selected)
            FillRRect(c, SkRect::MakeXYWH(0.f, 1.f, s.width(), s.height() - 2.f), 6.f, SelectionFocused);

        // A project's icon: a page with a waveform
        const SkRect page { SkRect::MakeXYWH(12.f, 8.f, 24.f, 30.f) };
        FillRRect(c, page, 3.f, 0xFFE6E6E6);
        SkPaint wave;
        wave.setAntiAlias(true);
        wave.setColor(Accent);
        wave.setStrokeWidth(2.f);
        wave.setStrokeCap(SkPaint::kRound_Cap);
        static constexpr float Heights[] { 4.f, 10.f, 16.f, 8.f, 12.f };

        for (int i = 0; i < 5; i++)
        {
            const float x { page.left() + 5.f + float(i) * 3.5f };
            c.drawLine(x, page.centerY() - Heights[i] * 0.5f, x, page.centerY() + Heights[i] * 0.5f, wave);
        }

        // The project's name (its file's, without the extension) and where it is
        const SkFont name { Font(13.f, Weight::Medium) }, where { Font(11.f) };
        const float textX { 48.f }, textW { s.width() - textX - 12.f };
        std::string folder { m_path.parent_path().string() };

        if (const char *home { getenv("HOME") }; home && *home && folder.starts_with(home))
            folder = "~" + folder.substr(std::string(home).size());

        DrawText(c, Elide(m_path.stem().string(), name, textW), textX, 20.f, name, Theme::Text);
        DrawText(c, Elide(folder, where, textW), textX, 36.f, where, m_selected ? 0xFFDCE6F2 : TextTertiary);
    }

    void pointerButtonEvent(const CZPointerButtonEvent &e) override
    {
        AKCanvas::pointerButtonEvent(e);

        if (!e.pressed || e.button != BTN_LEFT)
            return;

        m_chooser.selectRecent(m_index);

        if (doubleClick())
            m_chooser.choose();
    }

private:
    size_t m_index;
    fs::path m_path;
    ProjectChooser &m_chooser;
    bool m_selected { false };
};

/* ---------------------------------------- DetailsHeader ---------------------------------------- */

class ProjectChooser::DetailsHeader final : public AKCanvas
{
public:
    DetailsHeader(ProjectChooser &chooser, AKNode *parent) noexcept : AKCanvas(parent), m_chooser(chooser)
    {
        layout().setHeight(30.f);
        layout().setFlexShrink(0.f);
    }

    void set(bool open, const std::string &summary) noexcept { m_open = open; m_summary = summary; redraw(); }

protected:
    void draw(SkCanvas &c, const SkSize &s) override
    {
        c.clear(0xFF333333);

        // ▸ / ▾
        SkPaint p;
        p.setAntiAlias(true);
        p.setColor(Glyph);
        SkPathBuilder tri;
        const float x { 18.f }, y { s.height() * 0.5f };

        if (m_open)
        {
            tri.moveTo(x - 4.5f, y - 2.5f);
            tri.lineTo(x + 4.5f, y - 2.5f);
            tri.lineTo(x, y + 3.5f);
        }
        else
        {
            tri.moveTo(x - 2.5f, y - 4.5f);
            tri.lineTo(x + 3.5f, y);
            tri.lineTo(x - 2.5f, y + 4.5f);
        }

        tri.close();
        c.drawPath(tri.detach(), p);

        const SkFont font { Font(12.f, Weight::Medium) }, note { Font(11.f) };
        DrawText(c, "Details", 30.f, CenterBaseline(font, 0.f, s.height()), font, Theme::Text);

        // Closed: what they are
        if (!m_open)
            DrawText(c, m_summary, 30.f + TextWidth("Details", font) + 12.f, CenterBaseline(note, 0.f, s.height()), note, TextTertiary);
    }

    void pointerButtonEvent(const CZPointerButtonEvent &e) override
    {
        AKCanvas::pointerButtonEvent(e);

        if (e.pressed && e.button == BTN_LEFT)
            m_chooser.setDetailsShown(!m_open);
    }

private:
    ProjectChooser &m_chooser;
    std::string m_summary;
    bool m_open { false };
};

/* ---------------------------------------- ProjectChooser --------------------------------------- */

ProjectChooser::ProjectChooser() noexcept : ToolWindow("Choose a Project", 820, 560)
{
    setWindowTitle("Choose a Project");
    setMinSize(SkISize::Make(640, 440));
    setKeyboardFocusable(true);
    QuickHelp::Set(&body, "Project Chooser", "New Project: a template to start from (Empty Project asks for the first tracks). "
                   "Recent: the projects opened last. Details: the new project's tempo, time signature and key.");

    // Its close button is Cancel
    onMappedChanged.subscribe(this, [this]{
        if (!mapped() && !m_finishing && onCancel)
            onCancel();

        m_finishing = false;
    });

    m_main.layout().setFlex(1.f);
    m_main.layout().setMinHeight(0.f);

    // Sidebar
    m_sidebar.layout().setWidth(SidebarWidth);
    m_sidebar.layout().setFlexShrink(0.f);
    m_sidebar.layout().setFlexDirection(YGFlexDirectionColumn);
    m_sidebar.layout().setPadding(YGEdgeTop, 10.f);
    m_sidebar.layout().setGap(YGGutterRow, 2.f);
    m_items.emplace_back(std::make_unique<SidebarItem>("New Project", Section::NewProject, *this, &m_sidebar));
    m_items.emplace_back(std::make_unique<SidebarItem>("Recent", Section::Recent, *this, &m_sidebar));
    m_sidebarLine.layout().setWidth(1.f);
    m_sidebarLine.layout().setFlexShrink(0.f);

    // Content
    m_content.layout().setFlex(1.f);
    m_content.layout().setMinWidth(0.f);
    m_content.layout().setPadding(YGEdgeAll, 20.f);
    m_content.layout().setGap(YGGutterRow, 14.f);
    m_heading.setFontSize(15.f);

    m_templates.layout().setFlexWrap(YGWrapWrap);
    m_templates.layout().setGap(YGGutterAll, 14.f);

    for (size_t i = 0; i < ProjectTemplate::All().size(); i++)
        m_tiles.emplace_back(std::make_unique<TemplateTile>(i, *this, &m_templates));

    m_recentScroll.layout().setFlex(1.f);
    m_recentScroll.layout().setMinHeight(0.f);
    m_recentList.layout().setGap(YGGutterRow, 2.f);
    m_noRecent.layout().setAlignSelf(YGAlignCenter);
    m_noRecent.layout().setMargin(YGEdgeTop, 40.f);

    // Details
    m_detailsLine.layout().setHeight(1.f);
    m_detailsLine.layout().setFlexShrink(0.f);
    m_details.layout().setFlexDirection(YGFlexDirectionColumn);
    m_details.layout().setFlexShrink(0.f);
    m_detailsHeader = std::make_unique<DetailsHeader>(*this, &m_details);
    m_detailsHeader->insertBefore(&m_detailsBody);
    m_detailsBody.layout().setPadding(YGEdgeHorizontal, 20.f);
    m_detailsBody.layout().setPadding(YGEdgeBottom, 14.f);
    m_detailsBody.layout().setGap(YGGutterRow, 8.f);

    m_tempo.setStep(1, 0.1);
    m_tempo.setDefaultValue(120);
    m_tempo.onValueChanged.subscribe(this, [this](double bpm){ m_choice.tempo = bpm; updateDetails(); });

    std::vector<Forms::Choice<int>> nums, dens, roots;

    for (int num = 1; num <= 16; num++)
        nums.push_back({ std::to_string(num), num });

    for (const int den : { 2, 4, 8, 16 })
        dens.push_back({ std::to_string(den), den });

    for (int root = 0; root < 12; root++)
    {
        const std::string name { Project::KeyName(root, false) };
        roots.push_back({ name.substr(0, name.find(' ')), root });
    }

    m_sigNum.setChoices(nums, 4);
    m_sigNum.onChoice = [this](int num){ m_choice.sigNum = num; updateDetails(); };
    m_sigDen.setChoices(dens, 4);
    m_sigDen.onChoice = [this](int den){ m_choice.sigDen = den; updateDetails(); };
    m_keyRoot.setChoices(roots, 0);
    m_keyRoot.onChoice = [this](int root){ m_choice.keyRoot = root; updateDetails(); };
    m_keyMinor.setChoices({ { "major", false }, { "minor", true } }, false);
    m_keyMinor.onChoice = [this](bool minor){ m_choice.keyMinor = minor; updateDetails(); };

    // Footer
    m_footerLine.layout().setHeight(1.f);
    m_footerLine.layout().setFlexShrink(0.f);
    m_footer.layout().setHeight(50.f);
    m_footer.layout().setFlexShrink(0.f);
    m_footer.layout().setAlignItems(YGAlignCenter);
    m_footer.layout().setPadding(YGEdgeHorizontal, 16.f);
    m_footer.layout().setGap(YGGutterColumn, 10.f);
    m_footerSpace.layout().setFlex(1.f);
    m_openOther.layout().setWidthAuto(); // As wide as its text
    m_openOther.layout().setPadding(YGEdgeHorizontal, 12.f);
    m_openOther.onClick.subscribe(this, [this](const CZPointerButtonEvent &){ if (onOpenOther) onOpenOther(); });
    m_cancel.onClick.subscribe(this, [this](const CZPointerButtonEvent &){ setMapped(false); });
    m_choose.onClick.subscribe(this, [this](const CZPointerButtonEvent &){ choose(); });

    setDetailsShown(false);
    selectTemplate(0);
    select(Section::NewProject);
}

ProjectChooser::~ProjectChooser() noexcept
{
    m_finishing = true; // Not a cancel
}

void ProjectChooser::open(Section section) noexcept
{
    listRecent();
    select(section);
    present();
    setKeyboardFocus(true);
}

void ProjectChooser::finish() noexcept
{
    if (!mapped())
        return;

    m_finishing = true;
    setMapped(false);
}

void ProjectChooser::select(Section section) noexcept
{
    m_section = section;
    m_items[0]->setSelected(section == Section::NewProject);
    m_items[1]->setSelected(section == Section::Recent);

    const bool templates { section == Section::NewProject };
    m_heading.setText(templates ? "New Project" : "Recent");
    m_templates.setVisible(templates);
    m_recentScroll.setVisible(!templates && !m_rows.empty());
    m_noRecent.setVisible(!templates && m_rows.empty());
    m_detailsLine.setVisible(templates);
    m_details.setVisible(templates);
    updateChoose();
}

void ProjectChooser::selectTemplate(size_t index) noexcept
{
    if (index >= m_tiles.size())
        return;

    // A template's tempo is the one its Details start with
    if (index != m_template || m_choice.projectTemplate == nullptr)
    {
        m_choice.tempo = ProjectTemplate::All()[index].tempo;
        m_tempo.setValue(m_choice.tempo);
    }

    m_template = index;
    m_choice.projectTemplate = &ProjectTemplate::All()[index];

    for (size_t i = 0; i < m_tiles.size(); i++)
        m_tiles[i]->setSelected(i == index);

    updateDetails();
}

void ProjectChooser::selectRecent(size_t index) noexcept
{
    m_recent = index;

    for (size_t i = 0; i < m_rows.size(); i++)
        m_rows[i]->setSelected(i == index);

    updateChoose();
}

void ProjectChooser::listRecent() noexcept
{
    m_rows.clear();
    m_recentPaths = RecentProjects::Get();

    for (size_t i = 0; i < m_recentPaths.size(); i++)
        m_rows.emplace_back(std::make_unique<RecentRow>(i, m_recentPaths[i], *this, &m_recentList));

    selectRecent(0);
}

void ProjectChooser::setDetailsShown(bool shown) noexcept
{
    m_detailsShown = shown;
    m_detailsBody.setVisible(shown);
    updateDetails();
}

void ProjectChooser::updateDetails() noexcept
{
    const std::string key { Project::KeyName(m_choice.keyRoot, m_choice.keyMinor) };
    m_detailsHeader->set(m_detailsShown, std::format("{:g} bpm  ·  {}/{}  ·  {}", m_choice.tempo, m_choice.sigNum, m_choice.sigDen, key));
}

void ProjectChooser::updateChoose() noexcept
{
    m_choose.setEnabled(m_section == Section::NewProject || m_recent < m_rows.size());
}

void ProjectChooser::choose() noexcept
{
    m_tempo.commit();

    if (m_section == Section::NewProject)
    {
        const NewProjectChoice choice { m_choice };

        if (onNew)
            onNew(choice);
    }
    else if (m_recent < m_recentPaths.size())
    {
        const fs::path path { m_recentPaths[m_recent] };

        if (onOpen)
            onOpen(path);
    }
}

void ProjectChooser::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    ToolWindow::keyboardKeyEvent(e);

    if (!e.isPressed)
        return;

    if (e.code == KEY_ENTER || e.code == KEY_KPENTER)
        choose();
    else if (e.code == KEY_ESC && !typing())
        setMapped(false);
    else if (typing())
        return;
    else if (m_section == Section::NewProject && (e.code == KEY_LEFT || e.code == KEY_RIGHT))
        selectTemplate(e.code == KEY_LEFT ? (m_template == 0 ? 0 : m_template - 1) : std::min(m_template + 1, m_tiles.size() - 1));
    else if (m_section == Section::Recent && !m_rows.empty() && (e.code == KEY_UP || e.code == KEY_DOWN))
        selectRecent(e.code == KEY_UP ? (m_recent == 0 ? 0 : m_recent - 1) : std::min(m_recent + 1, m_rows.size() - 1));
}

}
