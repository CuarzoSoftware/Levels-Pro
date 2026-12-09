#include <Model/Project.h>
#include <Audio/MidiFile.h>
#include <Core/Json.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

namespace fs = std::filesystem;

namespace LV
{

static constexpr size_t MaxUndo { 200 };
static constexpr int ColorCount { 24 };

Region *Track::region(uint64_t regionId) noexcept
{
    for (auto &r : regions)
        if (r.id == regionId)
            return &r;

    return nullptr;
}

Project::Project() noexcept
{
    syncParams();
}

/* -------------------------------------------- State -------------------------------------------- */

Track *Project::track(uint64_t id) noexcept
{
    for (auto *list : { &m_state.tracks, &m_state.auxes })
        for (auto &t : *list)
            if (t.id == id)
                return &t;

    return nullptr;
}

Track *Project::selectedAudioTrack() noexcept
{
    Track *t { track(m_selectedTrack) };
    return t && !t->aux() ? t : nullptr;
}

int Project::trackIndex(uint64_t id) const noexcept
{
    for (size_t i = 0; i < m_state.tracks.size(); i++)
        if (m_state.tracks[i].id == id)
            return int(i);

    return -1;
}

void Project::selectTrack(uint64_t id) noexcept
{
    if (m_selectedTrack == id)
        return;

    m_selectedTrack = id;
    changed(Selection);
}

void Project::setTempo(double bpm) noexcept
{
    bpm = std::clamp(bpm, 20.0, 400.0);

    if (bpm == m_state.tempo)
        return;

    /* MIDI regions keep their place in bars and beats, like their notes (ticks): they move and
     * resize with the tempo. Through ticks, so those on the grid stay exactly on it however many
     * times the tempo changes (dragging it). Audio regions keep their time. So does the cycle,
     * like Logic's (set in bars and beats). */
    const double before { framesPerTick() };
    m_state.tempo = bpm;
    const double after { framesPerTick() };
    const auto convert = [before, after](int64_t frames){
        return int64_t(std::llround(double(std::llround(double(frames) / before)) * after));
    };

    bool moved { false };

    for (auto *list : { &m_state.tracks, &m_state.auxes })
        for (Track &t : *list)
            for (Region &r : t.regions)
            {
                if (!r.midi)
                    continue;

                const int64_t start { convert(r.position) };
                r.length = std::max<int64_t>(1, convert(r.position + r.length) - start);
                r.position = start;
                r.offset = convert(r.offset);
                r.loopSpan = convert(r.loopSpan);
                moved = true;
            }

    // Automation too: it's placed in bars and beats (Logic's is)
    for (auto *list : { &m_state.tracks, &m_state.auxes })
        for (Track &t : *list)
            for (AutoLane &l : t.automation)
                for (AutoPoint &pt : l.points)
                {
                    pt.frame = convert(pt.frame);
                    moved = true;
                }

    const bool cycle { m_state.cycleEnd > m_state.cycleStart };

    if (cycle)
    {
        m_state.cycleStart = convert(m_state.cycleStart);
        m_state.cycleEnd = convert(m_state.cycleEnd);
    }

    changed(Tempo | (moved ? Regions | Automation : 0) | (cycle ? Cycle : 0));
}

void Project::setSignature(int num, int den) noexcept
{
    num = std::clamp(num, 1, 16);

    if (den != 2 && den != 4 && den != 8 && den != 16)
        den = 4;

    if (num == m_state.sigNum && den == m_state.sigDen)
        return;

    m_state.sigNum = num;
    m_state.sigDen = den;
    changed(Tempo);
}

int64_t Project::length() const noexcept
{
    int64_t end { 0 };

    for (const auto &t : m_state.tracks)
        for (const auto &r : t.regions)
            end = std::max(end, soundingEnd(t, r));

    return end;
}

int64_t Project::loopLimit() const noexcept
{
    int64_t end { 0 };

    for (const auto &t : m_state.tracks)
        for (const auto &r : t.regions)
            end = std::max(end, r.end());

    const double bar { framesPerBar() };
    return int64_t(std::llround(std::max(std::ceil(double(end) / bar), double(MinEndBars)) * bar));
}

int64_t Project::soundingEnd(const Track &track, const Region &region) const noexcept
{
    if (!region.loop || region.length <= 0)
        return region.end();

    int64_t end { loopLimit() };

    if (region.loopSpan > 0)
        end = std::min(end, region.position + region.loopSpan);

    for (const Region &r : track.regions)
        if (r.position >= region.end() && r.id != region.id)
            end = std::min(end, r.position);

    return std::max(end, region.end());
}

void Project::toggleLoopSelectedRegions()
{
    const auto selected { selectedRegions() };

    if (selected.empty())
        return;

    pushUndo();
    bool all { true };

    for (const Region *r : selected)
        all &= r->loop;

    for (Region *r : selected)
    {
        r->loop = !all;
        r->loopSpan = 0;
    }

    changed(Regions);
}

/* -------------------------------------------- Tracks ------------------------------------------- */

Track &Project::addTrack(const std::string &name, Track::Kind kind, const std::string &patchName)
{
    pushUndo();
    Track t;
    t.id = newId();
    t.kind = kind == Track::Kind::Instrument ? kind : Track::Kind::Audio;

    // The next color of the palette not used by the track before
    t.color = m_state.tracks.empty() ? 0 : (m_state.tracks.back().color + 1) % ColorCount;

    if (t.instrumentTrack())
    {
        // Stereo, played by the built-in instrument set to the patch, and named after it (like Logic)
        const Patch *patch { FindPatch(patchName.empty() ? "Electric Piano" : patchName) };

        if (!patch)
            patch = &BuiltinPatches().front();

        t.stereo = true;
        t.input = { Route::None, 0 };
        t.instrument.type = patch->type;
        t.instrument.patch = patch->name;
        t.instrument.instance = CreateBuiltin(patch->type, m_state.sampleRate, patch);
        t.instrument.name = t.instrument.instance->name();
        t.name = name.empty() ? patch->name : name;
    }
    else
        t.name = name.empty() ? "Audio " + std::to_string(m_state.tracks.size() + 1) : name;

    // After the selected one, like Logic
    const int at { trackIndex(m_selectedTrack) };
    auto it { m_state.tracks.insert(at < 0 ? m_state.tracks.end() : m_state.tracks.begin() + at + 1, std::move(t)) };
    m_selectedTrack = it->id;
    syncParams();
    changed(Structure | Selection | Plugins);
    return *it;
}

/* ------------------------------------------ Instruments ---------------------------------------- */

Track *Project::selectedInstrumentTrack() noexcept
{
    Track *t { track(m_selectedTrack) };
    return t && t->instrumentTrack() ? t : nullptr;
}

void Project::setPatch(uint64_t trackId, const Patch &patch)
{
    Track *t { track(trackId) };

    if (!t || !t->instrumentTrack())
        return;

    pushUndo();
    t = track(trackId);

    // Named after its patch: it takes the new one's name (a name of its own stays)
    const bool namedAfterPatch { t->name == t->instrument.patch || t->name == t->instrument.name };

    // A new instance: the undo step keeps the old one, as it was
    t->instrument.instance = CreateBuiltin(patch.type, m_state.sampleRate, &patch);
    t->instrument.type = patch.type;
    t->instrument.clapId.clear();
    t->instrument.path.clear();
    t->instrument.state.clear();
    t->instrument.patch = patch.name;
    t->instrument.name = t->instrument.instance->name();

    if (namedAfterPatch)
        t->name = patch.name;

    dropAutomation(*t, { AutoTarget::Kind::Plugin, 0 });
    changed(Plugins | Structure | Automation);
}

bool Project::setClapInstrument(uint64_t trackId, const PluginInfo &info, std::string &error)
{
    Track *t { track(trackId) };

    if (!t || !t->instrumentTrack())
    {
        error = "It isn't a software instrument track";
        return false;
    }

    auto instance { CreateClapInstrument(info.path, info.id, m_state.sampleRate, error) };

    if (!instance)
        return false;

    pushUndo();
    t = track(trackId);
    const bool namedAfterPatch { t->name == t->instrument.patch || t->name == t->instrument.name };
    t->instrument.type = Instrument::Type::Clap;
    t->instrument.clapId = info.id;
    t->instrument.path = info.path;
    t->instrument.name = info.name;
    t->instrument.patch.clear();
    t->instrument.state.clear();
    t->instrument.instance = std::move(instance);

    if (namedAfterPatch)
        t->name = info.name;

    dropAutomation(*t, { AutoTarget::Kind::Plugin, 0 });
    changed(Plugins | Structure | Automation);
    return true;
}

void Project::removeInstrument(uint64_t trackId)
{
    Track *t { track(trackId) };

    if (!t || !t->instrumentTrack() || !t->instrument.instance)
        return;

    pushUndo();
    t = track(trackId);
    t->instrument = {};
    t->instrument.name.clear();
    dropAutomation(*t, { AutoTarget::Kind::Plugin, 0 });
    changed(Plugins | Automation);
}

void Project::loadInstrument(Track &t)
{
    InstrumentSlot &slot { t.instrument };

    if (slot.instance || !t.instrumentTrack())
        return;

    if (slot.type == Instrument::Type::Clap)
    {
        if (slot.clapId.empty())
            return;

        std::string error;
        slot.instance = CreateClapInstrument(slot.path, slot.clapId, m_state.sampleRate, error);

        if (!slot.instance)
        {
            m_pluginErrors.emplace_back(slot.name + ": " + error);
            return;
        }
    }
    else
        slot.instance = CreateBuiltin(slot.type, m_state.sampleRate, FindPatch(slot.patch));

    if (!slot.state.empty())
        slot.instance->loadState(slot.state);

    slot.state.clear();

    if (slot.name.empty())
        slot.name = slot.instance->name();
}

uint64_t Project::addMidiRegion(uint64_t trackId, int64_t position, int64_t length, std::vector<Note> notes, const std::string &name)
{
    Track *t { track(trackId) };

    if (!t || !t->instrumentTrack() || length <= 0)
        return 0;

    pushUndo();
    t = track(trackId);
    clearRegionSelection();
    Region r;
    r.id = newId();
    r.midi = true;
    r.name = name.empty() ? t->name : name;
    r.position = std::max<int64_t>(0, position);
    r.length = length;
    r.selected = true;
    std::stable_sort(notes.begin(), notes.end(), [](const Note &a, const Note &b){ return a.start < b.start; });
    r.notes = std::move(notes);
    const uint64_t id { r.id };
    t->regions.emplace_back(std::move(r));
    cutUnder(*t, { id });
    changed(Regions | Selection | Notes);
    return id;
}

int Project::importMidi(const MidiFileData &data, int64_t frame)
{
    if (data.tracks.empty())
        return 0;

    pushUndo();
    m_undoHeld++;

    bool empty { true };

    for (const auto &t : m_state.tracks)
        empty &= t.regions.empty();

    if (empty)
    {
        setTempo(data.tempo);
        setSignature(data.sigNum, data.sigDen);
    }

    frame = std::max<int64_t>(0, frame);
    const int64_t ticksPerBar { std::max<int64_t>(1, Ppq * 4 * m_state.sigNum / m_state.sigDen) };
    int made { 0 };

    for (const auto &mt : data.tracks)
    {
        const std::string patch { PatchForProgram(mt.program, mt.drums) };
        const uint64_t id { addTrack(mt.name, Track::Kind::Instrument, patch).id };
        int64_t end { 0 };

        for (const auto &n : mt.notes)
            end = std::max(end, n.end());

        const int64_t bars { std::max<int64_t>(1, (end + ticksPerBar - 1) / ticksPerBar) };
        addMidiRegion(id, frame, ticksToFrames(bars * ticksPerBar), mt.notes, mt.name);
        made++;
    }

    m_undoHeld--;
    return made;
}

void Project::commitNotes(bool selectionOnly, bool sort)
{
    if (selectionOnly)
    {
        changed(Selection);
        return;
    }

    for (auto &t : m_state.tracks)
        if (sort)
            for (auto &r : t.regions)
                if (r.midi)
                    std::stable_sort(r.notes.begin(), r.notes.end(), [](const Note &a, const Note &b){ return a.start < b.start; });

    changed(Notes);
}

void Project::setTrackHeight(uint64_t id, float height, bool all) noexcept
{
    height = std::clamp(std::round(height), MinTrackHeight, MaxTrackHeight);
    bool any { false };

    for (Track &t : m_state.tracks)
        if ((all || t.id == id) && t.height != height)
        {
            t.height = height;
            any = true;
        }

    if (any)
        changed(Layout);
}

double Project::trackTop(int index) const noexcept
{
    const int count { int(m_state.tracks.size()) };
    double y { 0.0 };

    for (int i = 0; i < std::min(index, count); i++)
        y += trackSpan(m_state.tracks[size_t(i)]);

    return y + double(std::max(0, index - count)) * DefaultTrackHeight;
}

int Project::trackIndexAt(double y) const noexcept
{
    if (y < 0.0)
        return -1;

    int i { 0 };

    for (const Track &t : m_state.tracks)
    {
        const double span { trackSpan(t) };

        if (y < span)
            return i;

        y -= span;
        i++;
    }

    return i + int(y / DefaultTrackHeight);
}

void Project::removeTrack(uint64_t id)
{
    // An aux: what goes to its bus is left going there (like Logic)
    for (size_t a = 0; a < m_state.auxes.size(); a++)
        if (m_state.auxes[a].id == id)
        {
            pushUndo();
            m_state.auxes.erase(m_state.auxes.begin() + long(a));

            if (m_selectedTrack == id)
                m_selectedTrack = m_state.tracks.empty() ? 0 : m_state.tracks.back().id;

            changed(Structure | Routing | Selection);
            return;
        }

    const int i { trackIndex(id) };

    if (i < 0)
        return;

    pushUndo();
    m_state.tracks.erase(m_state.tracks.begin() + i);

    if (m_selectedTrack == id)
        m_selectedTrack = m_state.tracks.empty() ? 0 : m_state.tracks[size_t(std::min<int>(i, int(m_state.tracks.size()) - 1))].id;

    changed(Structure | Regions | Selection);
}

void Project::renameTrack(uint64_t id, const std::string &name)
{
    Track *t { track(id) };

    if (!t || name.empty() || t->name == name)
        return;

    pushUndo();
    t->name = name;
    changed(Structure);
}

void Project::moveTrack(uint64_t id, int toIndex)
{
    const int from { trackIndex(id) };
    toIndex = std::clamp(toIndex, 0, int(m_state.tracks.size()) - 1);

    if (from < 0 || from == toIndex)
        return;

    pushUndo();
    Track t { std::move(m_state.tracks[size_t(from)]) };
    m_state.tracks.erase(m_state.tracks.begin() + from);
    m_state.tracks.insert(m_state.tracks.begin() + toIndex, std::move(t));
    changed(Structure | Regions);
}

/* -------------------------------------------- Mixer -------------------------------------------- */

void Project::syncParams() noexcept
{
    for (auto *list : { &m_state.tracks, &m_state.auxes })
        for (auto &t : *list)
        {
            t.params->gain.store(DbToGain(t.gainDb));
            t.params->pan.store(t.pan);
            t.params->mute.store(t.mute);
            t.params->solo.store(t.solo);

            for (auto &slot : t.plugins)
                if (slot.instance)
                    slot.instance->bypass.store(slot.bypass);

            for (auto &send : t.sends)
            {
                send.params->gain.store(send.bypass ? 0.f : DbToGain(send.levelDb));
                send.params->bypass.store(send.bypass);
            }
        }

    masterParams->gain.store(DbToGain(m_state.masterGainDb));

    for (auto &slot : m_state.masterPlugins)
        if (slot.instance)
            slot.instance->bypass.store(slot.bypass);
}

/* ------------------------------------------- Routing ------------------------------------------- */

void Project::setTrackStereo(uint64_t id, bool stereo)
{
    Track *t { track(id) };

    if (t && t->instrumentTrack())
        return; // Instruments play in stereo

    if (!t || t->stereo == stereo)
        return;

    pushUndo();
    t = track(id);
    t->stereo = stereo;

    if (stereo && t->input.kind == Route::Device)
        t->input.index &= ~1;

    changed(Routing);
}

void Project::setTrackInput(uint64_t id, Route input)
{
    Track *t { track(id) };

    if (!t || t->input == input)
        return;

    pushUndo();
    track(id)->input = input;
    changed(Routing);
}

const Track *Project::busReceiver(int bus) const noexcept
{
    for (const Track &a : m_state.auxes)
        if (a.input.kind == Route::Bus && a.input.index == bus)
            return &a;

    return nullptr;
}

Track &Project::addAux(int bus)
{
    // The lowest number free: Aux 1, Aux 2…
    int n { 1 };

    while (std::any_of(m_state.auxes.begin(), m_state.auxes.end(), [n](const Track &a){ return a.name == "Aux " + std::to_string(n); }))
        n++;

    Track a;
    a.id = newId();
    a.kind = Track::Kind::Aux;
    a.name = "Aux " + std::to_string(n);
    a.stereo = true;
    a.input = { Route::Bus, bus };
    a.output = { Route::Master, 0 };
    a.color = (m_state.tracks.size() + m_state.auxes.size()) % ColorCount;
    m_state.auxes.emplace_back(std::move(a));
    syncParams();
    return m_state.auxes.back();
}

uint64_t Project::setTrackOutput(uint64_t id, Route output)
{
    Track *t { track(id) };

    if (!t || t->output == output)
        return 0;

    pushUndo();
    track(id)->output = output;
    uint64_t made { 0 };
    uint32_t changes { Routing };

    if (output.kind == Route::Bus && !busReceiver(output.index))
    {
        made = addAux(output.index).id;
        changes |= Structure;
    }

    changed(changes);
    return made;
}

uint64_t Project::destination(uint64_t id) const noexcept
{
    const Track *t { track(id) };

    if (t && t->output.kind == Route::Bus)
        if (const Track *aux { busReceiver(t->output.index) }; aux && aux->id != id)
            return aux->id;

    return 0;
}

std::string Project::RouteName(Route route, bool input, bool stereo)
{
    const std::string n { std::to_string(route.index + 1) };

    switch (route.kind)
    {
    case Route::None:
        return input ? "No Input" : "No Output";
    case Route::Master:
        return "Stereo Out";
    case Route::Bus:
        return "Bus " + n;
    case Route::Device:
        if (input && !stereo)
            return "Input " + n;

        return std::string(input ? "Input " : "Output ") + n + "-" + std::to_string(route.index + 2);
    }

    return {};
}

/* -------------------------------------------- Sends -------------------------------------------- */

Send *Project::send(uint64_t trackId, uint64_t sendId) noexcept
{
    if (Track *t { track(trackId) })
        for (auto &s : t->sends)
            if (s.id == sendId)
                return &s;

    return nullptr;
}

uint64_t Project::addSend(uint64_t trackId, int bus)
{
    if (!track(trackId) || bus < 0 || bus >= BusCount)
        return 0;

    pushUndo();
    Send s;
    s.id = newId();
    s.bus = bus;
    const uint64_t id { s.id };
    track(trackId)->sends.emplace_back(std::move(s));
    uint32_t changes { Routing };

    if (!busReceiver(bus))
    {
        addAux(bus);
        changes |= Structure;
    }

    syncParams();
    changed(changes);
    return id;
}

void Project::setSendBus(uint64_t trackId, uint64_t sendId, int bus)
{
    Send *s { send(trackId, sendId) };

    if (!s || s->bus == bus || bus < 0 || bus >= BusCount)
        return;

    pushUndo();
    send(trackId, sendId)->bus = bus;
    uint32_t changes { Routing };

    if (!busReceiver(bus))
    {
        addAux(bus);
        changes |= Structure;
    }

    changed(changes);
}

void Project::removeSend(uint64_t trackId, uint64_t sendId)
{
    Track *t { track(trackId) };

    if (!t || !send(trackId, sendId))
        return;

    pushUndo();
    t = track(trackId);
    std::erase_if(t->sends, [sendId](const Send &s){ return s.id == sendId; });
    dropAutomation(*t, { AutoTarget::Kind::Send, sendId });
    changed(Routing | Automation);
}

void Project::setSendMode(uint64_t trackId, uint64_t sendId, SendMode mode)
{
    Send *s { send(trackId, sendId) };

    if (!s || s->mode == mode)
        return;

    pushUndo();
    send(trackId, sendId)->mode = mode;
    changed(Routing);
}

void Project::setSendBypass(uint64_t trackId, uint64_t sendId, bool bypass)
{
    Send *s { send(trackId, sendId) };

    if (!s || s->bypass == bypass)
        return;

    pushUndo();
    s = send(trackId, sendId);
    s->bypass = bypass;
    s->params->gain.store(bypass ? 0.f : DbToGain(s->levelDb));
    s->params->bypass.store(bypass);
    changed(Routing);
}

void Project::setSendLevel(uint64_t trackId, uint64_t sendId, float db) noexcept
{
    Send *s { send(trackId, sendId) };
    db = std::clamp(db, MinGainDb, MaxGainDb);

    if (!s || s->levelDb == db)
        return;

    s->levelDb = db;
    s->params->gain.store(s->bypass ? 0.f : DbToGain(db));
    changed(MixerCh);

    if (controlMoved)
        controlMoved(trackId, { AutoTarget::Kind::Send, sendId }, DbToFader(db));
}

/* ------------------------------------------- Plug-ins ------------------------------------------ */

std::vector<PluginSlot> *Project::plugins(uint64_t trackId) noexcept
{
    if (trackId == 0)
        return &m_state.masterPlugins;

    Track *t { track(trackId) };
    return t ? &t->plugins : nullptr;
}

PluginSlot *Project::plugin(uint64_t trackId, uint64_t slotId) noexcept
{
    if (auto *slots { plugins(trackId) })
        for (auto &slot : *slots)
            if (slot.id == slotId)
                return &slot;

    return nullptr;
}

uint64_t Project::addPlugin(uint64_t trackId, const PluginInfo &info, std::string &error)
{
    if (!plugins(trackId))
    {
        error = "The track is gone";
        return 0;
    }

    auto instance { PluginInstance::Create(info.path, info.id, m_state.sampleRate, error) };

    if (!instance)
        return 0;

    pushUndo();
    PluginSlot slot;
    slot.id = newId();
    slot.clapId = info.id;
    slot.path = info.path;
    slot.name = info.name;
    slot.instance = std::move(instance);
    const uint64_t id { slot.id };
    plugins(trackId)->emplace_back(std::move(slot));
    changed(Plugins);
    return id;
}

uint64_t Project::replacePlugin(uint64_t trackId, uint64_t slotId, const PluginInfo &info, std::string &error)
{
    if (!plugin(trackId, slotId))
    {
        error = "The plug-in is gone";
        return 0;
    }

    auto instance { PluginInstance::Create(info.path, info.id, m_state.sampleRate, error) };

    if (!instance)
        return 0;

    // The undo step keeps the one replaced, as it is
    pushUndo();
    PluginSlot &slot { *plugin(trackId, slotId) };
    PluginSlot next;
    next.id = newId();
    next.clapId = info.id;
    next.path = info.path;
    next.name = info.name;
    next.bypass = slot.bypass;
    next.instance = std::move(instance);
    next.instance->bypass.store(next.bypass);
    const uint64_t id { next.id };
    slot = std::move(next);

    if (Track *t { track(trackId) })
        dropAutomation(*t, { AutoTarget::Kind::Plugin, slotId });

    changed(Plugins | Automation);
    return id;
}

void Project::removePlugin(uint64_t trackId, uint64_t slotId)
{
    auto *slots { plugins(trackId) };

    if (!slots || !plugin(trackId, slotId))
        return;

    // The undo step keeps the plug-in itself, as it is: undoing brings it back with its settings
    pushUndo();
    slots = plugins(trackId);
    std::erase_if(*slots, [slotId](const PluginSlot &s){ return s.id == slotId; });

    if (Track *t { track(trackId) })
        dropAutomation(*t, { AutoTarget::Kind::Plugin, slotId });

    changed(Plugins | Automation);
}

void Project::setPluginBypass(uint64_t trackId, uint64_t slotId, bool bypass) noexcept
{
    PluginSlot *slot { plugin(trackId, slotId) };

    if (!slot || slot->bypass == bypass)
        return;

    slot->bypass = bypass;

    if (slot->instance)
        slot->instance->bypass.store(bypass);

    changed(Plugins);
}

bool Project::idlePlugins()
{
    bool latency { false };

    for (auto &t : m_state.tracks)
    {
        for (auto &slot : t.plugins)
            if (slot.instance)
                latency |= slot.instance->idle();

        if (t.instrument.instance)
            latency |= t.instrument.instance->idle();
    }

    for (auto &t : m_state.auxes)
        for (auto &slot : t.plugins)
            if (slot.instance)
                latency |= slot.instance->idle();

    for (auto &slot : m_state.masterPlugins)
        if (slot.instance)
            latency |= slot.instance->idle();

    return latency;
}

void Project::loadPlugins(std::vector<PluginSlot> &slots)
{
    for (auto &slot : slots)
    {
        if (slot.instance)
            continue;

        if (slot.id == 0)
            slot.id = newId();

        std::string error;
        slot.instance = PluginInstance::Create(slot.path, slot.clapId, m_state.sampleRate, error);

        if (!slot.instance)
        {
            m_pluginErrors.emplace_back(slot.name + ": " + error);
            continue;
        }

        slot.instance->loadState(slot.state);
        slot.instance->bypass.store(slot.bypass);
        slot.state.clear();
    }
}

/* Plug-in states are binary: base64 in the project file */

static std::string Base64(const std::vector<uint8_t> &data)
{
    static constexpr char Chars[] { "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/" };
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);

