#include <CZ/Marco/Roles/MHelpTag.h>
#include <UI/Panels.h>
#include <Model/Presets.h>
#include <Core/Json.h>
#include <CZ/AK/AKApp.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/AK/Nodes/AKNode.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>

using namespace CZ;
using namespace LV::Theme;

namespace LV
{

/// @p text broken into lines no wider than @p width (words longer than that are elided).
static std::vector<std::string> Wrap(const std::string &text, const SkFont &font, float width)
{
    std::vector<std::string> lines;
    std::string line, word;

    const auto flushWord { [&]{
        if (word.empty())
            return;

        const std::string candidate { line.empty() ? word : line + " " + word };

        if (TextWidth(candidate, font) <= width || line.empty())
            line = TextWidth(candidate, font) <= width ? candidate : Elide(word, font, width);
        else
        {
            lines.emplace_back(line);
            line = TextWidth(word, font) <= width ? word : Elide(word, font, width);
        }

        word.clear();
    } };

    for (const char ch : text)
    {
        if (ch == ' ' || ch == '\n')
        {
            flushWord();

            if (ch == '\n')
            {
                lines.emplace_back(line);
                line.clear();
            }
        }
        else
            word += ch;
    }

    flushWord();

    if (!line.empty())
        lines.emplace_back(line);

    return lines;
}

/* ------------------------------------------ LibraryView ---------------------------------------- */

LibraryView::LibraryView(Session &session, AKNode *parent) noexcept : AKSolidColor(PanelBackground, parent), m_session(session)
{
    layout().setWidth(LibraryWidth);
    layout().setFlexShrink(0.f);
    layout().setFlexDirection(YGFlexDirectionColumn);
    layout().setAlignItems(YGAlignStretch);

    m_header.layout().setHeight(PaneBarHeight);
    m_header.layout().setFlexShrink(0.f);
    m_header.layout().setAlignItems(YGAlignCenter);
    m_header.layout().setJustifyContent(YGJustifyCenter);
    m_header.layout().setGap(YGGutterColumn, 10.f);
    m_title.setFontSize(12.5f);
    m_title.setTextColor(TextSecondary);
    m_scope.setFontSize(12.5f);
    m_scope.setTextColor(Text);

    m_iconBox.layout().setHeight(150.f);
    m_iconBox.layout().setFlexShrink(0.f);
    m_iconBox.layout().setAlignItems(YGAlignCenter);
    m_iconBox.layout().setJustifyContent(YGJustifyCenter);
    m_icon.layout().setWidth(110.f);
    m_icon.layout().setHeight(110.f);
    m_trackName.setFontSize(11.5f);
    m_trackName.setTextColor(TextTertiary);
    m_trackName.layout().setAlignSelf(YGAlignCenter);
    m_trackName.layout().setMargin(YGEdgeBottom, 12.f);

    m_searchBox.layout().setFlexShrink(0.f);
    m_searchBox.layout().setPadding(YGEdgeHorizontal, 8.f);
    m_searchBox.layout().setPadding(YGEdgeBottom, 8.f);
    m_search.layout().setFlex(1.f);
    m_line.layout().setHeight(1.f);
    m_line.layout().setFlexShrink(0.f);
    m_browser.layout().setFlex(1.f);
    m_browser.layout().setMinHeight(0.f);

    // Logic's Library has Delete and Save at its bottom
    m_footerLine.layout().setHeight(1.f);
    m_footerLine.layout().setFlexShrink(0.f);
    m_footer.layout().setHeight(34.f);
    m_footer.layout().setFlexShrink(0.f);
    m_footer.layout().setAlignItems(YGAlignCenter);
    m_footer.layout().setPadding(YGEdgeHorizontal, 8.f);
    m_footer.layout().setGap(YGGutterColumn, 6.f);
    m_footerSpacer.layout().setFlex(1.f);

    for (Button *b : { &m_delete, &m_save })
    {
        b->layout().setWidth(64.f);
        b->layout().setHeight(20.f);
        b->setFont(11.5f, Weight::Regular);
        b->setColors(PaneBarButton, Accent);
    }

    m_delete.onClick.subscribe(this, [this]{ remove(); });
    m_save.onClick.subscribe(this, [this]{ save(); });
    QuickHelp::Set(&m_delete, "Delete", "Deletes the user patch or Drummer preset chosen last.");
    QuickHelp::Set(&m_save, "Save", "Saves the selected track's instrument and plug-ins as a user patch; with a Drummer region selected, its settings as a Drummer preset.");

    m_grip.layout().setPositionType(YGPositionTypeAbsolute);
    m_grip.layout().setPosition(YGEdgeRight, 0.f);
    m_grip.layout().setPosition(YGEdgeTop, 0.f);
    m_grip.layout().setWidth(AKDragHandle::Thickness);
    m_grip.layout().setHeightPercent(100.f);
    m_grip.onBegin.subscribe(this, [this]{ m_gripStart = layout().width().value; });
    m_grip.onDrag.subscribe(this, [this](float dx){ layout().setWidth(std::clamp(m_gripStart + dx, LibraryMinWidth, LibraryMaxWidth)); });
    m_grip.onReset.subscribe(this, [this]{ layout().setWidth(LibraryWidth); });
    QuickHelp::Set(&m_grip, "Library Width", "Drag to make the Library wider or narrower. Double-click: its usual width.");

    for (AKNode *node : std::initializer_list<AKNode*> { &m_title, &m_scope, &m_trackName })
        node->setPassive();

    QuickHelp::Set(this, "Library", "The sounds for the selected track: for a software instrument track, click a category, then a sound to load it. Drummer: click a drummer (or drag one onto the Tracks area) to make a Drummer track.");
    QuickHelp::Set(&m_search, "Search Sounds", "Type to find a sound by its name.");
    m_search.onTextChanged.subscribe(this, [this](const std::string &text){
        m_browser.query = text;
        m_browser.redraw();
    });

    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Selection | Project::Structure | Project::Plugins | Project::Regions))
            sync();
    });

    sync();
}

