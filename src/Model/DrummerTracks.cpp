#include <Model/Project.h>
#include <algorithm>

/*
 * Drummer tracks and regions in the Project (see Model/Drummer.h for the drummers and how their
 * regions' notes are generated).
 */

namespace LV
{

// A bus nothing uses (see Stacks.cpp), with the buses taken meanwhile left out
static int FreeBusExcept(const ProjectState &s, const std::vector<int> &taken)
{
    for (int bus = 0; bus < BusCount; bus++)
    {
        bool used { std::find(taken.begin(), taken.end(), bus) != taken.end() };

        for (const auto *list : { &s.tracks, &s.auxes })
            for (const Track &t : *list)
            {
                used |= t.input.kind == Route::Bus && t.input.index == bus && t.aux();
                used |= t.output.kind == Route::Bus && t.output.index == bus;
                used |= std::find(t.portBuses.begin(), t.portBuses.end(), bus) != t.portBuses.end();

                for (const Send &send : t.sends)
                    used |= send.bus == bus;
            }

        if (!used)
            return bus;
    }

    return -1;
}

const DrummerInfo &Project::drummerOf(const Track &t) const noexcept
{
    const DrummerInfo *d { FindDrummer(t.drummer) };
    return d ? *d : DefaultDrummer();
}

uint64_t Project::makeDrummerTrack(uint64_t trackId, const PluginInfo *kit, const std::string &drummerId, std::string &error)
{
    const DrummerInfo *drummer { FindDrummer(drummerId) };

    if (!drummer)
        drummer = &DefaultDrummer();

    if (trackId)
    {
        const Track *t { track(trackId) };

        if (!t || !t->instrumentTrack())
            return 0;
    }

    pushUndo();
    m_undoHeld++;
    struct Release { int &held; ~Release() { held--; } } release { m_undoHeld };

    if (!trackId)
        trackId = addTrack(drummer->name, Track::Kind::Instrument, "").id;

    // The kit: AudioBox Drums, or the built-in one
    bool loaded { false };

    if (kit)
        loaded = setClapInstrument(trackId, *kit, error);

    if (!loaded)
    {
        for (const Patch &patch : BuiltinPatches())
            if (patch.type == Instrument::Type::Drums)
            {
                setPatch(trackId, patch);
                break;
            }
    }

    Track *t { track(trackId) };

    if (!t)
        return 0;

    const bool wasDrummer { !t->drummer.empty() };
    t->drummer = drummer->id;
    t->name = drummer->name;
    t->icon = "drums";

    // A multi-output kit: an aux track for each of its outputs past the first, under it, all in a
    // summing stack
    const auto &instance { t->instrument.instance };
    const size_t ports { instance ? instance->outputPorts() : 1 };

    if (ports > 1 && t->portBuses.empty())
    {
        std::vector<uint64_t> ids { trackId };
        std::vector<int> taken;
        std::vector<Track> auxes;

        for (size_t port = 1; port < ports && port <= 16; port++)
        {
            const int bus { FreeBusExcept(m_state, taken) };

            if (bus < 0)
                break;

            taken.push_back(bus);
            Track a;
            a.id = newId();
            a.kind = Track::Kind::Aux;
            a.name = instance->outputName(port);
            a.stereo = true;
            a.input = { Route::Bus, bus };
            a.output = t->output;
            a.color = t->color;
            a.icon = "drums";
            ids.push_back(a.id);
            auxes.push_back(std::move(a));
        }

        t->portBuses = taken;
        const int at { trackIndex(trackId) };
        m_state.tracks.insert(m_state.tracks.begin() + at + 1, std::make_move_iterator(auxes.begin()), std::make_move_iterator(auxes.end()));
        syncParams();

        if (const uint64_t main { createStack(ids, true) })
            if (Track *m { track(main) })
            {
                m->name = "Drums";
                m->icon = "drums";
            }
    }

    // Its regions become Drummer regions; an empty track gets one, 8 bars from the start
    t = track(trackId);

    if (t->regions.empty())
        addDrummerRegion(trackId, barFrame(0), barFrame(8) - barFrame(0));
    else if (!wasDrummer)
        for (Region &r : t->regions)
            if (r.midi && !r.drummer)
            {
                r.drummer = true;
                r.drummerParams = drummer->presets.front().second;
                r.drummerParams.preset = drummer->presets.front().first;
                r.drummerKey = 0;
            }

    m_selectedTrack = trackId;
    changed(Structure | Regions | Routing | MixerCh | Selection | Plugins | Notes);
    return trackId;
}

uint64_t Project::addDrummerRegion(uint64_t trackId, int64_t position, int64_t length)
{
    const Track *t { track(trackId) };

    if (!t || !t->instrumentTrack() || length <= 0)
        return 0;

    const DrummerInfo &d { drummerOf(*t) };
    const uint64_t id { addMidiRegion(trackId, position, length, {}, d.name) };

    if (Region *r { findRegion(id) })
    {
        r->drummer = true;
        r->drummerParams = d.presets.front().second;
        r->drummerParams.preset = d.presets.front().first;
        r->drummerKey = 0;
        changed(Regions | Notes);
    }

    return id;
}

void Project::setDrummerParams(uint64_t regionId, const DrummerParams &params, bool undo)
{
    Region *r { findRegion(regionId) };

    if (!r || !r->drummer || r->drummerParams == params)
        return;

    if (undo)
        pushUndo();

    r = findRegion(regionId);
    r->drummerParams = params;
    changed(Regions | Notes);
}

void Project::setTrackDrummer(uint64_t trackId, const std::string &drummerId)
{
    Track *t { track(trackId) };
    const DrummerInfo *d { FindDrummer(drummerId) };

    if (!t || !d || t->drummer == drummerId)
        return;

    pushUndo();
    t = track(trackId);
    const std::string oldName { drummerOf(*t).name };
    const bool namedAfter { t->name == oldName };
    t->drummer = d->id;

    if (namedAfter)
        t->name = d->name;

    for (Region &r : t->regions)
        if (r.drummer)
        {
            const DrummerParams old { r.drummerParams };
            r.drummerParams = d->presets.front().second;
            r.drummerParams.preset = d->presets.front().first;
            r.drummerParams.seed = old.seed;

            if (old.fillsLocked)
            {
                r.drummerParams.fills = old.fills;
                r.drummerParams.fillsLocked = true;
            }

            if (old.swingLocked)
            {
                r.drummerParams.swing = old.swing;
                r.drummerParams.swing16 = old.swing16;
                r.drummerParams.swingLocked = true;
            }

            if (r.name == oldName)
                r.name = d->name;
        }

    changed(Structure | Regions | Notes);
}

void Project::convertDrummerToMidi(uint64_t regionId)
{
    Region *r { findRegion(regionId) };

    if (!r || !r->drummer)
        return;

    pushUndo();
    r = findRegion(regionId);
    r->drummer = false;
    r->drummerKey = 0;
    changed(Regions | Notes);
}

void Project::syncDrummers() noexcept
{
    const TimeMap &map { timeMap() };

    for (Track &t : m_state.tracks)
    {
        if (!t.instrumentTrack())
            continue;

        for (Region &r : t.regions)
        {
            if (!r.drummer)
                continue;

            // Counted from the bar its content starts in, with that bar's signature
            const int64_t origin { contentOrigin(r) };
            const int64_t bar { map.barAt(double(origin)) };
            const int64_t startTick { origin - map.barTick(bar) };
            int num { 4 }, den { 4 };
            map.signatureOf(bar, num, den);
            const int64_t length { std::max<int64_t>(0, framesToTicks(r.end()) - origin) };
            const DrummerInfo &d { drummerOf(t) };

            // What the notes depend on (FNV-1a)
            uint64_t key { 1469598103934665603ull };
            const auto mix { [&key](uint64_t v) { for (int i = 0; i < 8; i++) { key ^= (v >> (i * 8)) & 0xFF; key *= 1099511628211ull; } } };
            const DrummerParams &p { r.drummerParams };
            mix(r.id);
            mix(uint64_t(startTick));
            mix(uint64_t(length));
            mix(uint64_t(num) << 8 | uint64_t(den));
            mix(std::hash<std::string>{}(d.id));
            mix(uint64_t(p.complexity * 1e4f));
            mix(uint64_t(p.loudness * 1e4f));
            for (int i = 0; i < int(KitPiece::Count); i++)
                mix(uint64_t(p.pieceOn[i]) << 8 | uint64_t(p.pattern[i]));
            mix(uint64_t(p.fills * 1e4f));
            mix(uint64_t(p.swing * 1e4f) << 1 | uint64_t(p.swing16));
            mix(uint64_t((p.feel + 1.f) * 1e4f));
            mix(uint64_t(p.ghostNotes * 1e4f));
            mix(uint64_t(p.hiHatOpen * 1e4f));
            mix(uint64_t(p.halfTime) << 32 | p.seed);

            if (key == r.drummerKey && !r.notes.empty())
                continue;

            r.drummerKey = key;
            r.notes = GenerateDrummer(d, p, startTick, length, num, den, r.id);
        }
    }
}

}