    for (size_t i = 0; i < data.size(); i += 3)
    {
        const uint32_t n { uint32_t(data[i]) << 16 | (i + 1 < data.size() ? uint32_t(data[i + 1]) << 8 : 0) | (i + 2 < data.size() ? uint32_t(data[i + 2]) : 0) };
        out += Chars[n >> 18 & 63];
        out += Chars[n >> 12 & 63];
        out += i + 1 < data.size() ? Chars[n >> 6 & 63] : '=';
        out += i + 2 < data.size() ? Chars[n & 63] : '=';
    }

    return out;
}

static std::vector<uint8_t> FromBase64(const std::string &text)
{
    std::vector<uint8_t> out;
    uint32_t acc { 0 };
    int bits { 0 };

    for (const char c : text)
    {
        int v;

        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else continue;

        acc = acc << 6 | uint32_t(v);
        bits += 6;

        if (bits >= 8)
        {
            bits -= 8;
            out.push_back(uint8_t(acc >> bits & 0xFF));
        }
    }

    return out;
}

static Json RouteToJson(Route route)
{
    static const char *Kinds[] { "none", "master", "device", "bus" };
    Json j { Json::Object() };
    j.set("kind", Kinds[route.kind]);

    if (route.kind == Route::Device || route.kind == Route::Bus)
        j.set("index", route.index);

    return j;
}