void LibraryView::sync() noexcept
{
    const Track *t { m_session.project.selectedTrack() };
    const Region *drummerRegion { m_browser.drummerRegion() };
    m_icon.setVisible(t != nullptr);

    if (t)
        m_icon.setColor(ColorsFull[t->color % ColorCount]);

    if (t)
        m_icon.setKind(TrackIcon::KindOf(*t));

    m_trackName.setText(t ? t->name : "No track selected");
    m_scope.setText(drummerRegion ? "Drummer Presets" : "All Sounds");
    m_browser.emptyText = !t ? "Select a track to choose its sound" : t->aux() || t->folder() ? "No sounds for this track" : "";

    // The category of the track's sound comes up (with a Drummer region: its drummer)
    const std::string mode { drummerRegion ? "drummer" : t && t->instrumentTrack() ? "instrument" : "audio" };

    if (drummerRegion && t)
        m_browser.category = m_session.project.drummerOf(*t).name;
    else if (t && t->instrumentTrack() && !t->drummer.empty())
        m_browser.category = "Drummer";
    else if (t && t->instrumentTrack())
    {
        if (const Patch *patch { FindPatch(t->instrument.patch) }; patch && t->instrument.type != Instrument::Type::Clap)
            m_browser.category = patch->category;
        else if (mode != m_mode)
            m_browser.category.clear();
    }
    else if (t)
        m_browser.category = "User Patches";

    if (mode != m_mode)
        m_browser.chosenFile.clear();

    m_mode = mode;
    m_save.setEnabled(t && !t->aux() && !t->folder());
    m_delete.setEnabled(!m_browser.chosenFile.empty());
    m_browser.redraw();
}

void LibraryView::save() noexcept
{
    Track *t { m_session.project.selectedTrack() };

    if (!t || !askName)
        return;

    const uint64_t trackId { t->id };

    if (const Region *r { m_browser.drummerRegion() })
    {
        const uint64_t regionId { r->id };
        const std::string drummer { m_session.project.drummerOf(*t).id };

        askName("Save Drummer Preset", "Name of the preset (" + m_session.project.drummerOf(*t).name + "):", r->drummerParams.preset,
                [this, regionId, drummer](const std::string &name) -> std::string {
            const Region *now { m_session.project.findRegion(regionId) };

            if (!now || !now->drummer)
                return "The region is gone";

            DrummerParams params { now->drummerParams };
            params.preset = name;
            std::string error;

            if (!Presets::SaveDrummerPreset(drummer, name, params, error))
                return error.empty() ? "Couldn't save the preset" : error;

            m_session.project.setDrummerParams(regionId, params); // It's that preset now
            sync();
            return {};
        });
        return;
    }

    askName("Save Patch", "Name of the patch:", t->name, [this, trackId](const std::string &name) -> std::string {
        if (!m_session.project.track(trackId))
            return "The track is gone";

        std::string error;

        if (!Presets::SavePatch(name, m_session.project.patchOf(trackId), error))
            return error.empty() ? "Couldn't save the patch" : error;

        m_browser.category = "User Patches";
        m_browser.chosenFile = Presets::Root() / "Patches" / (Presets::FileName(name) + ".json");
        sync();
        return {};
    });
}

