// Project: the global tracks (Logic's): the time map (tempo and signature changes), the key
// changes, markers and the arrangement's sections, and moving time with what's in it.

#include <Model/Project.h>
#include <algorithm>
#include <cmath>

namespace LV
{

const TimeMap &Project::timeMap() const noexcept
{
    // Built again only when what it's made of changed (whatever changed it: edits, undo, a file)
    if (m_timeKey.rate != m_state.sampleRate || m_timeKey.tempo != m_state.tempo || m_timeKey.num != m_state.sigNum ||
        m_timeKey.den != m_state.sigDen || m_timeKey.tempos != m_state.tempoChanges || m_timeKey.signatures != m_state.signatureChanges)
    {
        m_timeKey = { m_state.sampleRate, m_state.tempo, m_state.sigNum, m_state.sigDen, m_state.tempoChanges, m_state.signatureChanges };
        m_timeMap.build(m_state.sampleRate, m_state.tempo, m_state.tempoChanges, m_state.sigNum, m_state.sigDen, m_state.signatureChanges);
    }

    return m_timeMap;
}

std::string Project::positionText(double tick) const
{
    const TimeMap::Position pos { timeMap().positionAt(tick) };
    const int64_t into { int64_t(std::floor(pos.ticks)) }, division { Ppq / 4 };
    return std::to_string(pos.bar) + " " + std::to_string(pos.beat) + " " + std::to_string(into / division + 1) + " " + std::to_string(into % division + 1);
}

std::string Project::lengthText(int64_t ticks, int64_t fromTick) const
{
    int num, den;
    timeMap().signatureOf(timeMap().barAt(double(fromTick)), num, den);
    const int64_t beat { Ppq * 4 / den }, bar { beat * num }, division { Ppq / 4 };
    const bool negative { ticks < 0 };
    ticks = std::abs(ticks);
    const int64_t bars { ticks / bar };
    ticks -= bars * bar;
    const int64_t beats { ticks / beat };
    ticks -= beats * beat;
    const int64_t divs { ticks / division };
    ticks -= divs * division;
    return std::string(negative ? "-" : "") + std::to_string(bars) + " " + std::to_string(beats) + " " + std::to_string(divs) + " " + std::to_string(ticks);
}

void Project::setGlobalTracksShown(bool shown) noexcept
{
    if (m_state.globalTracks == shown)
        return;

    m_state.globalTracks = shown;
    changed(Global | Layout);
}

void Project::setGlobalLaneShown(GlobalLane lane, bool shown) noexcept
{
    const uint32_t lanes { shown ? m_state.globalLanes | lane : m_state.globalLanes & ~uint32_t(lane) };

    if (lanes == m_state.globalLanes)
        return;

    m_state.globalLanes = lanes;
    changed(Global | Layout);
}

/* ------------------------------------------- Tempo ------------------------------------------- */

static void SortTempos(std::vector<TempoChange> &changes)
{
    std::stable_sort(changes.begin(), changes.end(), [](const TempoChange &a, const TempoChange &b){ return a.tick < b.tick; });

    // One per tick (the last one set wins)
    for (size_t i = changes.size(); i-- > 1;)
        if (changes[i].tick == changes[i - 1].tick)
            changes.erase(changes.begin() + std::ptrdiff_t(i - 1));
}

void Project::setTempoChange(int64_t tick, double bpm, bool undo)
{
    bpm = std::clamp(bpm, 20.0, 400.0);

    if (tick <= 0)
    {
        if (bpm != m_state.tempo)
        {
            if (undo)
                pushUndo("Tempo");

            setTempo(bpm);
        }

        return;
    }

    auto it { std::find_if(m_state.tempoChanges.begin(), m_state.tempoChanges.end(), [tick](const TempoChange &c){ return c.tick == tick; }) };

    if (it != m_state.tempoChanges.end() && it->bpm == bpm)
        return;

    if (undo)
        pushUndo("Tempo Change");

    const TimeMap before { timeMap() };

    if (it != m_state.tempoChanges.end())
        it->bpm = bpm;
    else
    {
        m_state.tempoChanges.push_back({ tick, bpm });
        SortTempos(m_state.tempoChanges);
    }

    retime(before);
}

void Project::moveTempoChange(size_t index, int64_t tick, double bpm, bool undo)
{
    if (index >= m_state.tempoChanges.size())
        return;

    tick = std::max<int64_t>(1, tick);
    bpm = std::clamp(bpm, 20.0, 400.0);
    TempoChange &c { m_state.tempoChanges[index] };

    if (c.tick == tick && c.bpm == bpm)
        return;

    // Not past its neighbours (they keep their order)
    if ((index > 0 && tick <= m_state.tempoChanges[index - 1].tick) ||
        (index + 1 < m_state.tempoChanges.size() && tick >= m_state.tempoChanges[index + 1].tick))
        tick = c.tick;

    if (undo)
        pushUndo("Move Tempo Change");

    const TimeMap before { timeMap() };
    c.tick = tick;
    c.bpm = bpm;
    retime(before);
}

void Project::removeTempoChange(size_t index)
{
    if (index >= m_state.tempoChanges.size())
        return;

    pushUndo("Delete Tempo Change");
    const TimeMap before { timeMap() };
    m_state.tempoChanges.erase(m_state.tempoChanges.begin() + std::ptrdiff_t(index));
    retime(before);
}

void Project::setTempoAt(int64_t tick, double bpm, bool undo)
{
    // The change the tick is after (none: the project's tempo)
    int64_t at { 0 };

    for (const TempoChange &c : m_state.tempoChanges)
        if (c.tick <= tick)
            at = c.tick;

    if (at == 0)
    {
        if (undo && std::clamp(bpm, 20.0, 400.0) != m_state.tempo)
            pushUndo("Tempo");

        setTempo(bpm);
    }
    else
        setTempoChange(at, bpm, undo);
}

/* ----------------------------------------- Signature ----------------------------------------- */

void Project::setSignatureChange(int64_t bar, int num, int den)
{
    num = std::clamp(num, 1, 16);

    if (den != 2 && den != 4 && den != 8 && den != 16)
        den = 4;

    if (bar <= 0)
    {
        if (num != m_state.sigNum || den != m_state.sigDen)
        {
            pushUndo("Time Signature");
            setSignature(num, den);
        }

        return;
    }

    auto &list { m_state.signatureChanges };
    auto it { std::find_if(list.begin(), list.end(), [bar](const SignatureChange &c){ return c.bar == bar; }) };

    if (it != list.end() && it->num == num && it->den == den)
        return;

    pushUndo("Time Signature Change");

    if (it != list.end())
    {
        it->num = num;
        it->den = den;
    }
    else
    {
        list.push_back({ bar, num, den });
        std::sort(list.begin(), list.end(), [](const SignatureChange &a, const SignatureChange &b){ return a.bar < b.bar; });
    }

    changed(Tempo);
}

void Project::removeSignatureChange(int64_t bar)
{
    auto &list { m_state.signatureChanges };
    auto it { std::find_if(list.begin(), list.end(), [bar](const SignatureChange &c){ return c.bar == bar; }) };

    if (it == list.end())
        return;

    pushUndo("Delete Time Signature Change");
    list.erase(it);
    changed(Tempo);
}

void Project::setKeyChange(int64_t bar, int root, bool minor)
{
    root = std::clamp(root, 0, 11);

    if (bar <= 0)
    {
        setKey(root, minor);
        return;
    }

    auto &list { m_state.keyChanges };
    auto it { std::find_if(list.begin(), list.end(), [bar](const KeyChange &c){ return c.bar == bar; }) };

    if (it != list.end() && it->root == root && it->minor == minor)
        return;

    pushUndo("Key Signature Change");

    if (it != list.end())
    {
        it->root = root;
        it->minor = minor;
    }
    else
    {
        list.push_back({ bar, root, minor });
        std::sort(list.begin(), list.end(), [](const KeyChange &a, const KeyChange &b){ return a.bar < b.bar; });
    }

    changed(Tempo);
}

void Project::removeKeyChange(int64_t bar)
{
    auto &list { m_state.keyChanges };
    auto it { std::find_if(list.begin(), list.end(), [bar](const KeyChange &c){ return c.bar == bar; }) };

    if (it == list.end())
        return;

    pushUndo("Delete Key Signature Change");
    list.erase(it);
    changed(Tempo);
}

void Project::keyAt(int64_t bar, int &root, bool &minor) const noexcept
{
    root = m_state.keyRoot;
    minor = m_state.keyMinor;

    for (const KeyChange &c : m_state.keyChanges)
        if (c.bar <= bar)
        {
            root = c.root;
            minor = c.minor;
        }
}

/* ------------------------------------------ Markers ------------------------------------------ */

static void SortMarkers(std::vector<Marker> &markers)
{
    std::stable_sort(markers.begin(), markers.end(), [](const Marker &a, const Marker &b){ return a.tick < b.tick; });
}

uint64_t Project::addMarker(int64_t tick, const std::string &name)
{
    tick = std::max<int64_t>(0, tick);

    // One per place
    for (const Marker &m : m_state.markers)
        if (m.tick == tick)
            return m.id;

    pushUndo("Create Marker");
    Marker m;
    m.id = newId();
    m.tick = tick;

    if (name.empty())
    {
        // The first number not taken
        int n { 1 };

        while (std::any_of(m_state.markers.begin(), m_state.markers.end(), [n](const Marker &x){ return x.name == "Marker " + std::to_string(n); }))
            n++;

        m.name = "Marker " + std::to_string(n);
    }
    else
        m.name = name;

    m_state.markers.push_back(m);
    SortMarkers(m_state.markers);
    changed(Global);
    return m.id;
}

static Marker *FindMarker(std::vector<Marker> &markers, uint64_t id) noexcept
{
    for (Marker &m : markers)
        if (m.id == id)
            return &m;

    return nullptr;
}

const Marker *Project::marker(uint64_t id) const noexcept
{
    return FindMarker(const_cast<std::vector<Marker>&>(m_state.markers), id);
}

void Project::renameMarker(uint64_t id, const std::string &name)
{
    Marker *m { FindMarker(m_state.markers, id) };

    if (!m || m->name == name || name.empty())
        return;

    pushUndo("Rename Marker");
    m = FindMarker(m_state.markers, id);
    m->name = name;
    changed(Global);
}

void Project::setMarkerColor(uint64_t id, int color)
{
    Marker *m { FindMarker(m_state.markers, id) };

    if (!m || m->color == color)
        return;

    pushUndo("Marker Color");
    m = FindMarker(m_state.markers, id);
    m->color = color;
    changed(Global);
}

void Project::moveMarker(uint64_t id, int64_t tick, bool undo)
{
    Marker *m { FindMarker(m_state.markers, id) };
    tick = std::max<int64_t>(0, tick);

    if (!m || m->tick == tick)
        return;

    if (undo)
        pushUndo("Move Marker");

    m = FindMarker(m_state.markers, id);
    m->tick = tick;
    SortMarkers(m_state.markers);
    changed(Global);
}

void Project::removeMarker(uint64_t id)
{
    if (!FindMarker(m_state.markers, id))
        return;

    pushUndo("Delete Marker");
    std::erase_if(m_state.markers, [id](const Marker &m){ return m.id == id; });
    changed(Global);
}

int64_t Project::markerEnd(const Marker &m) const noexcept
{
    if (m.length > 0)
        return m.tick + m.length;

    for (const Marker &x : m_state.markers)
        if (x.tick > m.tick)
            return x.tick;

    const int64_t bar { timeMap().barAt(double(m.tick)) };
    return timeMap().barTick(bar + 4);
}

const Marker *Project::nextMarker(int64_t tick) const noexcept
{
    for (const Marker &m : m_state.markers)
        if (m.tick > tick)
            return &m;

    return nullptr;
}

const Marker *Project::previousMarker(int64_t tick) const noexcept
{
    const Marker *found {};

    for (const Marker &m : m_state.markers)
        if (m.tick < tick)
            found = &m;

    return found;
}

/* ---------------------------------------- Arrangement ---------------------------------------- */

const std::vector<std::string> &Project::SectionNames()
{
    // Logic's arrangement marker names, in the order new markers get them
    static const std::vector<std::string> names { "Intro", "Verse", "Chorus", "Bridge", "Outro", "Pre-Chorus", "Solo", "Breakdown", "Fill", "Turnaround" };
    return names;
}

int Project::SectionColor(const std::string &name) noexcept
{
    // Each name its color (palette indexes), others by their letters
    static constexpr int Colors[] { 9, 4, 18, 13, 22, 7, 1, 16, 11, 20 };
    const auto &names { SectionNames() };

    for (size_t i = 0; i < names.size(); i++)
        if (names[i] == name)
            return Colors[i];

    unsigned hash { 0 };

    for (const char c : name)
        hash = hash * 31u + unsigned(uint8_t(c));

    return int(hash % 24u);
}

static void SortSections(std::vector<Section> &sections)
{
    std::stable_sort(sections.begin(), sections.end(), [](const Section &a, const Section &b){ return a.tick < b.tick; });
}

static Section *FindSection(std::vector<Section> &sections, uint64_t id) noexcept
{
    for (Section &x : sections)
        if (x.id == id)
            return &x;

    return nullptr;
}

const Section *Project::section(uint64_t id) const noexcept
{
    return FindSection(const_cast<std::vector<Section>&>(m_state.arrangement), id);
}

uint64_t Project::addSection()
{
    pushUndo("Create Arrangement Marker");
    Section x;
    x.id = newId();
    x.tick = m_state.arrangement.empty() ? 0 : m_state.arrangement.back().tick + m_state.arrangement.back().length;

    // Eight bars from the bar it starts in
    const int64_t bar { timeMap().barAt(double(x.tick)) };
    x.tick = timeMap().barTick(bar);
    x.length = timeMap().barTick(bar + 8) - x.tick;

    // The next name not used yet (Intro, Verse, Chorus…), else Verse again
    const auto &names { SectionNames() };
    x.name = "Verse";

    for (size_t i = 0; i < 5; i++)
        if (std::none_of(m_state.arrangement.begin(), m_state.arrangement.end(), [&](const Section &s){ return s.name == names[i]; }))
        {
            x.name = names[i];
            break;
        }

    if (!m_state.arrangement.empty() && x.name == "Verse" && m_state.arrangement.back().name == "Verse")
        x.name = "Chorus";

    x.color = SectionColor(x.name);
    clearSectionSelection();
    x.selected = true;
    m_state.arrangement.push_back(x);
    SortSections(m_state.arrangement);
    changed(Global);
    return x.id;
}

void Project::renameSection(uint64_t id, const std::string &name)
{
    Section *x { FindSection(m_state.arrangement, id) };

    if (!x || x->name == name || name.empty())
        return;

    pushUndo("Rename Arrangement Marker");
    x = FindSection(m_state.arrangement, id);
    x->name = name;
    x->color = SectionColor(name);
    changed(Global);
}

void Project::resizeSection(uint64_t id, int64_t bars, bool undo)
{
    Section *x { FindSection(m_state.arrangement, id) };

    if (!x)
        return;

    const TimeMap &map { timeMap() };
    const int64_t first { map.barAt(double(x->tick)) };
    int64_t end { map.barTick(first + std::max<int64_t>(1, bars)) };

    // Not over the next one
    for (const Section &s : m_state.arrangement)
        if (s.tick > x->tick)
        {
            end = std::min(end, s.tick);
            break;
        }

    if (end - x->tick == x->length || end <= x->tick)
        return;

    if (undo)
        pushUndo("Resize Arrangement Marker");

    x = FindSection(m_state.arrangement, id);
    x->length = end - x->tick;
    changed(Global);
}

void Project::selectSection(uint64_t id, bool add)
{
    if (!add)
        clearSectionSelection();

    Section *x { FindSection(m_state.arrangement, id) };

    if (!x)
        return;

    x->selected = add ? !x->selected : true;

    // Like Logic's: its regions selected with it
    const int64_t from { ticksToFrames(x->tick) }, to { ticksToFrames(x->tick + x->length) };

    if (!add)
        clearRegionSelection();

    for (Track &t : m_state.tracks)
        for (Region &r : t.regions)
            if (r.position >= from && r.position < to)
                r.selected = x->selected;

    changed(Global | Selection);
}

void Project::clearSectionSelection() noexcept
{
    for (Section &x : m_state.arrangement)
        x.selected = false;
}

/* ------------------------------------------- Time ------------------------------------------- */

void Project::shiftTime(int64_t fromTick, int64_t ticks, bool sections)
{
    if (ticks == 0)
        return;

    const int64_t from { ticksToFrames(fromTick) };
    const auto shifted { [this, ticks](int64_t frame){ return ticksToFrames(framesToTicks(frame) + ticks); } };

    for (Track &t : m_state.tracks)
    {
        for (Region &r : t.regions)
        {
            if (r.position < from)
                continue;

            const int64_t start { shifted(r.position) };

            if (r.midi)
            {
                r.offset = start - shifted(r.position - r.offset);
                r.length = std::max<int64_t>(1, shifted(r.end()) - start);
            }
            else if (r.follow != FlexFollow::Off)
                r.length = std::max<int64_t>(1, shifted(r.end()) - start);

            r.position = std::max<int64_t>(0, start);
        }

        sortRegions(t);
    }

    for (auto *list : { &m_state.tracks, &m_state.auxes })
        for (Track &t : *list)
            for (AutoLane &l : t.automation)
                for (AutoPoint &pt : l.points)
                    if (pt.frame >= from)
                        pt.frame = std::max<int64_t>(0, shifted(pt.frame));

    for (Marker &m : m_state.markers)
        if (m.tick >= fromTick)
            m.tick = std::max<int64_t>(0, m.tick + ticks);

    if (sections)
        for (Section &x : m_state.arrangement)
            if (x.tick >= fromTick)
                x.tick = std::max<int64_t>(0, x.tick + ticks);
}

namespace
{

// What's in a section, taken out of the project to be put back elsewhere
struct Content
{
    std::vector<std::pair<uint64_t, Region>> regions;  // Track id, region
    struct Points { uint64_t track; size_t lane; std::vector<AutoPoint> points; };
    std::vector<Points> automation;
    std::vector<Marker> markers;
};

}

void Project::moveSection(uint64_t id, int64_t tick, bool copy)
{
    const Section *found { section(id) };

    if (!found)
        return;

    const Section moved { *found };
    const int64_t a { moved.tick }, b { moved.tick + moved.length }, span { moved.length };
    tick = std::max<int64_t>(0, tick);

    if (!copy && tick >= a && tick <= b)
        return;

    pushUndo(copy ? "Copy Arrangement Marker" : "Move Arrangement Marker");
    m_undoHeld++;

    const int64_t fa { ticksToFrames(a) }, fb { ticksToFrames(b) };

    // Regions cut at its edges, so what's in it is only in it
    const auto splitAll { [this](int64_t frame) {
        for (Track &t : m_state.tracks)
            for (size_t i = 0; i < t.regions.size(); i++)
                if (!t.regions[i].takeFolder() && splitRegion(t, i, frame))
                    i++;
    } };

    splitAll(fa);
    splitAll(fb);

    // What's in it
    Content content;

    for (const Track &t : m_state.tracks)
        for (const Region &r : t.regions)
            if (r.position >= fa && r.position < fb)
                content.regions.emplace_back(t.id, r);

    for (const Track &t : m_state.tracks)
        for (size_t l = 0; l < t.automation.size(); l++)
        {
            Content::Points pts { t.id, l, {} };

            for (const AutoPoint &pt : t.automation[l].points)
                if (pt.frame >= fa && pt.frame < fb)
                    pts.points.push_back(pt);

            if (!pts.points.empty())
                content.automation.push_back(std::move(pts));
        }

    for (const Marker &m : m_state.markers)
        if (m.tick >= a && m.tick < b)
            content.markers.push_back(m);

    // Moved: taken out, and what's after it moves up
    if (!copy)
    {
        for (Track &t : m_state.tracks)
        {
            std::erase_if(t.regions, [fa, fb](const Region &r){ return r.position >= fa && r.position < fb; });

            for (AutoLane &l : t.automation)
                std::erase_if(l.points, [fa, fb](const AutoPoint &pt){ return pt.frame >= fa && pt.frame < fb; });
        }

        std::erase_if(m_state.markers, [a, b](const Marker &m){ return m.tick >= a && m.tick < b; });
        std::erase_if(m_state.arrangement, [id](const Section &x){ return x.id == id; });
        shiftTime(b, -span, true);

        if (tick >= b)
            tick -= span;
    }

    // Where it goes: what's there and after it moves later
    const int64_t dest { tick }, fd { ticksToFrames(dest) };
    splitAll(fd);
    shiftTime(dest, span, true);

    const int64_t dt { dest - a };
    const auto shifted { [this, dt](int64_t frame){ return ticksToFrames(framesToTicks(frame) + dt); } };
    clearRegionSelection();

    for (auto &[trackId, r] : content.regions)
    {
        Track *t { track(trackId) };

        if (!t)
            continue;

        const int64_t start { shifted(r.position) };

        if (r.midi)
        {
            r.offset = start - shifted(r.position - r.offset);
            r.length = std::max<int64_t>(1, shifted(r.end()) - start);
        }
        else if (r.follow != FlexFollow::Off)
            r.length = std::max<int64_t>(1, shifted(r.end()) - start);

        r.position = start;
        r.selected = true;

        if (copy)
            r.id = newId();

        t->regions.push_back(std::move(r));
        sortRegions(*t);
    }

    for (Content::Points &pts : content.automation)
    {
        Track *t { track(pts.track) };

        if (!t || pts.lane >= t->automation.size())
            continue;

        auto &points { t->automation[pts.lane].points };

        for (AutoPoint &pt : pts.points)
        {
            pt.frame = shifted(pt.frame);
            points.push_back(pt);
        }

        std::stable_sort(points.begin(), points.end(), [](const AutoPoint &x, const AutoPoint &y){ return x.frame < y.frame; });
    }

    for (Marker m : content.markers)
    {
        m.tick += dt;

        if (copy)
            m.id = newId();

        m_state.markers.push_back(m);
    }

    SortMarkers(m_state.markers);

    Section placed { moved };
    placed.tick = dest;
    placed.selected = true;

    if (copy)
        placed.id = newId();

    clearSectionSelection();
    m_state.arrangement.push_back(placed);
    SortSections(m_state.arrangement);
    m_undoHeld--;
    changed(Regions | Automation | Global | Selection);
}

void Project::deleteSection(uint64_t id, bool content)
{
    const Section *found { section(id) };

    if (!found)
        return;

    const int64_t a { found->tick }, b { found->tick + found->length };
    pushUndo("Delete Arrangement Marker");
    std::erase_if(m_state.arrangement, [id](const Section &x){ return x.id == id; });

    if (content)
    {
        const int64_t fa { ticksToFrames(a) }, fb { ticksToFrames(b) };

        for (Track &t : m_state.tracks)
        {
            for (size_t i = 0; i < t.regions.size(); i++)
                if (!t.regions[i].takeFolder() && splitRegion(t, i, fa))
                    i++;

            for (size_t i = 0; i < t.regions.size(); i++)
                if (!t.regions[i].takeFolder() && splitRegion(t, i, fb))
                    i++;

            std::erase_if(t.regions, [fa, fb](const Region &r){ return r.position >= fa && r.position < fb; });

            for (AutoLane &l : t.automation)
                std::erase_if(l.points, [fa, fb](const AutoPoint &pt){ return pt.frame >= fa && pt.frame < fb; });
        }

        std::erase_if(m_state.markers, [a, b](const Marker &m){ return m.tick >= a && m.tick < b; });
        shiftTime(b, a - b, true);
    }

    changed(Regions | Automation | Global | Selection);
}

}