static Route RouteFromJson(const Json &j, Route fallback)
{
    const std::string kind { j["kind"].string() };
    const int index { int(j["index"].number()) };

    if (kind == "none")
        return { Route::None, 0 };
    if (kind == "master")
        return { Route::Master, 0 };
    if (kind == "device" && index >= 0 && index < MaxDeviceChannels)
        return { Route::Device, index };
    if (kind == "bus" && index >= 0 && index < BusCount)
        return { Route::Bus, index };

    return fallback;
}

static const char *SendModeNames[] { "preFader", "postFader", "postPan" };

static Json SendsToJson(const std::vector<Send> &sends)
{
    Json list { Json::Array() };

    for (const Send &s : sends)
    {
        Json j { Json::Object() };
        j.set("bus", s.bus);
        j.set("levelDb", double(s.levelDb));
        j.set("mode", SendModeNames[int(s.mode)]);

        if (s.bypass)
            j.set("bypass", true);

        list.push(std::move(j));
    }

    return list;
}

static std::vector<Send> SendsFromJson(const Json &list, uint64_t &id)
{
    std::vector<Send> sends;

    for (const Json &j : list.items())
    {
        const int bus { int(j["bus"].number(-1)) };

        if (bus < 0 || bus >= BusCount)
            continue;

        Send s;
        s.id = id++;
        s.bus = bus;
        s.levelDb = std::clamp(float(j["levelDb"].number()), MinGainDb, MaxGainDb);
        s.bypass = j["bypass"].boolean();

        for (int m = 0; m < 3; m++)
            if (j["mode"].string() == SendModeNames[m])
                s.mode = SendMode(m);

        sends.emplace_back(std::move(s));
    }

    return sends;
}

static Json PluginsToJson(const std::vector<PluginSlot> &slots)
{
    Json list { Json::Array() };

    for (const auto &slot : slots)
    {
        Json j { Json::Object() };
        j.set("clap", slot.clapId);
        j.set("path", slot.path);
        j.set("name", slot.name);
        j.set("bypass", slot.bypass);

        // A missing plug-in keeps the state it came with
        const auto state { slot.instance ? slot.instance->saveState() : slot.state };

        if (!state.empty())
            j.set("state", Base64(state));

        list.push(std::move(j));
    }

    return list;
}

static std::vector<PluginSlot> PluginsFromJson(const Json &list)
{
    std::vector<PluginSlot> slots;

    for (const Json &j : list.items())
    {
        PluginSlot slot;
        slot.clapId = j["clap"].string();
        slot.path = j["path"].string();
        slot.name = j["name"].string(slot.clapId);
        slot.bypass = j["bypass"].boolean();
        slot.state = FromBase64(j["state"].string());

        if (!slot.clapId.empty())
            slots.emplace_back(std::move(slot));
    }

    return slots;
}

static const char *InstrumentTypeNames[] { "synth", "drums", "clap" };

static Json InstrumentToJson(const InstrumentSlot &slot)
{
    Json j { Json::Object() };
    j.set("type", InstrumentTypeNames[int(slot.type)]);
    j.set("name", slot.name);

    if (!slot.patch.empty())
        j.set("patch", slot.patch);

    if (slot.type == Instrument::Type::Clap)
    {
        j.set("clap", slot.clapId);
        j.set("path", slot.path);
    }

    // A missing plug-in keeps the state it came with
    const auto state { slot.instance ? slot.instance->saveState() : slot.state };

    if (!state.empty())
        j.set("state", Base64(state));

    return j;
}