void LibraryView::remove() noexcept
{
    if (m_browser.chosenFile.empty())
        return;

    std::string error;

    if (!Presets::Delete(m_browser.chosenFile, error) && onError)
        onError("The preset couldn’t be deleted", error);

    m_browser.chosenFile.clear();
    sync();
}

LibraryView::Browser::Browser(LibraryView &library, Session &session, AKNode *parent) noexcept : AKCanvas(parent), m_library(library), m_session(session)
{
    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        if (!emptyText.empty())
            return { "Library", emptyText + "." };

        if (drummerRegion())
            return pointerPos().x() < size().width() * 0.5f ? HelpText { "Drummers", "Click a drummer to see their presets." }
                                                             : HelpText { "Drummer Presets", "Click a preset to load it on the selected Drummer regions (and the track's drummer)." };

        if (category == "Drummer" && pointerPos().x() >= size().width() * 0.5f)
            return { "Drummers", "Click a drummer to make the track a Drummer track (its kit in a summing stack), or drag one onto the Tracks area: a track to make it one, below the last for a new one." };

        return pointerPos().x() < size().width() * 0.5f ? HelpText { "Categories", "Click a category to list its sounds." }
                                                         : HelpText { "Sounds", "Click a sound to load it on the selected track. Its name becomes the track's, unless you renamed it." };
    });
}

const Region *LibraryView::Browser::drummerRegion() const noexcept
{
    Project &p { m_session.project };
    const Track *t { p.selectedTrack() };

    if (!t || !t->instrumentTrack())
        return nullptr;

    for (const Region &r : t->regions)
        if (r.selected && r.drummer)
            return &r;

    return nullptr;
}

std::vector<std::string> LibraryView::Browser::categories() const
{
    std::vector<std::string> list;
    const Track *t { m_session.project.selectedTrack() };

    if (drummerRegion())
    {
        for (const DrummerInfo &d : Drummers())
            list.push_back(d.name);

        return list;
    }

    if (!t || !t->instrumentTrack())
        return { "User Patches" };

    for (const Patch &p : BuiltinPatches())
        if (std::find(list.begin(), list.end(), p.category) == list.end())
            list.push_back(p.category);

    list.push_back("Drummer");
    list.push_back("User Patches");
    return list;
}

static std::string LowerCase(std::string s)
{
    for (char &c : s)
        c = char(std::tolower(static_cast<unsigned char>(c)));

    return s;
}

