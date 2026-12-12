#include <Model/Project.h>
#include <Audio/AudioFile.h>
#include <cmath>

using namespace LV;

/* ----------------------------------------- Take folders ---------------------------------------- */

// Logic's take folders: the takes recorded over each other in a region, and the comps made of
// pieces of them (Quick Swipe Comping)

std::vector<CompSection> Project::SwipeSections(std::vector<CompSection> sections, uint64_t take, int64_t start, int64_t end)
{
    sections = RemoveSections(std::move(sections), start, end);

    if (end > start)
        sections.push_back({ take, start, end });

    std::sort(sections.begin(), sections.end(), [](const CompSection &a, const CompSection &b){ return a.start < b.start; });

    // Pieces of the same take one after another: one section
    std::vector<CompSection> out;

    for (const CompSection &s : sections)
    {
        if (!out.empty() && out.back().take == s.take && out.back().end == s.start)
            out.back().end = s.end;
        else
            out.push_back(s);
    }

    return out;
}

std::vector<CompSection> Project::RemoveSections(std::vector<CompSection> sections, int64_t start, int64_t end)
{
    std::vector<CompSection> out;

    for (const CompSection &s : sections)
    {
        if (s.end <= start || s.start >= end)
        {
            out.push_back(s);
            continue;
        }

        // What's left of it either side
        if (s.start < start)
            out.push_back({ s.take, s.start, start });

        if (s.end > end)
            out.push_back({ s.take, end, s.end });
    }

    return out;
}

std::string Project::NextCompName(const Region &r)
{
    for (char letter = 'A'; letter <= 'Z'; letter++)
    {
        const std::string name { std::string("Comp ") + letter };

        if (std::none_of(r.comps.begin(), r.comps.end(), [&name](const Comp &c){ return c.name == name; }))
            return name;
    }

    return "Comp " + std::to_string(r.comps.size() + 1);
}

// The take folder @p regionId (and its track)
static Region *FindFolder(Project &p, uint64_t regionId, Track **track = nullptr)
{
    Region *r { p.findRegion(regionId, track) };
    return r && r->takeFolder() ? r : nullptr;
}

// The comp to edit: the active one, or a new one made from what plays ("Comp A", the first letter free)
static Comp &EditedComp(Region &r)
{
    if (r.activeComp >= 0 && r.activeComp < int(r.comps.size()))
        return r.comps[size_t(r.activeComp)];

    Comp comp;
    comp.sections = r.playedSections();
    comp.name = Project::NextCompName(r);
    r.comps.push_back(std::move(comp));
    r.activeComp = int(r.comps.size()) - 1;
    return r.comps.back();
}

void Project::swipeComp(uint64_t regionId, uint64_t takeId, int64_t from, int64_t to, const std::vector<CompSection> *sections)
{
    Region *r { FindFolder(*this, regionId) };
    const Take *take { r ? r->take(takeId) : nullptr };

    if (!take)
        return;

    // In content frames, inside the take and what the folder shows of it
    const int64_t origin { r->position - r->offset };
    const int64_t start { std::max({ std::min(from, to) - origin, take->start, r->offset }) };
    const int64_t end { std::min({ std::max(from, to) - origin, take->end(), r->offset + r->length }) };
    Comp &comp { EditedComp(*r) };
    comp.sections = SwipeSections(sections ? *sections : comp.sections, takeId, start, std::max(start, end));
    changed(Regions);
}

void Project::removeFromComp(uint64_t regionId, int64_t from, int64_t to, const std::vector<CompSection> *sections)
{
    Region *r { FindFolder(*this, regionId) };

    if (!r)
        return;

    const int64_t origin { r->position - r->offset };
    Comp &comp { EditedComp(*r) };
    comp.sections = RemoveSections(sections ? *sections : comp.sections, std::min(from, to) - origin, std::max(from, to) - origin);
    changed(Regions);
}