static InstrumentSlot InstrumentFromJson(const Json &j)
{
    InstrumentSlot slot;

    if (!j.isObject())
        return slot;

    for (int t = 0; t < 3; t++)
        if (j["type"].string() == InstrumentTypeNames[t])
            slot.type = Instrument::Type(t);

    slot.name = j["name"].string();
    slot.patch = j["patch"].string();
    slot.clapId = j["clap"].string();
    slot.path = j["path"].string();
    slot.state = FromBase64(j["state"].string());
    return slot;
}

/* Automation: what a lane moves by its place (sends and plug-ins get new ids when read), its points
 * as [frame, value, curve] */
static const char *AutoKindNames[] { "volume", "pan", "mute", "send", "plugin" };
static const char *AutoModeNames[] { "off", "read", "touch", "latch", "write" };

static Json AutoTargetToJson(const Track &t, const AutoTarget &target)
{
    Json j { Json::Object() };
    j.set("kind", AutoKindNames[int(target.kind)]);

    if (target.kind == AutoTarget::Kind::Send)
    {
        for (size_t i = 0; i < t.sends.size(); i++)
            if (t.sends[i].id == target.id)
                j.set("index", int(i));
    }
    else if (target.kind == AutoTarget::Kind::Plugin)
    {
        int index { -1 }; // The instrument

        for (size_t i = 0; i < t.plugins.size(); i++)
            if (t.plugins[i].id == target.id)
                index = int(i);

        j.set("index", index);
        j.set("param", (long long)target.param);
    }

    return j;
}

static bool AutoTargetFromJson(const Track &t, const Json &j, AutoTarget &target)
{
    target = {};

    for (int k = 0; k < 5; k++)
        if (j["kind"].string() == AutoKindNames[k])
            target.kind = AutoTarget::Kind(k);

    const int index { int(j["index"].number(-1.0)) };

    if (target.kind == AutoTarget::Kind::Send)
    {
        if (index < 0 || size_t(index) >= t.sends.size())
            return false;

        target.id = t.sends[size_t(index)].id;
    }
    else if (target.kind == AutoTarget::Kind::Plugin)
    {
        if (index >= int(t.plugins.size()))
            return false;

        target.id = index < 0 ? 0 : t.plugins[size_t(index)].id;
        target.param = uint32_t(j["param"].number());
    }

    return true;
}

static void AutomationToJson(const Track &t, Json &jt)
{
    const bool any { std::any_of(t.automation.begin(), t.automation.end(), [](const AutoLane &l){ return !l.points.empty(); }) };

    if (!any && t.autoMode == AutoMode::Read && t.autoShown == AutoTarget {} && t.autoSubLanes.empty() && !t.autoDisplayOff)
        return;

    Json j { Json::Object() };
    j.set("mode", AutoModeNames[int(t.autoMode)]);
    j.set("shown", AutoTargetToJson(t, t.autoShown));

    if (t.autoDisplayOff)
        j.set("displayOff", true);

    if (!t.autoSubLanes.empty())
    {
        Json subs { Json::Array() };

        for (const AutoTarget &sub : t.autoSubLanes)
            subs.push(AutoTargetToJson(t, sub));

        j.set("subLanes", std::move(subs));
        j.set("subLanesOpen", t.autoSubLanesOpen);
    }

    Json lanes { Json::Array() };

    for (const AutoLane &l : t.automation)
    {
        if (l.points.empty())
            continue;

        Json jl { Json::Object() };
        jl.set("target", AutoTargetToJson(t, l.target));

        if (l.off)
            jl.set("off", true);

        Json points { Json::Array() };

        for (const AutoPoint &pt : l.points)
        {
            Json jp { Json::Array() };
            jp.push((long long)pt.frame);
            jp.push(double(std::round(pt.value * 1e6f) / 1e6f));

            if (pt.curve != 0.f)
                jp.push(double(pt.curve));

            points.push(std::move(jp));
        }

        jl.set("points", std::move(points));
        lanes.push(std::move(jl));
    }

    j.set("lanes", std::move(lanes));
    jt.set("automation", std::move(j));
}

static void AutomationFromJson(Track &t, const Json &jt)
{
    const Json &j { jt["automation"] };

    if (!j.isObject())
        return;

    for (int m = 0; m < 5; m++)
        if (j["mode"].string("read") == AutoModeNames[m])
            t.autoMode = AutoMode(m);

    AutoTarget target;

    if (AutoTargetFromJson(t, j["shown"], target))
        t.autoShown = target;

    for (const Json &js : j["subLanes"].items())
        if (AutoTargetFromJson(t, js, target))
            t.autoSubLanes.push_back(target);

    t.autoSubLanesOpen = j["subLanesOpen"].boolean() && !t.autoSubLanes.empty();
    t.autoDisplayOff = j["displayOff"].boolean();

    for (const Json &jl : j["lanes"].items())
    {
        if (!AutoTargetFromJson(t, jl["target"], target) || t.lane(target))
            continue;

        AutoLane l;
        l.target = target;
        l.off = jl["off"].boolean();

        for (const Json &jp : jl["points"].items())
        {
            const auto &v { jp.items() };

            if (v.size() < 2)
                continue;

            AutoPoint pt;
            pt.frame = std::max<int64_t>(0, int64_t(v[0].number()));
            pt.value = std::clamp(float(v[1].number()), 0.f, 1.f);
            pt.curve = v.size() > 2 ? std::clamp(float(v[2].number()), -1.f, 1.f) : 0.f;
            l.points.push_back(pt);
        }

        std::stable_sort(l.points.begin(), l.points.end(), [](const AutoPoint &a, const AutoPoint &b){ return a.frame < b.frame; });
        t.automation.emplace_back(std::move(l));
    }
}

/// Notes as [start, length, pitch, velocity] (ticks): short enough for thousands of them.
static Json NotesToJson(const std::vector<Note> &notes)
{
    Json list { Json::Array() };

    for (const Note &n : notes)
    {
        Json item { Json::Array() };
        item.push((long long)n.start);
        item.push((long long)n.length);
        item.push(int(n.pitch));
        item.push(int(n.velocity));
        list.push(std::move(item));
    }

    return list;
}

static std::vector<Note> NotesFromJson(const Json &list)
{
    std::vector<Note> notes;

    for (const Json &item : list.items())
    {
        const auto &v { item.items() };

        if (v.size() < 4)
            continue;

        Note n;
        n.start = std::max<int64_t>(0, int64_t(v[0].number()));
        n.length = std::max<int64_t>(1, int64_t(v[1].number(Ppq / 4)));
        n.pitch = uint8_t(std::clamp(int(v[2].number(60)), 0, 127));
        n.velocity = uint8_t(std::clamp(int(v[3].number(100)), 1, 127));
        notes.push_back(n);
    }

    std::stable_sort(notes.begin(), notes.end(), [](const Note &a, const Note &b){ return a.start < b.start; });
    return notes;
}

void Project::setTrackGain(uint64_t id, float db) noexcept
{
    Track *t { track(id) };
    db = std::clamp(db, MinGainDb, MaxGainDb);

    if (!t || t->gainDb == db)
        return;

    t->gainDb = db;
    t->params->gain.store(DbToGain(db));
    changed(MixerCh);

    if (controlMoved)
        controlMoved(id, { AutoTarget::Kind::Volume }, DbToFader(db));
}

void Project::setTrackPan(uint64_t id, float pan) noexcept
{
    Track *t { track(id) };
    pan = std::clamp(pan, -1.f, 1.f);

    if (!t || t->pan == pan)
        return;

    t->pan = pan;
    t->params->pan.store(pan);
    changed(MixerCh);

    if (controlMoved)
        controlMoved(id, { AutoTarget::Kind::Pan }, (pan + 1.f) * 0.5f);
}

void Project::setTrackMute(uint64_t id, bool mute) noexcept
{
    Track *t { track(id) };

    if (!t || t->mute == mute)
        return;

    t->mute = mute;
    t->params->mute.store(mute);
    changed(MixerCh);

    if (controlMoved)
        controlMoved(id, { AutoTarget::Kind::Mute }, mute ? 1.f : 0.f);
}

void Project::setTrackRecordEnabled(uint64_t id, bool enabled) noexcept
{
    Track *t { track(id) };

    if (!t || t->recordEnabled == enabled || (enabled && !t->canRecord()))
        return;

    t->recordEnabled = enabled;
    changed(Routing);
}

void Project::setTrackInputMonitoring(uint64_t id, bool monitoring) noexcept
{
    Track *t { track(id) };

    if (!t || t->inputMonitoring == monitoring || (monitoring && !t->canRecord()))
        return;

    t->inputMonitoring = monitoring;
    changed(Routing);
}

std::vector<uint64_t> Project::recordEnabledTracks() const
{
    std::vector<uint64_t> ids;

    for (const Track &t : m_state.tracks)
        if (t.recordEnabled && t.canRecord())
            ids.push_back(t.id);

    return ids;
}

void Project::addRecordings(const std::vector<Recording> &recordings)
{
    if (recordings.empty())
        return;

    pushUndo();
    m_undoHeld++;
    std::vector<uint64_t> ids;

    for (const Recording &r : recordings)
        if (const uint64_t id { r.midi ? addMidiRegion(r.trackId, r.position, r.length, r.notes) : addRegion(r.trackId, r.source, r.position) })
            ids.push_back(id);

    m_undoHeld--;

    // All of them selected (addRegion() leaves only its own)
    for (const uint64_t id : ids)
        if (Region *region { findRegion(id) })
            region->selected = true;

    changed(Regions | Selection);
}

fs::path Project::FileInFolder(const fs::path &chosen)
{
    fs::path name { chosen.filename() };

    if (name.extension() != Extension)
        name += Extension;

    const std::string stem { name.stem().string() };

    // Already in a folder of its name (saved again where it was)
    if (chosen.parent_path().filename() == stem)
        return chosen.parent_path() / name;

    return chosen.parent_path() / stem / name;
}

fs::path Project::ResolveProjectPath(const fs::path &path)
{
    std::error_code ec;

    if (!fs::is_directory(path, ec))
        return path;

    const fs::path named { path / (path.filename().string() + Extension) };

    if (fs::exists(named, ec))
        return named;

    fs::path found;

    for (const auto &entry : fs::directory_iterator(path, ec))
        if (entry.path().extension() == Extension)
        {
            if (!found.empty())
                return {}; // More than one: which?

            found = entry.path();
        }

    return found;
}