std::vector<LibraryView::Browser::Entry> LibraryView::Browser::entries() const
{
    std::vector<Entry> list;
    Project &project { m_session.project };
    const Track *t { project.selectedTrack() };

    if (!t)
        return list;

    const uint64_t trackId { t->id };
    const std::string q { LowerCase(query) };
    const auto matches = [&q](const std::string &name, const std::string &more = {}) {
        return q.empty() || LowerCase(name).find(q) != std::string::npos || LowerCase(more).find(q) != std::string::npos;
    };

    // A Drummer region: the presets of the drummer chosen on the left
    if (const Region *region { drummerRegion() })
    {
        const DrummerInfo *drummer { nullptr };

        for (const DrummerInfo &d : Drummers())
            if (d.name == category)
                drummer = &d;

        if (!drummer)
            return list;

        const bool same { project.drummerOf(*t).id == drummer->id };
        const std::string id { drummer->id };

        // Loads it on the selected Drummer regions of the track (its drummer first, if it's another)
        const auto apply = [this, trackId, id](DrummerParams params) {
            Project &p { m_session.project };
            const Track *track { p.track(trackId) };

            if (!track)
                return;

            if (p.drummerOf(*track).id != id)
                p.setTrackDrummer(trackId, id);

            std::vector<std::pair<uint64_t, DrummerParams>> changes;

            for (const Region &r : p.track(trackId)->regions)
                if (r.selected && r.drummer)
                {
                    DrummerParams next { params };
                    next.seed = r.drummerParams.seed; // Its own variation

                    // What's locked stays (like Logic's padlocks)
                    if (r.drummerParams.fillsLocked)
                    {
                        next.fills = r.drummerParams.fills;
                        next.fillsLocked = true;
                    }

                    if (r.drummerParams.swingLocked)
                    {
                        next.swing = r.drummerParams.swing;
                        next.swing16 = r.drummerParams.swing16;
                        next.swingLocked = true;
                    }

                    changes.emplace_back(r.id, next);
                }

            for (const auto &[regionId, next] : changes)
                p.setDrummerParams(regionId, next);
        };

        for (const auto &[name, params] : drummer->presets)
            if (matches(name))
                list.push_back({ name, {}, [apply, params]{ apply(params); }, same && region->drummerParams.preset == name });

        const auto user { Presets::DrummerPresets(drummer->id) };

        if (!user.empty())
            list.push_back({ "User Presets", {}, {}, false, {}, {}, true });

        for (const auto &item : user)
            if (matches(item.name))
            {
                const std::filesystem::path path { item.path };
                list.push_back({ item.name, {}, [this, apply, path]{
                    DrummerParams params;
                    std::string error;

                    if (Presets::ReadDrummerPreset(path, params, error))
                        apply(params);
                    else if (m_library.onError)
                        m_library.onError("The preset couldn’t be loaded", error);
                }, false, {}, path });
            }

        return list;
    }

    // The user's patches: the track's instrument and inserts
    const auto userPatches = [&]{
        for (const auto &item : Presets::Patches())
            if (matches(item.name))
            {
                const std::filesystem::path path { item.path };
                list.push_back({ item.name, q.empty() ? std::string() : "User", [this, trackId, path]{
                    Json patch;
                    std::string error;

                    if (!Presets::ReadPatch(path, patch, error) || !m_session.project.applyPatch(trackId, patch, error))
                        if (m_library.onError)
                            m_library.onError("The patch couldn’t be loaded", error);
                }, false, {}, path });
            }
    };

    if (!t->instrumentTrack())
    {
        userPatches();
        return list;
    }

    const auto drummers = [&]{
        for (const std::string &genre : DrummerGenres())
        {
            bool header { false };

            for (const DrummerInfo &d : Drummers())
                if (d.genre == genre && matches(d.name, d.genre))
                {
                    if (!header && q.empty())
                        list.push_back({ genre, {}, {}, false, {}, {}, true });

                    header = true;
                    const std::string id { d.id };
                    const bool drummerTrack { !t->drummer.empty() };
                    list.push_back({ d.name, d.brushes ? "Brushes" : q.empty() ? std::string() : genre, [this, trackId, id, drummerTrack]{
                        if (drummerTrack)
                            m_session.project.setTrackDrummer(trackId, id);
                        else if (m_library.onMakeDrummer)
                            m_library.onMakeDrummer(trackId, id);
                    }, t->drummer == d.id, id });
                }
        }
    };

    // Searching lists the matches of every category
    if (!q.empty())
    {
        const std::string current { t->instrument.type != Instrument::Type::Clap ? t->instrument.patch : "" };

        for (const Patch &p : BuiltinPatches())
            if (matches(p.name, p.category))
            {
                const Patch *patch { &p };
                list.push_back({ p.name, {}, [this, trackId, patch]{ m_session.project.setPatch(trackId, *patch); }, p.name == current });
            }

        drummers();
        userPatches();
        return list;
    }

    if (category == "Drummer")
        drummers();
    else if (category == "User Patches")
        userPatches();
    else
    {
        const std::string current { t->instrument.type != Instrument::Type::Clap ? t->instrument.patch : "" };

        for (const Patch &p : BuiltinPatches())
            if (p.category == category)
            {
                const Patch *patch { &p };
                list.push_back({ p.name, {}, [this, trackId, patch]{ m_session.project.setPatch(trackId, *patch); }, p.name == current });
            }
    }

    return list;
}