void Project::setCompSections(uint64_t regionId, std::vector<CompSection> sections)
{
    Region *r { FindFolder(*this, regionId) };

    if (!r)
        return;

    std::sort(sections.begin(), sections.end(), [](const CompSection &a, const CompSection &b){ return a.start < b.start; });
    EditedComp(*r).sections = std::move(sections);
    changed(Regions);
}

std::vector<Region> Project::compRegions(const Region &folder, int64_t crossfade) const
{
    std::vector<Region> out;
    const int64_t origin { folder.position - folder.offset };
    const int64_t from { folder.offset }, to { folder.offset + folder.length };
    std::vector<CompSection> sections;

    // What plays of each section: inside its take, and what the folder shows
    for (const CompSection &s : folder.playedSections())
        if (const Take *take { folder.take(s.take) }; take && take->source)
        {
            const int64_t a { std::max({ s.start, take->start, from }) };
            const int64_t b { std::min({ s.end, take->end(), to, take->start + take->source->frames - take->offset }) };

            if (b > a)
                sections.push_back({ s.take, a, b });
        }

    for (size_t i = 0; i < sections.size(); i++)
    {
        const CompSection &s { sections[i] };
        const Take &take { *folder.take(s.take) };
        const bool joinedBefore { i > 0 && sections[i - 1].end == s.start };
        const bool joinedAfter { i + 1 < sections.size() && sections[i + 1].start == s.end };

        Region piece;
        piece.id = folder.id;
        piece.name = take.name;
        piece.source = take.source;
        piece.position = origin + s.start;
        piece.offset = take.offset + (s.start - take.start);
        piece.length = s.end - s.start;
        piece.gainDb = folder.gainDb;
        piece.muted = folder.muted;
        piece.color = folder.color;
        piece.delay = folder.delay;
        piece.locked = folder.locked;

        // The folder's fades at its ends; between two sections a crossfade
        if (s.start == from)
        {
            piece.fadeIn = std::min(folder.fadeIn, piece.length);
            piece.fadeInCurve = folder.fadeInCurve;
        }

        if (joinedAfter)
        {
            piece.fadeOut = std::min(crossfade, piece.length);
            piece.fadeOutType = FadeType::EqualPower;
        }
        else if (s.end == to)
        {
            piece.fadeOut = std::min(folder.fadeOut, piece.length);
            piece.fadeOutCurve = folder.fadeOutCurve;
            piece.fadeOutType = folder.fadeOutType;
        }

        (void)joinedBefore;
        out.emplace_back(std::move(piece));
    }

    return out;
}

void Project::setTakesOpen(uint64_t regionId, bool open) noexcept
{
    Region *r { FindFolder(*this, regionId) };

    if (!r || r->takesOpen == open)
        return;

    r->takesOpen = open;
    changed(Layout | Regions);
}

void Project::selectTake(uint64_t regionId, uint64_t takeId)
{
    const Region *r { FindFolder(*this, regionId) };

    if (!r || !r->take(takeId) || (r->activeComp < 0 && r->activeTake == takeId))
        return;

    pushUndo("Select Take");
    Region *w { FindFolder(*this, regionId) };
    w->activeComp = -1;
    w->activeTake = takeId;
    changed(Regions);
}

void Project::selectComp(uint64_t regionId, int comp)
{
    const Region *r { FindFolder(*this, regionId) };

    if (!r || comp < 0 || comp >= int(r->comps.size()) || r->activeComp == comp)
        return;

    pushUndo("Select Comp");
    FindFolder(*this, regionId)->activeComp = comp;
    changed(Regions);
}

void Project::newComp(uint64_t regionId)
{
    if (!FindFolder(*this, regionId))
        return;

    pushUndo(m_compUndoName.empty() ? "Create New Comp" : m_compUndoName);
    Region &r { *FindFolder(*this, regionId) };
    const std::vector<CompSection> played { r.playedSections() };
    r.activeComp = -1;
    EditedComp(r).sections = played;
    changed(Regions);
}

void Project::duplicateComp(uint64_t regionId)
{
    const Region *r { FindFolder(*this, regionId) };

    if (!r || r->activeComp < 0)
        return;

    m_compUndoName = "Duplicate Comp";
    newComp(regionId);
    m_compUndoName.clear();
}