fs::path Project::UnsavedRecordingsDir()
{
    const char *data { getenv("XDG_DATA_HOME") };
    const char *home { getenv("HOME") };
    const fs::path base { data && *data ? fs::path(data) : fs::path(home ? home : "/tmp") / ".local/share" };
    return base / "levels-pro" / "Recordings";
}

void Project::setTrackSolo(uint64_t id, bool solo) noexcept
{
    Track *t { track(id) };

    if (!t || t->solo == solo)
        return;

    t->solo = solo;
    t->params->solo.store(solo);
    changed(MixerCh);
}

void Project::setMasterGain(float db) noexcept
{
    db = std::clamp(db, MinGainDb, MaxGainDb);

    if (m_state.masterGainDb == db)
        return;

    m_state.masterGainDb = db;
    masterParams->gain.store(DbToGain(db));
    changed(MixerCh);
}

/* ------------------------------------------- Regions ------------------------------------------- */

void Project::sortRegions(Track &track) noexcept
{
    std::stable_sort(track.regions.begin(), track.regions.end(), [](const Region &a, const Region &b){ return a.position < b.position; });
}

Region *Project::findRegion(uint64_t regionId, Track **outTrack) noexcept
{
    for (auto &t : m_state.tracks)
        if (Region *r { t.region(regionId) })
        {
            if (outTrack)
                *outTrack = &t;

            return r;
        }

    return nullptr;
}

void Project::cutUnder(Track &track, const std::vector<uint64_t> &ids)
{
    const auto isTop = [&ids](uint64_t id){ return std::find(ids.begin(), ids.end(), id) != ids.end(); };

    // The regions on top, as ranges (copied: the vector is rebuilt below)
    std::vector<std::pair<int64_t, int64_t>> tops;

    for (const auto &r : track.regions)
        if (isTop(r.id))
            tops.emplace_back(r.position, r.end());

    for (const auto &[s, e] : tops)
    {
        std::vector<Region> out;
        out.reserve(track.regions.size() + 1);

        for (auto &r : track.regions)
        {
            if (isTop(r.id) || r.end() <= s || r.position >= e)
            {
                out.emplace_back(std::move(r));
                continue;
            }

            // What's left of it before and after the region on top
            if (r.position < s)
            {
                Region left { r };
                left.length = s - r.position;
                out.emplace_back(std::move(left));
            }

            if (r.end() > e)
            {
                Region right { r };
                right.offset += e - r.position;
                right.length = r.end() - e;
                right.position = e;

                if (r.position < s)
                    right.id = newId(); // Cut in two

                out.emplace_back(std::move(right));
            }
        }

        track.regions = std::move(out);
    }

    sortRegions(track);
}

uint64_t Project::addRegion(uint64_t trackId, std::shared_ptr<const Source> source, int64_t position)
{
    Track *t { track(trackId) };

    if (!t || t->kind != Track::Kind::Audio || !source)
        return 0;

    pushUndo();
    t = track(trackId);

    // An empty track takes the format of the first file put on it (like Logic)
    if (t->regions.empty() && t->stereo != (source->channels == 2))
    {
        t->stereo = source->channels == 2;

        if (t->stereo && t->input.kind == Route::Device)
            t->input.index &= ~1;

        changed(Routing);
    }

    clearRegionSelection();
    Region r;
    r.id = newId();
    r.name = source->name;
    r.position = std::max<int64_t>(0, position);
    r.length = source->frames;
    r.selected = true;
    r.source = std::move(source);
    const uint64_t id { r.id };
    t->regions.emplace_back(std::move(r));
    cutUnder(*t, { id });
    changed(Regions | Selection);
    return id;
}

std::vector<Region*> Project::selectedRegions() noexcept
{
    std::vector<Region*> out;

    for (auto &t : m_state.tracks)
        for (auto &r : t.regions)
            if (r.selected)
                out.push_back(&r);

    return out;
}

bool Project::hasSelectedRegions() const noexcept
{
    for (const auto &t : m_state.tracks)
        for (const auto &r : t.regions)
            if (r.selected)
                return true;

    return false;
}

void Project::selectRegion(uint64_t regionId, bool add) noexcept
{
    for (auto &t : m_state.tracks)
        for (auto &r : t.regions)
        {
            if (r.id == regionId)
                r.selected = add ? !r.selected : true;
            else if (!add)
                r.selected = false;
        }

    changed(Selection);
}

void Project::clearRegionSelection() noexcept
{
    bool any { false };

    for (auto &t : m_state.tracks)
        for (auto &r : t.regions)
        {
            any |= r.selected;
            r.selected = false;
        }

    if (any)
        changed(Selection);
}

void Project::selectAllRegions() noexcept
{
    for (auto &t : m_state.tracks)
        for (auto &r : t.regions)
            r.selected = true;

    changed(Selection);
}

void Project::deleteSelectedRegions()
{
    if (!hasSelectedRegions())
        return;

    pushUndo();

    for (auto &t : m_state.tracks)
        std::erase_if(t.regions, [](const Region &r){ return r.selected; });

    changed(Regions | Selection);
}

bool Project::splitAt(int64_t frame)
{
    const bool selectedOnly { hasSelectedRegions() };
    bool undoPushed { false };

    for (auto &t : m_state.tracks)
    {
        if (!selectedOnly && t.id != m_selectedTrack)
            continue;

        for (size_t i = 0; i < t.regions.size(); i++)
        {
            Region &r { t.regions[i] };

            if ((selectedOnly && !r.selected) || frame <= r.position || frame >= r.end())
                continue;

            if (!undoPushed)
            {
                // The references stay valid: pushUndo() copies, it doesn't touch the tracks
                pushUndo();
                undoPushed = true;
            }

            Region right { r };
            right.id = newId();
            right.offset += frame - r.position;
            right.length = r.end() - frame;
            right.position = frame;
            right.loopSpan = r.loopSpan > 0 ? std::max<int64_t>(1, r.loopSpan - (frame - r.position)) : 0;
            r.loop = false; // The first piece ends where the second starts
            r.loopSpan = 0;
            r.length = frame - r.position;
            t.regions.insert(t.regions.begin() + long(i) + 1, std::move(right));
            i++;
        }
    }

    if (undoPushed)
        changed(Regions | Selection);

    return undoPushed;
}

void Project::repeatSelectedRegions()
{
    if (!hasSelectedRegions())
        return;

    pushUndo();

    // All of them move by the span of the selection, so they keep their layout
    int64_t first { INT64_MAX }, last { 0 };

    for (const Region *r : selectedRegions())
    {
        first = std::min(first, r->position);
        last = std::max(last, r->end());
    }

    for (auto &t : m_state.tracks)
    {
        std::vector<Region> copies;
        std::vector<uint64_t> ids;

        for (auto &r : t.regions)
            if (r.selected)
            {
                Region c { r };
                c.id = newId();
                c.position += last - first;
                ids.push_back(c.id);
                copies.emplace_back(std::move(c));
                r.selected = false;
            }

        if (copies.empty())
            continue;

        t.regions.insert(t.regions.end(), copies.begin(), copies.end());
        cutUnder(t, ids);
    }

    changed(Regions | Selection);
}

void Project::copySelectedRegions()
{
    m_clipboard.clear();

    for (const Region *r : selectedRegions())
        m_clipboard.push_back(*r);

    std::sort(m_clipboard.begin(), m_clipboard.end(), [](const Region &a, const Region &b){ return a.position < b.position; });
}

void Project::cutSelectedRegions()
{
    copySelectedRegions();
    deleteSelectedRegions();
}

void Project::pasteAt(int64_t frame)
{
    Track *t { selectedAudioTrack() };

    if (!t || m_clipboard.empty())
        return;

    // Audio regions go on audio tracks, MIDI ones on instrument tracks
    if (std::none_of(m_clipboard.begin(), m_clipboard.end(), [t](const Region &r){ return t->takes(r); }))
        return;

    pushUndo();
    t = selectedAudioTrack();
    clearRegionSelection();
    const int64_t shift { frame - m_clipboard.front().position };
    std::vector<uint64_t> ids;

    for (const Region &src : m_clipboard)
    {
        if (!t->takes(src))
            continue;

        Region r { src };
        r.id = newId();
        r.position = std::max<int64_t>(0, r.position + shift);
        r.selected = true;
        ids.push_back(r.id);
        t->regions.emplace_back(std::move(r));
    }

    cutUnder(*t, ids);
    changed(Regions | Selection | Notes);
}

void Project::commitRegionEdit(const std::vector<uint64_t> &ids)
{
    for (auto &t : m_state.tracks)
    {
        bool has { false };

        for (const auto &r : t.regions)
            if (std::find(ids.begin(), ids.end(), r.id) != ids.end())
                has = true;

        if (has)
            cutUnder(t, ids);
    }

    changed(Regions);
}

bool Project::moveRegionToTrack(uint64_t regionId, uint64_t trackId)
{
    Track *from {}, *to { track(trackId) };
    Region *r { findRegion(regionId, &from) };

    if (!r || !to || from == to || !to->takes(*r))
        return false;

    Region moved { std::move(*r) };
    std::erase_if(from->regions, [regionId](const Region &x){ return x.id == regionId; });
    to->regions.emplace_back(std::move(moved));
    return true;
}

/* -------------------------------------------- Cycle -------------------------------------------- */

bool Project::setCycleBySelection() noexcept
{
    int64_t start { INT64_MAX }, end { 0 };

    for (const auto &t : m_state.tracks)
        for (const auto &r : t.regions)
            if (r.selected)
            {
                start = std::min(start, r.position);
                end = std::max(end, r.end());
            }

    if (end <= start)
        return false;

    setCycle(true, start, end);
    return true;
}

void Project::setCycle(bool enabled, int64_t start, int64_t end) noexcept
{
    start = std::max<int64_t>(0, start);
    end = std::max(end, start);

    if (m_state.cycle == enabled && m_state.cycleStart == start && m_state.cycleEnd == end)
        return;

    m_state.cycle = enabled;
    m_state.cycleStart = start;
    m_state.cycleEnd = end;
    changed(Cycle);
}