void LibraryView::Browser::draw(SkCanvas &c, const SkSize &s)
{
    // Two columns, as in Logic: categories on the left, the sounds of the chosen one on the right
    const float half { std::round(s.width() * 0.5f) };
    FillRect(c, SkRect::MakeXYWH(half, 0.f, 1.f, s.height()), HeaderSeparator);
    const SkFont font { Font(12.f) }, small { Font(10.5f) }, caption { Font(10.f, Weight::Semibold) };

    if (!emptyText.empty())
    {
        const auto lines { Wrap(emptyText, font, s.width() - 40.f) };
        float y { s.height() * 0.38f - float(lines.size()) * 8.f };

        for (const auto &line : lines)
        {
            FillRect(c, SkRect::MakeXYWH(s.width() * 0.5f - TextWidth(line, font) * 0.5f - 10.f, y - 13.f, TextWidth(line, font) + 20.f, 18.f), PanelBackground);
            DrawText(c, line, s.width() * 0.5f, y, font, TextTertiary, Align::Center);
            y += 16.f;
        }

        return;
    }

    constexpr SkColor Chosen { 0xFF2F5FA8 }, ChosenDim { 0xFF4A4A4A }, DrummerYellow { 0xFFE2B33C };
    const bool drummers { drummerRegion() != nullptr };
    float y { 4.f };

    for (const std::string &cat : categories())
    {
        const SkRect row { SkRect::MakeXYWH(4.f, y, half - 8.f, RowHeight) };

        if (cat == category && query.empty())
            FillRRect(c, row, 4.f, ChosenDim);

        float x { row.left() + 8.f };

        // Drummer's own color, as Logic's Drummer regions
        if (drummers || cat == "Drummer")
        {
            FillRRect(c, SkRect::MakeXYWH(x, row.centerY() - 4.f, 8.f, 8.f), 2.f, DrummerYellow);
            x += 14.f;
        }

        DrawText(c, Elide(cat, font, row.right() - x - 16.f), x, CenterBaseline(font, row.top(), row.height()), font, query.empty() ? Text : TextTertiary);
        DrawText(c, "›", row.right() - 8.f, CenterBaseline(font, row.top(), row.height()), font, TextTertiary, Align::Right);
        y += RowHeight;
    }

    c.save();
    c.clipRect(SkRect::MakeLTRB(half + 1.f, 0.f, s.width(), s.height()));
    const auto list { entries() };
    const float content { 8.f + float(list.size()) * RowHeight };
    m_scroll = std::clamp(m_scroll, 0.f, std::max(0.f, content - s.height()));
    y = 4.f - m_scroll;

    for (const Entry &e : list)
    {
        const SkRect row { SkRect::MakeXYWH(half + 5.f, y, s.width() - half - 9.f, RowHeight) };
        y += RowHeight;

        if (e.header)
        {
            DrawText(c, Elide(e.name, caption, row.width() - 16.f), row.left() + 8.f, CenterBaseline(caption, row.top() + 3.f, row.height()), caption, TextTertiary);
            continue;
        }

        if (e.chosen)
            FillRRect(c, row, 4.f, Chosen);
        else if ((!e.file.empty() && e.file == chosenFile) || (m_dragging && !e.drummer.empty() && e.drummer == m_pressDrummer))
            FillRRect(c, row, 4.f, ChosenDim);

        const float detailWidth { e.detail.empty() ? 0.f : std::min(TextWidth(e.detail, small) + 10.f, row.width() * 0.45f) };
        DrawText(c, Elide(e.name, font, row.width() - 16.f - detailWidth), row.left() + 8.f, CenterBaseline(font, row.top(), row.height()), font, Text);

        if (!e.detail.empty())
            DrawText(c, Elide(e.detail, small, detailWidth - 4.f), row.right() - 8.f, CenterBaseline(small, row.top(), row.height()), small,
                     e.chosen ? Text : TextTertiary, Align::Right);
    }

    if (list.empty())
        DrawText(c, !query.empty() ? "No sound matches" : category == "User Patches" ? "Save… saves one" : "Choose a category",
                 half + (s.width() - half) * 0.5f, 30.f, font, TextTertiary, Align::Center);

    c.restore();
}