void Project::renameTake(uint64_t regionId, uint64_t takeId, const std::string &name)
{
    const Region *r { FindFolder(*this, regionId) };

    if (!r || !r->take(takeId) || name.empty() || r->take(takeId)->name == name)
        return;

    pushUndo("Rename Take");

    for (Take &t : FindFolder(*this, regionId)->takes)
        if (t.id == takeId)
            t.name = name;

    changed(Regions);
}

void Project::renameComp(uint64_t regionId, int comp, const std::string &name)
{
    const Region *r { FindFolder(*this, regionId) };

    if (!r || comp < 0 || comp >= int(r->comps.size()) || name.empty() || r->comps[size_t(comp)].name == name)
        return;

    pushUndo("Rename Comp");
    FindFolder(*this, regionId)->comps[size_t(comp)].name = name;
    changed(Regions);
}

void Project::deleteTake(uint64_t regionId, uint64_t takeId)
{
    Track *t {};
    const Region *r { FindFolder(*this, regionId, &t) };

    if (!r || !r->take(takeId))
        return;

    pushUndo("Delete Take");
    Region &w { *FindFolder(*this, regionId, &t) };

    // The last one: the folder goes
    if (w.takes.size() == 1)
    {
        std::erase_if(t->regions, [regionId](const Region &x){ return x.id == regionId; });
        changed(Regions | Selection);
        return;
    }

    std::erase_if(w.takes, [takeId](const Take &x){ return x.id == takeId; });

    for (Comp &c : w.comps)
        std::erase_if(c.sections, [takeId](const CompSection &s){ return s.take == takeId; });

    // It played: the newest take left plays
    if (w.activeTake == takeId)
        w.activeTake = w.takes.back().id;

    changed(Regions);
}

void Project::deleteComp(uint64_t regionId, int comp)
{
    const Region *r { FindFolder(*this, regionId) };

    if (!r || comp < 0 || comp >= int(r->comps.size()))
        return;

    pushUndo("Delete Comp");
    Region &w { *FindFolder(*this, regionId) };
    w.comps.erase(w.comps.begin() + comp);

    // Another comp plays, or the active take
    if (w.activeComp == comp)
        w.activeComp = w.comps.empty() ? -1 : std::min(comp, int(w.comps.size()) - 1);
    else if (w.activeComp > comp)
        w.activeComp--;

    changed(Regions);
}

void Project::deleteOtherComps(uint64_t regionId)
{
    const Region *r { FindFolder(*this, regionId) };

    if (!r || r->comps.size() < 2 || r->activeComp < 0)
        return;

    pushUndo("Delete All Other Comps");
    Region &w { *FindFolder(*this, regionId) };
    w.comps = { w.comps[size_t(w.activeComp)] };
    w.activeComp = 0;
    changed(Regions);
}

std::vector<uint64_t> Project::flattenTakeFolder(uint64_t regionId, bool undo)
{
    Track *t {};

    if (!FindFolder(*this, regionId, &t))
        return {};

    if (undo)
        pushUndo("Flatten Take Folder");

    const Region *r { FindFolder(*this, regionId, &t) };
    std::vector<Region> pieces { compRegions(*r, compCrossfade()) };
    std::vector<uint64_t> ids;
    const bool selected { r->selected };

    for (Region &piece : pieces)
    {
        piece.id = newId();
        piece.selected = selected;
        ids.push_back(piece.id);
    }

    std::erase_if(t->regions, [regionId](const Region &x){ return x.id == regionId; });
    t->regions.insert(t->regions.end(), pieces.begin(), pieces.end());
    sortRegions(*t);
    changed(Regions | Selection);
    return ids;
}