/* --------------------------------------------- Undo -------------------------------------------- */

void Project::pushUndo()
{
    if (m_undoHeld)
        return;

    m_undo.push_back(m_state);
    m_redo.clear();

    if (m_undo.size() > MaxUndo)
        m_undo.erase(m_undo.begin());
}

void Project::restore(ProjectState &&state)
{
    // The mixer isn't part of the history (like Logic): the faders stay where they are
    for (auto *list : { &state.tracks, &state.auxes })
        for (auto &t : *list)
            if (const Track *now { track(t.id) })
            {
                t.gainDb = now->gainDb;
                t.pan = now->pan;
                t.mute = now->mute;
                t.solo = now->solo;
                t.recordEnabled = now->recordEnabled;
                t.inputMonitoring = now->inputMonitoring;

                // How its automation plays and is shown isn't either (its points are)
                t.autoMode = now->autoMode;
                t.autoShown = now->autoShown;
                t.autoSubLanes = now->autoSubLanes;
                t.autoSubLanesOpen = now->autoSubLanesOpen;

                for (auto &send : t.sends)
                    for (const auto &nowSend : now->sends)
                        if (nowSend.id == send.id)
                            send.levelDb = nowSend.levelDb;
            }

    state.masterGainDb = m_state.masterGainDb;
    state.cycle = m_state.cycle;
    state.cycleStart = m_state.cycleStart;
    state.cycleEnd = m_state.cycleEnd;
    state.autoView = m_state.autoView;
    m_state = std::move(state);

    if (!track(m_selectedTrack))
        m_selectedTrack = m_state.tracks.empty() ? 0 : m_state.tracks.front().id;

    syncParams();
    changed(Everything);
}

void Project::undo()
{
    if (m_undo.empty())
        return;

    m_redo.push_back(m_state);
    ProjectState s { std::move(m_undo.back()) };
    m_undo.pop_back();
    restore(std::move(s));
}

void Project::redo()
{
    if (m_redo.empty())
        return;

    m_undo.push_back(m_state);
    ProjectState s { std::move(m_redo.back()) };
    m_redo.pop_back();
    restore(std::move(s));
}

/* --------------------------------------------- File -------------------------------------------- */

std::string Project::name() const
{
    return m_path.empty() ? "Untitled" : m_path.stem().string();
}

void Project::changed(uint32_t changes) noexcept
{
    if ((changes & ~uint32_t(Selection | Meta)) && !m_dirty)
    {
        m_dirty = true;
        changes |= Meta;
    }

    onChanged.notify(changes);
}

bool Project::save(const fs::path &path, std::string &error)
{
    const fs::path dir { path.parent_path() };

    // Everything the project uses lives in its folder (like Logic's, with "Copy external audio
    // files to project folder"): audio from elsewhere is copied into Audio Files, recordings of a
    // project that wasn't saved yet are moved there
    {
        std::error_code ec;
        const fs::path folder { dir / AudioFolder };
        fs::create_directories(folder, ec);
        fs::create_directories(dir / BouncesFolder, ec);

        if (!fs::is_directory(folder))
        {
            error = "Can't create the folder “" + folder.string() + "”";
            return false;
        }

        const std::string unsaved { UnsavedRecordingsDir().lexically_normal().string() + "/" };
        const std::string inside { fs::weakly_canonical(dir, ec).string() + "/" };

        for (const auto &t : m_state.tracks)
            for (const auto &r : t.regions)
            {
                if (!r.source || r.source->path.empty())
                    continue;

                const fs::path from { r.source->path };

                if (fs::weakly_canonical(from, ec).string().rfind(inside, 0) == 0)
                    continue; // Already in the folder (in an earlier region, or saved before)

                fs::path dest { folder / from.filename() };

                for (int n = 2; fs::exists(dest, ec); n++)
                    dest = folder / (from.stem().string() + "-" + std::to_string(n) + from.extension().string());

                if (from.lexically_normal().string().rfind(unsaved, 0) == 0)
                {
                    ec.clear();
                    fs::rename(from, dest, ec);

                    if (ec) // Another file system: copied below, then removed
                    {
                        ec.clear();

                        if (fs::copy_file(from, dest, ec))
                            fs::remove(from, ec);
                    }
                }
                else
                {
                    ec.clear();
                    fs::copy_file(from, dest, ec);
                }

                if (ec)
                {
                    error = "Can't copy “" + from.filename().string() + "” into the project's Audio Files folder: " + ec.message();
                    return false;
                }

                // Only the main thread reads a source's path (the audio thread, its samples)
                const_cast<Source&>(*r.source).path = dest;
            }
    }

    Json root { Json::Object() };
    root.set("format", "levels-pro-project");
    root.set("version", 1);
    root.set("sampleRate", m_state.sampleRate);
    root.set("tempo", m_state.tempo);
    root.set("signature", std::to_string(m_state.sigNum) + "/" + std::to_string(m_state.sigDen));
    root.set("masterGainDb", double(m_state.masterGainDb));

    Json cycle { Json::Object() };
    cycle.set("enabled", m_state.cycle);
    cycle.set("start", (long long)m_state.cycleStart);
    cycle.set("end", (long long)m_state.cycleEnd);
    root.set("cycle", std::move(cycle));

    if (m_state.autoView)
        root.set("automationShown", true);

    // Each audio file once. Those in the project's folder (or below it) by their relative path, so
    // the folder can be moved
    std::map<const Source*, int> sourceIds;
    Json sources { Json::Array() };

    for (const auto &t : m_state.tracks)
        for (const auto &r : t.regions)
            if (r.source && !sourceIds.contains(r.source.get()))
            {
                const int id { int(sourceIds.size()) + 1 };
                sourceIds[r.source.get()] = id;
                std::error_code ec;
                fs::path rel { fs::relative(r.source->path, dir, ec) };
                const bool inside { !ec && !rel.empty() && *rel.begin() != ".." };
                Json s { Json::Object() };
                s.set("id", id);
                s.set("file", inside ? rel.generic_string() : r.source->path.string());
                sources.push(std::move(s));
            }

    root.set("sources", std::move(sources));
    Json tracks { Json::Array() };

    for (const auto &t : m_state.tracks)
    {
        Json jt { Json::Object() };
        jt.set("name", t.name);

        if (t.instrumentTrack())
        {
            jt.set("kind", "instrument");
            jt.set("instrument", InstrumentToJson(t.instrument));
        }

        jt.set("color", t.color);
        jt.set("gainDb", double(t.gainDb));
        jt.set("pan", double(t.pan));
        jt.set("mute", t.mute);
        jt.set("solo", t.solo);

        if (t.recordEnabled)
            jt.set("recordEnabled", true);

        if (t.inputMonitoring)
            jt.set("inputMonitoring", true);
        jt.set("height", double(t.height));
        jt.set("channels", t.stereo ? "stereo" : "mono");
        jt.set("input", RouteToJson(t.input));
        jt.set("output", RouteToJson(t.output));
        Json regions { Json::Array() };

        for (const auto &r : t.regions)
        {
            Json jr { Json::Object() };
            jr.set("name", r.name);

            if (r.midi)
            {
                jr.set("midi", true);
                jr.set("notes", NotesToJson(r.notes));
            }
            else
                jr.set("source", sourceIds[r.source.get()]);

            jr.set("position", (long long)r.position);
            jr.set("offset", (long long)r.offset);
            jr.set("length", (long long)r.length);
            jr.set("gainDb", double(r.gainDb));

            if (r.loop)
            {
                jr.set("loop", true);

                if (r.loopSpan > 0)
                    jr.set("loopSpan", (long long)r.loopSpan);
            }
            regions.push(std::move(jr));
        }

        jt.set("regions", std::move(regions));
        if (!t.plugins.empty())
            jt.set("plugins", PluginsToJson(t.plugins));

        if (!t.sends.empty())
            jt.set("sends", SendsToJson(t.sends));

        AutomationToJson(t, jt);
        tracks.push(std::move(jt));
    }

    root.set("tracks", std::move(tracks));
    Json auxes { Json::Array() };

    for (const auto &a : m_state.auxes)
    {
        Json ja { Json::Object() };
        ja.set("name", a.name);
        ja.set("color", a.color);
        ja.set("gainDb", double(a.gainDb));
        ja.set("pan", double(a.pan));
        ja.set("mute", a.mute);
        ja.set("solo", a.solo);
        ja.set("channels", a.stereo ? "stereo" : "mono");
        ja.set("input", RouteToJson(a.input));
        ja.set("output", RouteToJson(a.output));

        if (!a.plugins.empty())
            ja.set("plugins", PluginsToJson(a.plugins));

        if (!a.sends.empty())
            ja.set("sends", SendsToJson(a.sends));

        AutomationToJson(a, ja);
        auxes.push(std::move(ja));
    }

    if (!m_state.auxes.empty())
        root.set("auxes", std::move(auxes));

    if (!m_state.masterPlugins.empty())
        root.set("masterPlugins", PluginsToJson(m_state.masterPlugins));

    // Written aside and renamed over: a failed save never damages the previous file
    const fs::path tmp { path.string() + ".tmp" };

    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << root.dump();
        out.flush();

        if (!out)
        {
            error = std::string("Can't write ") + tmp.string() + ": " + strerror(errno);
            return false;
        }
    }

    std::error_code ec;
    fs::rename(tmp, path, ec);

    if (ec)
    {
        error = "Can't write " + path.string() + ": " + ec.message();
        fs::remove(tmp, ec);
        return false;
    }

    m_path = path;
    m_dirty = false;
    onChanged.notify(Meta);
    return true;
}