void LibraryView::Browser::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT || !emptyText.empty())
        return;

    const SkPoint p { pointerPos() };
    const float half { std::round(size().width() * 0.5f) };

    // A drummer pressed: a click on release, or a drop somewhere else
    if (!e.pressed)
    {
        const std::string drummer { std::exchange(m_pressDrummer, {}) };
        const bool dragged { std::exchange(m_dragging, false) };
        redraw();

        if (!drummer.empty())
            grabPointer(false);

        if (drummer.empty())
            return;

        const bool inside { p.x() >= 0.f && p.y() >= 0.f && p.x() < size().width() && p.y() < size().height() };

        if (dragged && !inside)
        {
            if (m_library.onDropDrummer)
                m_library.onDropDrummer(drummer, AKApp::Get()->pointer().pos());
            return;
        }

        if (!dragged)
            for (const Entry &entry : entries())
                if (entry.drummer == drummer && entry.run)
                {
                    entry.run();
                    break;
                }

        return;
    }

    if (p.x() < half)
    {
        const auto list { categories() };
        const int row { int((p.y() - 4.f) / RowHeight) };

        if (row >= 0 && row < int(list.size()))
        {
            category = list[size_t(row)];
            query.clear();
            m_scroll = 0.f;
            redraw();
        }

        return;
    }

    const auto list { entries() };
    const int row { int((p.y() + m_scroll - 4.f) / RowHeight) };

    if (row < 0 || row >= int(list.size()) || list[size_t(row)].header)
        return;

    const Entry &entry { list[size_t(row)] };

    if (!entry.drummer.empty())
    {
        m_pressDrummer = entry.drummer;
        m_pressPos = p;
        grabPointer(true); // Dragged out to the Tracks area, it's still ours
        return;
    }

    chosenFile = entry.file;
    m_library.m_delete.setEnabled(!chosenFile.empty());
    redraw();

    if (entry.run)
        entry.run();
}

void LibraryView::Browser::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKCanvas::pointerMoveEvent(e);

    if (m_pressDrummer.empty() || m_dragging)
        return;

    const SkPoint p { pointerPos() };

    if (std::hypot(p.x() - m_pressPos.x(), p.y() - m_pressPos.y()) > 6.f)
    {
        m_dragging = true;
        redraw();
    }
}

void LibraryView::Browser::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    AKCanvas::pointerScrollEvent(e);
    const float speed { e.source == CZPointerScrollEvent::Wheel || e.source == CZPointerScrollEvent::WheelLegacy ? 4.f : 1.5f };
    m_scroll = std::max(0.f, m_scroll + (e.hasY ? e.axes.y() * speed : 0.f));
    redraw();
}

/* ----------------------------------------- QuickHelpView --------------------------------------- */

QuickHelpView::QuickHelpView(AKNode *parent) noexcept : AKCanvas(parent)
{
    layout().setHeight(QuickHelpHeight);
    layout().setFlexShrink(0.f);
}

void QuickHelpView::setHelp(const HelpText &help) noexcept
{
    if (help == m_help)
        return;

    m_help = help;
    redraw();
}

void QuickHelpView::draw(SkCanvas &c, const SkSize &s)
{
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), QuickHelpBackground);
    setOpaque();
    const SkFont caption { Font(10.f, Weight::Semibold) }, title { Font(12.f, Weight::Semibold) }, body { Font(11.f) };
    constexpr float Pad { 10.f };
    DrawText(c, "QUICK HELP", Pad, 16.f, caption, TextTertiary);

    if (m_help.title.empty() && m_help.text.empty())
    {
        const auto lines { Wrap("Move the pointer over anything to see what it does.", body, s.width() - 2 * Pad) };
        float y { 40.f };

        for (const auto &line : lines)
        {
            DrawText(c, line, Pad, y, body, TextTertiary);
            y += 15.f;
        }

        return;
    }

    DrawText(c, Elide(m_help.title, title, s.width() - 2 * Pad), Pad, 38.f, title, Text);
    float y { 56.f };

    for (const auto &line : Wrap(m_help.text, body, s.width() - 2 * Pad))
    {
        // The last line that fits ends with an ellipsis if there's more
        if (y + 15.f > s.height() - 4.f)
        {
            DrawText(c, Elide(line + "…", body, s.width() - 2 * Pad), Pad, y, body, TextSecondary);
            break;
        }

        DrawText(c, line, Pad, y, body, TextSecondary);
        y += 15.f;
    }
}

/* ----------------------------------------- InspectorView --------------------------------------- */