uint64_t Project::mergeTakeFolder(uint64_t regionId, std::string &error)
{
    Track *t {};
    const Region *r { FindFolder(*this, regionId, &t) };

    if (!r)
        return 0;

    // What it plays, mixed as the engine plays it: crossfades centered where sections meet
    const std::vector<Region> pieces { compRegions(*r, compCrossfade()) };
    const int64_t length { r->length };
    int channels { 1 };

    for (const Region &p : pieces)
        if (p.source->channels > 1)
            channels = 2;

    std::vector<std::vector<float>> data(size_t(channels), std::vector<float>(size_t(length), 0.f));

    for (size_t i = 0; i < pieces.size(); i++)
    {
        const Region &p { pieces[i] };
        int64_t position { p.position }, offset { p.offset }, len { p.length }, fadeIn { p.fadeIn }, fadeOut { p.fadeOut };
        MixRegion::Shape inShape { MixRegion::Shape::Curve }, outShape { MixRegion::Shape::Curve };
        float inCurve { float(p.fadeInCurve) / 99.f }, outCurve { float(p.fadeOutCurve) / 99.f };

        if (i > 0 && pieces[i - 1].end() == p.position && pieces[i - 1].fadeOutType != FadeType::Out)
        {
            const int64_t half { pieces[i - 1].fadeOut / 2 };
            const int64_t before { std::min(half, offset) };
            position -= before;
            offset -= before;
            len += before;
            fadeIn = std::max<int64_t>(1, 2 * half);
            inShape = MixRegion::Shape::EqualPower;
            inCurve = 0.f;
        }

        if (p.fadeOutType != FadeType::Out && i + 1 < pieces.size() && pieces[i + 1].position == p.end())
        {
            const int64_t half { p.fadeOut / 2 };
            len += std::min(half, p.source->frames - (offset + len));
            fadeOut = std::max<int64_t>(1, 2 * half);
            outShape = MixRegion::Shape::EqualPower;
            outCurve = 0.f;
        }

        const float gain { DbToGain(p.gainDb) };

        for (int ch = 0; ch < channels; ch++)
        {
            const float *src { p.source->channel(std::min(ch, p.source->channels - 1)) };

            for (int64_t k = 0; k < len; k++)
            {
                const int64_t at { position + k - r->position };

                if (at < 0 || at >= length || offset + k >= p.source->frames)
                    continue;

                float g { gain };

                if (k < fadeIn)
                    g *= FadeGain(float(k) / float(fadeIn), inShape, inCurve);

                if (len - 1 - k < fadeOut)
                    g *= FadeGain(float(len - 1 - k) / float(fadeOut), outShape, outCurve);

                data[size_t(ch)][size_t(at)] += src[offset + k] * g;
            }
        }
    }

    // Its file: next to the project's audio, or with the recordings of a project not saved yet
    std::error_code ec;
    const std::filesystem::path folder { m_path.empty() ? UnsavedRecordingsDir() / "Merged" : m_path.parent_path() / AudioFolder };
    std::filesystem::create_directories(folder, ec);
    const std::string base { r->shownName() };
    std::string safe { base };
    std::replace(safe.begin(), safe.end(), '/', '-');
    std::replace(safe.begin(), safe.end(), ':', '-');
    std::filesystem::path file { folder / (safe + ".wav") };

    for (int n = 2; std::filesystem::exists(file, ec); n++)
        file = folder / (safe + "-" + std::to_string(n) + ".wav");

    std::vector<const float*> pointers;

    for (const auto &ch : data)
        pointers.push_back(ch.data());

    if (!WriteWav(file, pointers.data(), channels, length, m_state.sampleRate, WavFormat::Float32, error))
        return 0;

    auto source { Source::FromSamples(std::move(data), m_state.sampleRate, base) };
    source->path = file;

    pushUndo("Flatten and Merge Take Folder");
    Region *w { FindFolder(*this, regionId, &t) };
    Region merged;
    merged.id = newId();
    merged.name = base;
    merged.source = std::move(source);
    merged.position = w->position;
    merged.length = length;
    merged.color = w->color;
    merged.muted = w->muted;
    merged.locked = w->locked;
    merged.selected = w->selected;
    std::erase_if(t->regions, [regionId](const Region &x){ return x.id == regionId; });
    t->regions.push_back(std::move(merged));
    const uint64_t id { t->regions.back().id };
    sortRegions(*t);
    changed(Regions | Selection);
    return id;
}