bool Project::ReadFile(const fs::path &path, ProjectState &out, std::string &error, std::vector<std::string> &warnings)
{
    std::ifstream in(path, std::ios::binary);

    if (!in)
    {
        error = "Can't open " + path.string();
        return false;
    }

    std::stringstream text;
    text << in.rdbuf();
    const Json root { Json::Parse(text.str(), error) };

    if (!root.isObject() || root["format"].string() != "levels-pro-project")
    {
        error = error.empty() ? "Not a Levels Pro project" : "Not a Levels Pro project (" + error + ")";
        return false;
    }

    if (root["version"].number(1) > 1)
    {
        error = "Made with a newer version of Levels Pro";
        return false;
    }

    out = {};
    out.sampleRate = std::clamp(int(root["sampleRate"].number(48000)), 8000, 384000);
    out.tempo = std::clamp(root["tempo"].number(120), 20.0, 400.0);
    out.masterGainDb = std::clamp(float(root["masterGainDb"].number(0)), MinGainDb, MaxGainDb);
    int num { 4 }, den { 4 };

    if (sscanf(root["signature"].string("4/4").c_str(), "%d/%d", &num, &den) == 2 && num >= 1 && num <= 16 && (den == 2 || den == 4 || den == 8 || den == 16))
    {
        out.sigNum = num;
        out.sigDen = den;
    }

    out.cycle = root["cycle"]["enabled"].boolean();
    out.cycleStart = std::max<int64_t>(0, int64_t(root["cycle"]["start"].number()));
    out.cycleEnd = std::max(out.cycleStart, int64_t(root["cycle"]["end"].number()));
    out.autoView = root["automationShown"].boolean();

    std::map<int, std::shared_ptr<const Source>> sources;

    for (const Json &s : root["sources"].items())
    {
        fs::path file { s["file"].string() };

        if (file.empty())
            continue;

        if (file.is_relative())
            file = path.parent_path() / file;

        std::string loadError;

        if (auto source { Source::Load(file, out.sampleRate, loadError) })
            sources[int(s["id"].number())] = std::move(source);
        else
            warnings.push_back(file.filename().string() + ": " + loadError);
    }

    uint64_t id { 1 };

    for (const Json &jt : root["tracks"].items())
    {
        Track t;
        t.id = id++;
        t.name = jt["name"].string("Audio");

        if (jt["kind"].string() == "instrument")
        {
            t.kind = Track::Kind::Instrument;
            t.instrument = InstrumentFromJson(jt["instrument"]); // Loaded by reset(), on the main thread
        }
        t.color = std::clamp(int(jt["color"].number()), 0, ColorCount - 1);
        t.gainDb = std::clamp(float(jt["gainDb"].number()), MinGainDb, MaxGainDb);
        t.pan = std::clamp(float(jt["pan"].number()), -1.f, 1.f);
        t.mute = jt["mute"].boolean();
        t.height = std::clamp(float(jt["height"].number(DefaultTrackHeight)), MinTrackHeight, MaxTrackHeight);
        t.solo = jt["solo"].boolean();
        t.recordEnabled = jt["recordEnabled"].boolean();
        t.inputMonitoring = jt["inputMonitoring"].boolean();

        for (const Json &jr : jt["regions"].items())
        {
            if (jr["midi"].boolean())
            {
                if (!t.instrumentTrack())
                    continue;

                Region r;
                r.id = id++;
                r.midi = true;
                r.name = jr["name"].string(t.name);
                r.position = std::max<int64_t>(0, int64_t(jr["position"].number()));
                r.offset = std::max<int64_t>(0, int64_t(jr["offset"].number()));
                r.length = std::max<int64_t>(1, int64_t(jr["length"].number(1)));
                r.loop = jr["loop"].boolean();
                r.loopSpan = std::max<int64_t>(0, int64_t(jr["loopSpan"].number()));
                r.notes = NotesFromJson(jr["notes"]);
                t.regions.emplace_back(std::move(r));
                continue;
            }

            if (t.instrumentTrack())
                continue;

            const auto it { sources.find(int(jr["source"].number())) };

            if (it == sources.end())
                continue;

            // Whatever the file says, a region never reads outside its source
            Region r;
            r.id = id++;
            r.source = it->second;
            r.name = jr["name"].string(r.source->name);
            r.position = std::max<int64_t>(0, int64_t(jr["position"].number()));
            r.offset = std::clamp<int64_t>(int64_t(jr["offset"].number()), 0, r.source->frames - 1);
            r.length = std::clamp<int64_t>(int64_t(jr["length"].number()), 1, r.source->frames - r.offset);
            r.gainDb = std::clamp(float(jr["gainDb"].number()), MinGainDb, 24.f);
            r.loop = jr["loop"].boolean();
            r.loopSpan = std::max<int64_t>(0, int64_t(jr["loopSpan"].number()));
            t.regions.emplace_back(std::move(r));
        }

        std::stable_sort(t.regions.begin(), t.regions.end(), [](const Region &a, const Region &b){ return a.position < b.position; });
        t.plugins = PluginsFromJson(jt["plugins"]); // Loaded by reset(), on the main thread

        for (auto &slot : t.plugins)
            slot.id = id++;

        // Projects from before formats: stereo if any region is (as they played)
        if (t.instrumentTrack())
            t.stereo = true;
        else if (const std::string channels { jt["channels"].string() }; !channels.empty())
            t.stereo = channels == "stereo";
        else
            t.stereo = std::any_of(t.regions.begin(), t.regions.end(), [](const Region &r){ return r.source->channels == 2; });

        t.input = RouteFromJson(jt["input"], { Route::Device, 0 });
        t.output = RouteFromJson(jt["output"], { Route::Master, 0 });

        if (t.input.kind == Route::Master)
            t.input = { Route::None, 0 };

        t.sends = SendsFromJson(jt["sends"], id);
        AutomationFromJson(t, jt);
        out.tracks.emplace_back(std::move(t));
    }

    for (const Json &ja : root["auxes"].items())
    {
        Track a;
        a.id = id++;
        a.kind = Track::Kind::Aux;
        a.name = ja["name"].string("Aux");
        a.color = std::clamp(int(ja["color"].number()), 0, ColorCount - 1);
        a.gainDb = std::clamp(float(ja["gainDb"].number()), MinGainDb, MaxGainDb);
        a.pan = std::clamp(float(ja["pan"].number()), -1.f, 1.f);
        a.mute = ja["mute"].boolean();
        a.solo = ja["solo"].boolean();
        a.stereo = ja["channels"].string("stereo") == "stereo";
        a.input = RouteFromJson(ja["input"], { Route::None, 0 });
        a.output = RouteFromJson(ja["output"], { Route::Master, 0 });

        if (a.input.kind == Route::Master)
            a.input = { Route::None, 0 };

        a.plugins = PluginsFromJson(ja["plugins"]);

        for (auto &slot : a.plugins)
            slot.id = id++;

        a.sends = SendsFromJson(ja["sends"], id);
        AutomationFromJson(a, ja);
        out.auxes.emplace_back(std::move(a));
    }

    out.masterPlugins = PluginsFromJson(root["masterPlugins"]);
    return true;
}

void Project::reset(ProjectState state, const fs::path &path)
{
    m_state = std::move(state);
    m_path = path;
    m_undo.clear();
    m_redo.clear();
    m_clipboard.clear();
    m_dirty = false;
    m_nextId = 1;

    for (const auto &t : m_state.tracks)
    {
        m_nextId = std::max(m_nextId, t.id + 1);

        for (const auto &r : t.regions)
            m_nextId = std::max(m_nextId, r.id + 1);
    }

    m_selectedTrack = m_state.tracks.empty() ? 0 : m_state.tracks.front().id;
    // Plug-ins read from a file are loaded here: it's the main thread
    m_pluginErrors.clear();

    for (auto *list : { &m_state.tracks, &m_state.auxes })
        for (auto &t : *list)
        {
            m_nextId = std::max(m_nextId, t.id + 1);

            for (const auto &slot : t.plugins)
                m_nextId = std::max(m_nextId, slot.id + 1);

            for (const auto &send : t.sends)
                m_nextId = std::max(m_nextId, send.id + 1);
        }

    for (const auto &slot : m_state.masterPlugins)
        m_nextId = std::max(m_nextId, slot.id + 1);

    for (auto *list : { &m_state.tracks, &m_state.auxes })
        for (auto &t : *list)
            loadPlugins(t.plugins);

    for (auto &t : m_state.tracks)
        loadInstrument(t);

    loadPlugins(m_state.masterPlugins);
    syncParams();
    onChanged.notify(Everything);
}

/* -------------------------------------------- Engine ------------------------------------------- */

namespace
{

int64_t Latency(const std::vector<std::shared_ptr<PluginInstance>> &plugins) noexcept
{
    int64_t sum { 0 };

    for (const auto &p : plugins)
        sum += p->latency();

    return sum;
}

/**
 * Plug-in delay compensation: everything reaches the speakers when it should, however many
 * plug-ins it went through. Each place a channel's audio can go (Stereo Out, a bus, an output of
 * the interface) has to get it some frames early ("in"): Stereo Out as many as its inserts delay
 * it, an aux as many as its inserts and then where it goes. A channel's audio must come out early
 * by the most its destinations need; the quicker ones get it delayed. Tracks play their regions
 * early by that plus their own inserts' latency.
 */
void Compensate(MixSnapshot &snap)
{
    const int64_t master { Latency(snap.masterPlugins) };
    int64_t auxIn[BusCount];
    std::fill(std::begin(auxIn), std::end(auxIn), -1); // Per bus: what its aux needs (-1: no aux plays it)

    // Where a route goes and how early it wants the audio (-1: nowhere)
    const auto in { [&](Route::Kind kind, int index) -> int64_t {
        switch (kind)
        {
        case Route::Master: return master;
        case Route::Device: return 0;
        case Route::Bus: return index >= 0 && index < BusCount ? auxIn[index] : -1;
        default: return -1;
        }
    } };

    const auto out { [&](const MixTrack &t) {
        int64_t most { std::max<int64_t>(0, in(t.output.kind, t.output.index)) };

        for (const MixSend &send : t.sends)
            most = std::max(most, in(Route::Bus, send.bus));

        return most;
    } };

    const auto own { [](const MixTrack &t) {
        return Latency(t.plugins) + (t.instrument ? int64_t(t.instrument->latency()) : 0);
    } };

    // The auxes, from the last (they feed only later ones, unless buses loop: a few rounds settle it)
    for (size_t round = 0; round <= snap.auxes.size(); round++)
    {
        bool changed { false };

        for (auto it = snap.auxes.rbegin(); it != snap.auxes.rend(); ++it)
        {
            if (it->inputBus < 0 || it->inputBus >= BusCount)
                continue;

            const int64_t need { std::min<int64_t>(own(*it) + out(*it), int64_t(snap.sampleRate) * 10) };

            if (need > auxIn[it->inputBus])
            {
                auxIn[it->inputBus] = need;
                changed = true;
            }
        }

        if (!changed)
            break;
    }

    snap.latency = master;

    for (auto *list : { &snap.tracks, &snap.auxes })
        for (MixTrack &t : *list)
        {
            const int64_t early { out(t) };
            int maxDelay { 0 };
            t.early = early;

            const auto delayFor { [&](int64_t need) {
                const int d { need < 0 ? 0 : int(early - need) };
                maxDelay = std::max(maxDelay, d);
                return d;
            } };

            t.outputDelay = delayFor(in(t.output.kind, t.output.index));

            for (MixSend &send : t.sends)
                send.delay = delayFor(in(Route::Bus, send.bus));

            if (t.inputBus < 0)
            {
                t.lead = own(t) + early;
                snap.latency = std::max(snap.latency, t.lead);
            }

            if (maxDelay > 0)
            {
                // The one it had, unless it's too short
                auto &cache { t.params->delayCache };

                if (!cache || cache->maxDelay() < maxDelay)
                    cache = std::make_shared<DelayLine>(maxDelay);

                t.delay = cache;
            }
        }
}

}