InspectorView::InspectorView(Session &session, AKNode *parent) noexcept : AKSolidColor(PanelBackground, parent), m_session(session)
{
    layout().setWidth(InspectorWidth);
    layout().setFlexShrink(0.f);
    layout().setFlexDirection(YGFlexDirectionColumn);

    m_helpLine.layout().setHeight(1.f);
    m_helpLine.layout().setFlexShrink(0.f);
    m_stripsBox.layout().setFlex(1.f);
    m_stripsBox.layout().setMinHeight(0.f);
    m_trackHeader.layout().setFlexDirection(YGFlexDirectionRow);
    m_trackHeader.layout().setAlignItems(YGAlignCenter);
    m_trackHeader.layout().setHeight(26.f);
    m_trackHeader.layout().setFlexShrink(0.f);
    m_trackHeader.layout().setPadding(YGEdgeHorizontal, 10.f);
    m_trackTitle.setFontSize(12.f);
    m_trackTitle.setTextColor(Text);
    m_trackTitle.setTruncates(true);
    m_trackTitle.layout().setFlexShrink(1.f);
    m_trackTitle.setPassive();
    m_headerLine.layout().setHeight(1.f);
    m_headerLine.layout().setFlexShrink(0.f);
    m_strips.layout().setFlex(1.f);
    m_strips.layout().setMinHeight(0.f);
    // The strips share the width
    m_trackSlot.layout().setFlexGrow(1.f);
    m_trackSlot.layout().setFlexBasis(0.f);

    m_widthGrip.layout().setPositionType(YGPositionTypeAbsolute);
    m_widthGrip.layout().setPosition(YGEdgeRight, 0.f);
    m_widthGrip.layout().setPosition(YGEdgeTop, 0.f);
    m_widthGrip.layout().setWidth(AKDragHandle::Thickness);
    m_widthGrip.layout().setHeightPercent(100.f);
    m_widthGrip.onBegin.subscribe(this, [this]{ m_gripStart = layout().width().value; });
    m_widthGrip.onDrag.subscribe(this, [this](float dx){ layout().setWidth(std::clamp(m_gripStart + dx, InspectorWidth, InspectorMaxWidth)); });
    m_widthGrip.onReset.subscribe(this, [this]{ layout().setWidth(InspectorWidth); });
    QuickHelp::Set(&m_widthGrip, "Inspector Width", "Drag to make the Inspector's channel strips wider or narrower. Double-click: their usual width.");

    m_helpGrip.layout().setPositionType(YGPositionTypeAbsolute);
    m_helpGrip.layout().setPosition(YGEdgeLeft, 0.f);
    m_helpGrip.layout().setWidthPercent(100.f);
    m_helpGrip.layout().setHeight(AKDragHandle::Thickness);
    m_helpGrip.onBegin.subscribe(this, [this]{ m_gripStart = m_help.layout().height().value; });
    m_helpGrip.onDrag.subscribe(this, [this](float dy){ setHelpHeight(m_gripStart + dy); });
    m_helpGrip.onReset.subscribe(this, [this]{ setHelpHeight(QuickHelpHeight); });
    QuickHelp::Set(&m_helpGrip, "Quick Help Height", "Drag to make Quick Help taller or shorter. Double-click: its usual height.");
    setHelpHeight(QuickHelpHeight);
    m_stripsDivider.layout().setWidth(1.f);
    m_stripsDivider.layout().setFlexShrink(0.f);

    QuickHelp::Set(&m_trackHeader, "Track Inspector", "The selected track. Below, its channel strip and, at its right, where it goes: Stereo Out or an aux. "
                                         "Click one of its sends to see the aux it feeds there instead.");

    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Structure | Project::Selection | Project::Routing))
            syncStrips();

        if (changes & (Project::Structure | Project::MixerCh | Project::Selection | Project::Plugins | Project::Routing | Project::Automation))
            for (auto *strip : { m_track.get(), m_dest.get() })
                if (strip)
                    strip->sync();
    });

    m_session.onShownSendChanged.subscribe(this, [this]{ syncStrips(); });

    m_session.onTick.subscribe(this, [this]{
        if (!visible() || !m_stripsBox.visible())
            return;

        for (auto *strip : { m_track.get(), m_dest.get() })
            if (strip)
                strip->updateLevel();
    });

    syncStrips();
}

void InspectorView::setHelpHeight(float height) noexcept
{
    height = std::clamp(height, QuickHelpMinHeight, QuickHelpMaxHeight);
    m_help.layout().setHeight(height);
    m_helpGrip.layout().setPosition(YGEdgeTop, height - AKDragHandle::Thickness * 0.5f);
}