uint64_t Project::exportActiveTake(uint64_t regionId, bool move)
{
    Track *t {};
    const Region *r { FindFolder(*this, regionId, &t) };

    if (!r)
        return 0;

    const bool comp { r->activeComp >= 0 };
    pushUndo(std::string(move ? "Move" : "Export") + (comp ? " Comp" : " Take") + " to New Track");
    r = FindFolder(*this, regionId, &t);

    // A track like this one, right below it
    Track nt;
    nt.id = newId();
    nt.kind = Track::Kind::Audio;
    const Take *active { r->take(r->activeTake) };
    nt.name = comp ? r->comps[size_t(r->activeComp)].name : active ? active->name : t->name;
    nt.stereo = t->stereo;
    nt.input = t->input;
    nt.output = t->output;
    nt.color = t->color;
    nt.height = t->height;
    nt.stack = t->stack;

    for (Region &piece : compRegions(*r, compCrossfade()))
    {
        piece.id = newId();
        piece.selected = false;
        nt.regions.push_back(std::move(piece));
    }

    sortRegions(nt);

    // Moved: the comp (or the take) leaves the folder
    if (move)
    {
        Region &w { *FindFolder(*this, regionId, &t) };

        if (comp)
        {
            w.comps.erase(w.comps.begin() + w.activeComp);
            w.activeComp = w.comps.empty() ? -1 : 0;
        }
        else if (w.takes.size() > 1)
        {
            const uint64_t gone { w.activeTake };
            std::erase_if(w.takes, [gone](const Take &x){ return x.id == gone; });

            for (Comp &c : w.comps)
                std::erase_if(c.sections, [gone](const CompSection &s){ return s.take == gone; });

            w.activeTake = w.takes.back().id;
        }
        else
            std::erase_if(t->regions, [regionId](const Region &x){ return x.id == regionId; });
    }

    const int at { trackIndex(t->id) };
    const uint64_t id { nt.id };
    m_state.tracks.insert(m_state.tracks.begin() + at + 1, std::move(nt));
    m_selectedTrack = id;
    m_moreTracks.clear();
    syncParams();
    changed(Structure | Regions | Selection | Plugins);
    return id;
}

void Project::unpackTakeFolder(uint64_t regionId)
{
    Track *t {};
    const Region *r { FindFolder(*this, regionId, &t) };

    if (!r)
        return;

    pushUndo("Unpack Take Folder to New Tracks");
    r = FindFolder(*this, regionId, &t);
    const Region folder { *r };
    const uint64_t trackId { t->id };

    // Each take on a track of its own, below, the newest first (as the take lanes show them)
    std::vector<Track> added;

    for (size_t k = folder.takes.size(); k-- > 0; )
    {
        const Take &take { folder.takes[k] };
        Track nt;
        nt.id = newId();
        nt.kind = Track::Kind::Audio;
        nt.name = take.name;
        nt.stereo = t->stereo;
        nt.input = t->input;
        nt.output = t->output;
        nt.color = t->color;
        nt.height = t->height;
        nt.stack = t->stack;

        // What the folder shows of it
        const int64_t origin { folder.position - folder.offset };
        const int64_t a { std::max(take.start, folder.offset) }, b { std::min(take.end(), folder.offset + folder.length) };

        if (b > a && take.source)
        {
            Region piece;
            piece.id = newId();
            piece.name = take.name;
            piece.source = take.source;
            piece.position = origin + a;
            piece.offset = take.offset + (a - take.start);
            piece.length = std::min(b - a, take.source->frames - piece.offset);
            piece.gainDb = folder.gainDb;
            nt.regions.push_back(std::move(piece));
        }

        added.push_back(std::move(nt));
    }

    // The track keeps what played
    flattenTakeFolder(regionId, false);

    const int at { trackIndex(trackId) };
    m_state.tracks.insert(m_state.tracks.begin() + at + 1, added.begin(), added.end());
    m_moreTracks.clear();
    syncParams();
    changed(Structure | Regions | Selection | Plugins);
}