std::unique_ptr<MixSnapshot> Project::makeSnapshot() const
{
    auto snap { std::make_unique<MixSnapshot>() };
    snap->sampleRate = m_state.sampleRate;
    snap->framesPerBeat = framesPerBeat();
    snap->beatsPerBar = m_state.sigNum;
    snap->master = masterParams;
    snap->tracks.reserve(m_state.tracks.size());

    const auto channel { [this, &snap](const Track &t) {
        MixTrack mt;
        mt.id = t.id;
        mt.params = t.params;
        mt.stereo = t.stereo;
        mt.output = t.output;

        if (t.output.kind == Route::Bus)
            snap->buses |= 1u << t.output.index;

        for (const Send &s : t.sends)
        {
            mt.sends.push_back({ s.bus, s.mode, s.params });
            snap->buses |= 1u << s.bus;
        }

        for (const auto &slot : t.plugins)
            if (slot.instance)
                mt.plugins.emplace_back(slot.instance);

        snap->hasPlugins |= !mt.plugins.empty();

        // Its automation, unless it's off
        if (t.autoMode != AutoMode::Off)
            for (const AutoLane &l : t.automation)
            {
                if (l.points.empty() || l.off)
                    continue;

                MixAuto a;
                a.kind = l.target.kind;
                a.points = l.points;
                a.live = l.live;
                a.stepped = autoStepped(t, l.target);

                if (a.kind == AutoTarget::Kind::Send)
                {
                    for (size_t i = 0; i < t.sends.size(); i++)
                        if (t.sends[i].id == l.target.id)
                            a.index = int(i);

                    if (a.index < 0)
                        continue;
                }
                else if (a.kind == AutoTarget::Kind::Plugin)
                {
                    int param;
                    const ParamSource *source { autoSource(t, l.target, &param) };

                    if (!source || param < 0)
                        continue;

                    // Its place among the inserts that are there (-1: the instrument)
                    if (l.target.id != 0)
                    {
                        int k { 0 };

                        for (const auto &slot : t.plugins)
                        {
                            if (slot.id == l.target.id)
                                a.index = k;

                            k += slot.instance ? 1 : 0;
                        }

                        if (a.index < 0)
                            continue;
                    }

                    const PluginParam &p { source->params()[size_t(param)] };
                    a.param = size_t(param);
                    a.paramId = p.id;
                    a.cookie = p.cookie;
                    a.min = p.min;
                    a.max = p.max;
                }

                mt.automation.emplace_back(std::move(a));
                snap->automated = true;
            }

        return mt;
    } };

    const double fpt { framesPerTick() };

    for (const auto &t : m_state.tracks)
    {
        MixTrack mt { channel(t) };

        if (t.instrumentTrack())
        {
            // Its instrument plays the notes of its MIDI regions, converted to frames at the tempo
            mt.instrument = t.instrument.instance;
            mt.stereo = true;
            snap->hasPlugins |= mt.instrument != nullptr;

            for (const auto &r : t.regions)
            {
                if (!r.midi || r.length <= 0)
                    continue;

                MixMidiRegion mr;
                mr.position = r.position;
                mr.offset = r.offset;
                mr.length = r.length;
                mr.end = std::max(r.end(), soundingEnd(t, r));
                mr.notes.reserve(r.notes.size());

                for (const Note &n : r.notes)
                {
                    MixNote mn;
                    mn.start = int64_t(std::llround(double(n.start) * fpt));
                    mn.end = std::max(mn.start + 1, int64_t(std::llround(double(n.end()) * fpt)));
                    mn.pitch = n.pitch;
                    mn.velocity = n.velocity;
                    mr.longest = std::max(mr.longest, mn.end - mn.start);
                    mr.notes.push_back(mn);
                }

                std::sort(mr.notes.begin(), mr.notes.end(), [](const MixNote &a, const MixNote &b){ return a.start < b.start; });
                mt.midi.emplace_back(std::move(mr));
            }

            std::sort(mt.midi.begin(), mt.midi.end(), [](const MixMidiRegion &a, const MixMidiRegion &b){ return a.position < b.position; });
            snap->tracks.emplace_back(std::move(mt));
            continue;
        }

        // Its input (monitoring and recording are set by the session, which knows the settings)
        if (t.recordsAudio())
            mt.input = t.input.index;

        mt.regions.reserve(t.regions.size());

        for (const auto &r : t.regions)
        {
            if (r.length <= 0 || !r.source)
                continue;

            MixRegion mr;
            mr.source = r.source;
            mr.position = r.position;
            mr.offset = r.offset;
            mr.length = std::min(r.length, r.source->frames - r.offset);

            if (mr.length <= 0)
                continue;

            mr.end = std::max(mr.position + mr.length, soundingEnd(t, r));
            mr.gain = DbToGain(r.gainDb);
            mr.fadeIn = mr.fadeOut = std::min<int64_t>(64, mr.length / 2);
            mt.regions.emplace_back(std::move(mr));
        }

        std::sort(mt.regions.begin(), mt.regions.end(), [](const MixRegion &a, const MixRegion &b){ return a.position < b.position; });
        snap->tracks.emplace_back(std::move(mt));
    }

    // The auxes, each after those feeding it. Buses that loop can't be ordered: those auxes go
    // last as they are (what reaches a bus already mixed in a block is just lost, never fed back)
    const auto &auxes { m_state.auxes };
    const auto feeds { [](const Track &from, const Track &to) {
        if (to.input.kind != Route::Bus)
            return false;

        if (from.output.kind == Route::Bus && from.output.index == to.input.index)
            return true;

        return std::any_of(from.sends.begin(), from.sends.end(), [&to](const Send &s){ return s.bus == to.input.index; });
    } };

    std::vector<size_t> order;
    std::vector<bool> placed(auxes.size(), false);

    while (order.size() < auxes.size())
    {
        bool progress { false };

        for (size_t b = 0; b < auxes.size(); b++)
        {
            if (placed[b])
                continue;

            bool ready { true };

            for (size_t a = 0; a < auxes.size() && ready; a++)
                ready = placed[a] || a == b || !feeds(auxes[a], auxes[b]);

            if (ready)
            {
                placed[b] = true;
                order.push_back(b);
                progress = true;
            }
        }

        if (!progress)
            for (size_t b = 0; b < auxes.size(); b++)
                if (!placed[b])
                {
                    placed[b] = true;
                    order.push_back(b);
                }
    }

    snap->auxes.reserve(auxes.size());

    for (size_t i : order)
    {
        MixTrack mt { channel(auxes[i]) };

        if (auxes[i].input.kind == Route::Bus)
        {
            mt.inputBus = auxes[i].input.index;
            snap->buses |= 1u << mt.inputBus;
        }

        snap->auxes.emplace_back(std::move(mt));
    }

    // Solo chains: the auxes each channel reaches through buses, and those reaching each aux
    std::vector<MixTrack*> all;

    for (auto &t : snap->tracks)
        all.push_back(&t);

    for (auto &a : snap->auxes)
        all.push_back(&a);

    for (MixTrack *from : all)
    {
        std::vector<const MixTrack*> stack { from };
        std::vector<const MixTrack*> seen;

        while (!stack.empty())
        {
            const MixTrack *t { stack.back() };
            stack.pop_back();

            // The buses it reaches: its output's and its sends'
            const auto reaches { [t](int bus) {
                if (t->output.kind == Route::Bus && t->output.index == bus)
                    return true;

                return std::any_of(t->sends.begin(), t->sends.end(), [bus](const MixSend &s){ return s.bus == bus; });
            } };

            for (MixTrack &aux : snap->auxes)
                if (aux.inputBus >= 0 && reaches(aux.inputBus) && &aux != from && std::find(seen.begin(), seen.end(), &aux) == seen.end())
                {
                    seen.push_back(&aux);
                    stack.push_back(&aux);
                    from->downstream.push_back(aux.params.get());
                    aux.upstream.push_back(from->params.get());
                }
        }
    }

    for (const auto &slot : m_state.masterPlugins)
        if (slot.instance)
            snap->masterPlugins.emplace_back(slot.instance);

    snap->hasPlugins |= !snap->masterPlugins.empty();
    Compensate(*snap);

    // How far ahead the automation is read: what the fader gets now was at the playhead plus the
    // channel's compensation; what a plug-in gets, plus the latency of what comes after it
    for (auto *list : { &snap->tracks, &snap->auxes })
        for (MixTrack &t : *list)
        {
            if (t.automation.empty())
                continue;

            const int64_t instrument { t.instrument ? int64_t(t.instrument->latency()) : 0 };
            int64_t inserts { 0 };

            for (const auto &p : t.plugins)
                inserts += p->latency();

            for (MixAuto &a : t.automation)
            {
                a.offset = t.early;

                if (a.kind != AutoTarget::Kind::Plugin)
                    continue;

                // From the input of the inserts: those after this one (and it) still delay it
                int64_t after { inserts };

                for (int k = 0; k < a.index && size_t(k) < t.plugins.size(); k++)
                    after -= t.plugins[size_t(k)]->latency();

                a.offset = t.early + (a.index < 0 ? instrument + inserts : after);
            }
        }

    return snap;
}

}