void InspectorView::setSections(bool quickHelp, bool strips) noexcept
{
    m_helpGrip.setVisible(quickHelp);
    m_help.setVisible(quickHelp);
    m_helpLine.setVisible(quickHelp && strips);
    m_stripsBox.setVisible(strips);
    setVisible(quickHelp || strips);
}

void InspectorView::syncStrips() noexcept
{
    const Track *t { m_session.project.selectedTrack() };
    m_trackTitle.setText(!t ? "No Track Selected" : (t->aux() ? "Aux: " : "Track: ") + t->name);

    if (m_track && (!t || m_track->trackId() != t->id))
        m_track.reset();

    if (t && !m_track)
    {
        m_track = std::make_unique<ChannelStrip>(m_session, t->id, &m_trackSlot, true);
        m_track->layout().setFlex(1.f); // As tall as the other
    }

    // At the right: the aux of the send clicked on, or where the track goes: the aux playing its
    // bus, or Stereo Out (like Logic's)
    const uint64_t sendAux { t ? m_session.shownSendAux() : 0 };
    const uint64_t dest { sendAux ? sendAux : t ? m_session.project.destination(t->id) : 0 };

    if (!m_dest || m_dest->trackId() != dest)
    {
        m_dest = std::make_unique<ChannelStrip>(m_session, dest, &m_strips, true);
        m_dest->layout().setFlexGrow(1.f);
        m_dest->layout().setFlexBasis(0.f);
    }
}

/* -------------------------------------------- Toolbar ------------------------------------------ */

Toolbar::Toolbar(std::vector<Item> items, std::function<void(const std::string&)> run, AKNode *parent) noexcept :
    AKSolidColor(Theme::ControlBar, parent),
    m_items(std::move(items))
{
    userCaps.add(UCWindowMove);
    layout().setFlexDirection(YGFlexDirectionRow);
    layout().setAlignItems(YGAlignCenter);
    layout().setHeight(ToolbarHeight);
    layout().setFlexShrink(0.f);
    layout().setPadding(YGEdgeHorizontal, 12.f);
    layout().setPadding(YGEdgeBottom, 1.f);
    layout().setGap(YGGutterColumn, 4.f);

    const SkFont font { Font(11.5f) };

    for (const Item &item : m_items)
    {
        // An empty command: a little more space between groups
        if (item.command.empty())
        {
            auto gap { std::make_unique<AKContainer>(YGFlexDirectionRow, false, this) };
            gap->layout().setWidth(10.f);
            m_gaps.emplace_back(std::move(gap));
            m_buttons.emplace_back(nullptr);
            continue;
        }

        auto b { std::make_unique<Button>(item.label, this) };
        b->layout().setWidth(std::ceil(TextWidth(item.label, font)) + 20.f);
        b->layout().setHeight(22.f);
        b->layout().setFlexShrink(0.f);
        b->setRadius(5.f);
        b->setFont(11.5f, Weight::Regular);
        b->setColors(Plate, PlateActive);
        b->onClick.subscribe(this, [run, command = item.command]{ run(command); });
        QuickHelp::Set(b.get(), item.label, item.help);
        m_buttons.emplace_back(std::move(b));
    }

    m_line.setPassive();
    m_line.layout().setPositionType(YGPositionTypeAbsolute);
    m_line.layout().setPosition(YGEdgeLeft, 0.f);
    m_line.layout().setPosition(YGEdgeBottom, 0.f);
    m_line.layout().setWidthPercent(100.f);
    m_line.layout().setHeight(1.f);
}

void Toolbar::setTips(const std::function<std::string(const std::string&)> &shortcut) noexcept
{
    for (size_t i = 0; i < m_items.size() && i < m_buttons.size(); i++)
        if (m_buttons[i])
            if (const std::string key { shortcut(m_items[i].command) }; !key.empty())
                CZ::MHelpTag::Set(m_buttons[i].get(), m_items[i].label, key);
}

void Toolbar::update(const std::function<bool(const std::string&)> &enabled, const std::function<bool(const std::string&)> &on) noexcept
{
    for (size_t i = 0; i < m_items.size(); i++)
        if (m_buttons[i])
        {
            m_buttons[i]->setEnabled(enabled(m_items[i].command));
            m_buttons[i]->setOn(on(m_items[i].command));
        }
}

}
