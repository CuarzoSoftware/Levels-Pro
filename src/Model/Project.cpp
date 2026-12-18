#include <Model/Project.h>
#include <Model/Presets.h>
#include <Audio/MidiFile.h>
#include <Audio/AudioFile.h>
#include <Audio/Source.h>
#include <Core/Json.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <unordered_map>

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
    if (m_selectedTrack == id && m_moreTracks.empty())
        return;

    m_selectedTrack = id;
    m_moreTracks.clear();
    changed(Selection);
}

void Project::setTempo(double bpm) noexcept
{
    bpm = std::clamp(bpm, 20.0, 400.0);

    if (bpm == m_state.tempo)
        return;

    const TimeMap before { timeMap() };
    m_state.tempo = bpm;
    retime(before);
}

void Project::retime(const TimeMap &before) noexcept
{
    /* MIDI regions keep their place in bars and beats, like their notes (ticks): they move and
     * resize with the tempo. Through whole ticks, so those on the grid stay exactly on it however
     * many times the tempo changes (dragging it). Audio regions keep their time, unless they follow
     * it (Flex & Follow: stretched by Flex, they move and resize like MIDI). So does the cycle,
     * like Logic's (set in bars and beats). */
    const TimeMap &after { timeMap() };
    const auto convert = [&before, &after](int64_t frames){
        return int64_t(std::llround(after.frameAt(double(std::llround(before.tickAt(double(frames)))))));
    };

    bool moved { false };

    for (auto *list : { &m_state.tracks, &m_state.auxes })
        for (Track &t : *list)
            for (Region &r : t.regions)
            {
                // Audio with Flex & Follow too (stretched to the new tempo; its offset is in its file)
                if (!r.midi && r.follow == FlexFollow::Off)
                    continue;

                const int64_t start { convert(r.position) };

                // A MIDI region's content starts where its notes' ticks count from
                if (r.midi)
                    r.offset = start - convert(r.position - r.offset);

                if (r.loopSpan > 0)
                    r.loopSpan = std::max<int64_t>(1, convert(r.position + r.loopSpan) - start);

                r.length = std::max<int64_t>(1, convert(r.position + r.length) - start);
                r.position = start;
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

    changed(Tempo | (moved ? Regions | Automation : 0) | (cycle ? uint32_t(Cycle) : 0u));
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

    // The bar after the last region's end (its end, if it's on a bar)
    const int64_t bars { m_state.endBars > 0 ? m_state.endBars : MinEndBars };
    int64_t last { barAtFrame(end) };

    if (barFrame(last) < end)
        last++;

    return barFrame(std::max(last, bars));
}

int Project::projectEndBars() const noexcept
{
    return int(barAtFrame(loopLimit() + 1));
}

void Project::setProjectEnd(int bars)
{
    bars = std::clamp(bars, 0, 9999);

    if (bars == MinEndBars)
        bars = 0;

    if (bars == m_state.endBars)
        return;

    pushUndo();
    m_state.endBars = bars;
    changed(Tempo | Regions); // Looped regions may sound longer or shorter
}

std::string Project::KeyName(int root, bool minor, bool shortForm)
{
    static constexpr const char *Names[] { "C", "C♯", "D", "E♭", "E", "F", "F♯", "G", "A♭", "A", "B♭", "B" };
    const std::string name { Names[std::clamp(root, 0, 11)] };
    return name + (shortForm ? (minor ? "min" : "maj") : (minor ? " minor" : " major"));
}

void Project::setKey(int root, bool minor)
{
    root = std::clamp(root, 0, 11);

    if (root == m_state.keyRoot && minor == m_state.keyMinor)
        return;

    pushUndo();
    m_state.keyRoot = root;
    m_state.keyMinor = minor;
    changed(Tempo);
}

void Project::setSampleRate(int rate)
{
    rate = std::clamp(rate, 8000, 384000);
    const int before { m_state.sampleRate };

    if (rate == before)
        return;

    pushUndo();
    const double k { double(rate) / double(before) };
    const auto convert = [k](int64_t frames){ return int64_t(std::llround(double(frames) * k)); };

    // Each source once, however many regions play it
    std::unordered_map<const Source*, std::shared_ptr<const Source>> sources;

    const auto resampled = [&](const std::shared_ptr<const Source> &src) -> std::shared_ptr<const Source> {
        if (!src)
            return src;

        if (auto it { sources.find(src.get()) }; it != sources.end())
            return it->second;

        std::vector<std::vector<float>> channels;

        for (int c = 0; c < src->channels; c++)
            channels.push_back(Resample(src->data[c], before, rate));

        auto out { Source::FromSamples(std::move(channels), rate, src->name) };
        out->path = src->path;
        out->fileRate = src->fileRate;
        sources.emplace(src.get(), out);
        return out;
    };

    for (auto *list : { &m_state.tracks, &m_state.auxes })
        for (Track &t : *list)
        {
            for (Region &r : t.regions)
            {
                const int64_t start { convert(r.position) };
                r.length = std::max<int64_t>(1, convert(r.position + r.length) - start);
                r.position = start;
                r.offset = convert(r.offset);
                r.loopSpan = convert(r.loopSpan);
                r.fadeIn = convert(r.fadeIn);
                r.fadeOut = convert(r.fadeOut);

                if (!r.midi && r.source)
                    r.source = resampled(r.source);

                for (Take &take : r.takes)
                {
                    const int64_t start { convert(take.start) };
                    take.length = std::max<int64_t>(1, convert(take.start + take.length) - start);
                    take.start = start;
                    take.offset = convert(take.offset);
                    take.source = resampled(take.source);
                }

                for (Comp &comp : r.comps)
                    for (CompSection &sec : comp.sections)
                    {
                        sec.start = convert(sec.start);
                        sec.end = convert(sec.end);
                    }
            }

            for (AutoLane &l : t.automation)
                for (AutoPoint &pt : l.points)
                    pt.frame = convert(pt.frame);

            // Instruments and plug-ins again, at the new rate, as they are now (the undo step
            // keeps the ones at the old rate)
            if (t.instrument.instance)
            {
                t.instrument.state = t.instrument.instance->saveState();
                t.instrument.instance.reset();
            }

            for (PluginSlot &slot : t.plugins)
                if (slot.instance)
                {
                    slot.state = slot.instance->saveState();
                    slot.instance.reset();
                }
        }

    for (PluginSlot &slot : m_state.masterPlugins)
        if (slot.instance)
        {
            slot.state = slot.instance->saveState();
            slot.instance.reset();
        }

    m_state.cycleStart = convert(m_state.cycleStart);
    m_state.cycleEnd = convert(m_state.cycleEnd);
    m_state.sampleRate = rate;

    for (auto *list : { &m_state.tracks, &m_state.auxes })
        for (Track &t : *list)
        {
            loadInstrument(t);
            loadPlugins(t.plugins);
        }

    loadPlugins(m_state.masterPlugins);
    changed(Everything);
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
    // A subtrack or an open stack's main track selected: in that stack (like Logic). A closed one: after it
    int at { trackIndex(m_selectedTrack) };

    if (at >= 0)
    {
        const Track &sel { m_state.tracks[size_t(at)] };
        const uint64_t stack { stackMain(sel) && sel.stackOpen ? sel.id : sel.stack };

        if (stack)
        {
            t.stack = stack;

            if (const Track *main { track(stack) }; main && main->aux())
                t.output = main->input;
        }
        else if (stackMain(sel))
            at += int(subtracks(sel.id).size());
    }

    auto it { m_state.tracks.insert(at < 0 ? m_state.tracks.end() : m_state.tracks.begin() + at + 1, std::move(t)) };
    m_selectedTrack = it->id;
    m_moreTracks.clear();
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

    // Its default setting (Save Setting as Default)
    if (const auto state { Presets::DefaultPluginState(info.id) }; !state.empty())
        instance->loadState(state);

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

    // A CLAP plug-in: as it calls itself now (it may have been renamed since the project was saved)
    if (slot.name.empty() || slot.type == Instrument::Type::Clap)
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
        addMidiRegion(id, frame, ticksToFrames(framesToTicks(frame) + bars * ticksPerBar) - frame, mt.notes, mt.name);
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

void Project::setTrackHeights(const std::map<uint64_t, float> &heights) noexcept
{
    bool any { false };

    for (Track &t : m_state.tracks)
    {
        const auto it { heights.find(t.id) };

        if (it == heights.end())
            continue;

        const float height { std::clamp(std::round(it->second), MinTrackHeight, MaxTrackHeight) };

        if (t.height != height)
        {
            t.height = height;
            any = true;
        }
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

    // A stack's main track: the whole stack (Logic's)
    std::erase_if(m_state.tracks, [id](const Track &t){ return t.stack == id; });
    m_state.tracks.erase(m_state.tracks.begin() + i);
    std::erase_if(m_moreTracks, [this](uint64_t x){ return !track(x); });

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

void Project::setTrackLook(const std::vector<uint64_t> &ids, int color, const std::string *icon)
{
    std::vector<Track*> which;

    for (uint64_t id : ids)
        if (Track *t { track(id) }; t && ((color >= 0 && t->color != color) || (icon && t->icon != *icon)))
            which.push_back(t);

    if (which.empty())
        return;

    pushUndo();

    for (Track *t : which)
    {
        if (color >= 0)
            t->color = color % ColorCount;

        if (icon)
            t->icon = *icon;
    }

    changed(Structure);
}

void Project::moveTrack(uint64_t id, int toIndex)
{
    // A track among the tracks, an aux among the auxes
    auto &list { std::any_of(m_state.auxes.begin(), m_state.auxes.end(), [id](const Track &t){ return t.id == id; }) ? m_state.auxes : m_state.tracks };
    const auto it { std::find_if(list.begin(), list.end(), [id](const Track &t){ return t.id == id; }) };

    if (it == list.end())
        return;

    const int from { int(it - list.begin()) };
    toIndex = std::clamp(toIndex, 0, int(list.size()) - 1);

    if (from == toIndex)
        return;

    pushUndo();

    // A stack's main track: with its subtracks, never into another stack
    if (&list == &m_state.tracks && stackMain(list[size_t(from)]))
    {
        const size_t count { 1 + subtracks(id).size() };
        std::vector<Track> block { std::make_move_iterator(list.begin() + from), std::make_move_iterator(list.begin() + from + long(count)) };
        list.erase(list.begin() + from, list.begin() + from + long(count));
        size_t to { size_t(std::clamp(toIndex > from ? toIndex - int(count) + 1 : toIndex, 0, int(list.size()))) };

        while (to < list.size() && list[to].stack)
            to++;

        list.insert(list.begin() + long(to), std::make_move_iterator(block.begin()), std::make_move_iterator(block.end()));
    }
    else
    {
        Track t { std::move(list[size_t(from)]) };
        list.erase(list.begin() + from);
        list.insert(list.begin() + toIndex, std::move(t));
    }

    fixStacks();
    changed(Structure | Regions | Routing);
}

// "Bass" → "Bass 2", "Audio 3" → "Audio 4": the first number not taken
static std::string DuplicateName(const std::string &name, const std::vector<Track> &tracks)
{
    size_t digits { name.size() };

    while (digits > 0 && std::isdigit(static_cast<unsigned char>(name[digits - 1])))
        digits--;

    const bool numbered { digits < name.size() && digits > 0 && name[digits - 1] == ' ' };
    const std::string base { numbered ? name.substr(0, digits - 1) : name };
    int n { numbered ? std::atoi(name.c_str() + digits) + 1 : 2 };

    const auto taken { [&tracks](const std::string &candidate) {
        return std::any_of(tracks.begin(), tracks.end(), [&candidate](const Track &t){ return t.name == candidate; });
    } };

    while (taken(base + " " + std::to_string(n)))
        n++;

    return base + " " + std::to_string(n);
}

uint64_t Project::duplicateTrack(uint64_t id, bool content)
{
    const int from { trackIndex(id) };

    if (from < 0)
        return 0;

    pushUndo();
    const Track &src { m_state.tracks[size_t(from)] };
    Track t { src };
    t.id = newId();
    t.name = DuplicateName(src.name, m_state.tracks);
    t.recordEnabled = false;
    t.params = std::make_shared<ChannelParams>();

    // Its own instrument and plug-ins, as the original's are now
    if (t.instrumentTrack())
    {
        if (src.instrument.instance)
            t.instrument.state = src.instrument.instance->saveState();

        t.instrument.instance = nullptr;
        loadInstrument(t);
    }

    std::vector<std::pair<uint64_t, uint64_t>> ids; // Old slot or send id, new one (for automation)

    for (size_t i = 0; i < t.plugins.size(); i++)
    {
        PluginSlot &slot { t.plugins[i] };
        const PluginSlot &old { src.plugins[i] };
        slot.id = newId();
        ids.emplace_back(old.id, slot.id);

        if (old.instance)
            slot.state = old.instance->saveState();

        slot.instance = nullptr;
    }

    loadPlugins(t.plugins);

    for (Send &s : t.sends)
    {
        const uint64_t was { s.id };
        s.id = newId();
        s.params = std::make_shared<SendParams>();
        ids.emplace_back(was, s.id);
    }

    // Its automation follows the new plug-ins and sends (shown as the original's, played only with its content)
    const auto remap { [&ids](AutoTarget &target) {
        if (target.kind != AutoTarget::Kind::Plugin && target.kind != AutoTarget::Kind::Send)
            return;

        for (const auto &[was, now] : ids)
            if (target.id == was && target.id != 0)
            {
                target.id = now;
                return;
            }
    } };

    remap(t.autoShown);

    for (AutoTarget &target : t.autoSubLanes)
        remap(target);

    for (AutoLane &l : t.automation)
    {
        remap(l.target);
        l.live = std::make_shared<AutoLive>();

        if (!content)
            l.points.clear();
    }

    std::erase_if(t.automation, [](const AutoLane &l){ return l.points.empty(); });

    if (content)
        for (Region &r : t.regions)
        {
            r.id = newId();
            r.selected = false;
        }
    else
        t.regions.clear();

    // Below the original, selected
    const uint64_t dupId { t.id };
    m_state.tracks.insert(m_state.tracks.begin() + from + 1, std::move(t));
    m_selectedTrack = dupId;
    clearRegionSelection();
    syncParams();
    changed(Structure | Selection | Plugins | Routing | Regions | Automation | MixerCh);
    return dupId;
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

    // A summing stack's main track
    for (const Track &a : m_state.tracks)
        if (a.aux() && a.input.kind == Route::Bus && a.input.index == bus)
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

    const float delta { db - s->levelDb };
    s->levelDb = db;
    s->params->gain.store(s->bypass ? 0.f : DbToGain(db));
    changed(MixerCh);

    if (controlMoved)
        controlMoved(trackId, { AutoTarget::Kind::Send, sendId }, DbToFader(db));

    // The same send (by its place) of its group's channels, by as much
    if (!m_linking)
    {
        const Track *t { track(trackId) };
        const auto at { t ? std::find_if(t->sends.begin(), t->sends.end(), [sendId](const Send &x){ return x.id == sendId; }) - t->sends.begin() : -1 };
        m_linking = true;

        for (const uint64_t mate : groupMates(trackId, &Group::sends))
            if (const Track *o { track(mate) }; o && at >= 0 && size_t(at) < o->sends.size())
                setSendLevel(mate, o->sends[size_t(at)].id, o->sends[size_t(at)].levelDb + delta);

        m_linking = false;
    }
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

uint64_t Project::addPlugin(uint64_t trackId, const PluginInfo &info, std::string &error, size_t index)
{
    if (!plugins(trackId))
    {
        error = "The track is gone";
        return 0;
    }

    auto instance { PluginInstance::Create(info.path, info.id, m_state.sampleRate, error) };

    if (!instance)
        return 0;

    if (const auto state { Presets::DefaultPluginState(info.id) }; !state.empty())
        instance->loadState(state);

    pushUndo();
    PluginSlot slot;
    slot.id = newId();
    slot.clapId = info.id;
    slot.path = info.path;
    slot.name = info.name;
    slot.instance = std::move(instance);
    const uint64_t id { slot.id };
    auto *slots { plugins(trackId) };
    slots->insert(slots->begin() + std::ptrdiff_t(std::min(index, slots->size())), std::move(slot));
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

    if (const auto state { Presets::DefaultPluginState(info.id) }; !state.empty())
        instance->loadState(state);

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

bool Project::movePlugin(uint64_t trackId, uint64_t slotId, size_t index)
{
    auto *slots { plugins(trackId) };

    if (!slots)
        return false;

    const auto it { std::find_if(slots->begin(), slots->end(), [slotId](const PluginSlot &s){ return s.id == slotId; }) };

    if (it == slots->end())
        return false;

    const size_t from { size_t(it - slots->begin()) };
    index = std::min(index, slots->size());

    // Before itself or the one after it: where it is
    if (index == from || index == from + 1)
        return false;

    pushUndo();
    slots = plugins(trackId);
    PluginSlot slot { std::move((*slots)[from]) };
    slots->erase(slots->begin() + std::ptrdiff_t(from));
    slots->insert(slots->begin() + std::ptrdiff_t(index > from ? index - 1 : index), std::move(slot));
    changed(Plugins);
    return true;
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

        // As the plug-in calls itself now (it may have been renamed since the project was saved)
        if (!slot.instance->name().empty())
            slot.name = slot.instance->name();
    }
}

/* Plug-in states are binary: base64 in the project file */

std::string Base64Encode(const std::vector<uint8_t> &data)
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

std::vector<uint8_t> Base64Decode(const std::string &text)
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

static std::string Base64(const std::vector<uint8_t> &data) { return Base64Encode(data); }
static std::vector<uint8_t> FromBase64(const std::string &text) { return Base64Decode(text); }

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

std::string Project::settingsIdOf(uint64_t trackId, uint64_t slotId) const
{
    const Track *t { track(trackId) };

    if (!t)
        return {};

    if (slotId == 0)
    {
        if (!t->instrument.instance)
            return {};

        if (t->instrument.type == Instrument::Type::Clap)
            return t->instrument.clapId;

        return std::string("levels.") + InstrumentTypeNames[int(t->instrument.type)];
    }

    for (const auto &slot : t->plugins)
        if (slot.id == slotId)
            return slot.instance ? slot.clapId : std::string();

    return {};
}

std::vector<uint8_t> Project::pluginState(uint64_t trackId, uint64_t slotId) const
{
    const Track *t { track(trackId) };

    if (!t)
        return {};

    if (slotId == 0)
        return t->instrument.instance ? t->instrument.instance->saveState() : std::vector<uint8_t>();

    for (const auto &slot : t->plugins)
        if (slot.id == slotId)
            return slot.instance ? slot.instance->saveState() : std::vector<uint8_t>();

    return {};
}

bool Project::loadPluginState(uint64_t trackId, uint64_t slotId, const std::vector<uint8_t> &state)
{
    Track *t { track(trackId) };

    if (!t || state.empty())
        return false;

    bool ok { false };

    if (slotId == 0)
        ok = t->instrument.instance && t->instrument.instance->loadState(state);
    else
        for (auto &slot : t->plugins)
            if (slot.id == slotId)
                ok = slot.instance && slot.instance->loadState(state);

    if (ok)
        changed(Plugins);

    return ok;
}

Json Project::patchOf(uint64_t trackId) const
{
    const Track *t { track(trackId) };
    Json j { Json::Object() };

    if (!t)
        return j;

    if (t->instrumentTrack())
        j.set("instrument", InstrumentToJson(t->instrument));

    j.set("plugins", PluginsToJson(t->plugins));

    if (!t->icon.empty())
        j.set("icon", t->icon);

    return j;
}

bool Project::applyPatch(uint64_t trackId, const Json &patch, std::string &error)
{
    Track *t { track(trackId) };

    if (!t)
    {
        error = "The track is gone";
        return false;
    }

    if (patch["instrument"].isObject() && !t->instrumentTrack())
    {
        error = "It's an instrument's patch: choose a software instrument track";
        return false;
    }

    pushUndo();
    t = track(trackId);

    if (patch["instrument"].isObject())
    {
        const std::string oldName { t->instrument.patch.empty() ? t->instrument.name : t->instrument.patch };
        t->instrument = InstrumentFromJson(patch["instrument"]);
        loadInstrument(*t);

        if (!t->instrument.instance)
            error = t->instrument.name + " couldn't be loaded";

        dropAutomation(*t, { AutoTarget::Kind::Plugin, 0 });
    }

    // Its inserts: the patch's (a new id each, loaded now)
    t->plugins = PluginsFromJson(patch["plugins"]);

    for (auto &slot : t->plugins)
        slot.id = newId();

    loadPlugins(t->plugins);

    if (const std::string icon { patch["icon"].string() }; !icon.empty())
        t->icon = icon;

    changed(Plugins | Structure | Automation);
    return error.empty();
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

            if (pt.curve != 0.f || pt.step)
                jp.push(double(pt.curve));

            if (pt.step)
                jp.push(true);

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
            pt.step = v.size() > 3 && v[3].boolean();
            l.points.push_back(pt);
        }

        std::stable_sort(l.points.begin(), l.points.end(), [](const AutoPoint &a, const AutoPoint &b){ return a.frame < b.frame; });
        t.automation.emplace_back(std::move(l));
    }
}

/// Notes as [start, length, pitch, velocity] (ticks): short enough for thousands of them.
// The Region inspector's parameters that aren't as they start
static void RegionParamsToJson(const Region &r, Json &j)
{
    const Region d;
    const auto put { [&j](const char *key, long long value, long long def) { if (value != def) j.set(key, value); } };

    if (r.muted) j.set("muted", true);
    if (r.locked) j.set("locked", true);
    if (r.reverse) j.set("reverse", true);
    put("color", r.color, d.color);
    put("delay", r.delay, d.delay);
    put("transpose", r.transpose, d.transpose);
    put("velocity", r.velocity, d.velocity);
    put("dynamics", r.dynamics, d.dynamics);
    put("gate", r.gate, d.gate);
    put("quantize", r.quantize, d.quantize);
    put("qSwing", r.qSwing, d.qSwing);
    put("qStrength", r.qStrength, d.qStrength);
    put("qRange", r.qRange, d.qRange);
    put("qFlam", r.qFlam, d.qFlam);
    put("fadeIn", r.fadeIn, d.fadeIn);
    put("fadeOut", r.fadeOut, d.fadeOut);
    put("fadeInCurve", r.fadeInCurve, d.fadeInCurve);
    put("fadeOutCurve", r.fadeOutCurve, d.fadeOutCurve);
    put("fadeOutType", int(r.fadeOutType), int(d.fadeOutType));

    // Smart Tempo: its tempo as set, Flex & Follow
    if (r.tempo > 0.0) j.set("tempo", r.tempo);
    if (r.downbeat >= 0) j.set("downbeat", double(r.downbeat));
    if (r.follow != FlexFollow::Off) j.set("follow", int(r.follow));

    // Flex: [src, dst] (an anchor with a third item, 1), the notes as edited
    if (!r.flex) j.set("flex", false);
    put("pitchCorrection", r.pitchCorrection, d.pitchCorrection);
    put("scaleQuantize", r.scaleQuantize, d.scaleQuantize);
    put("scaleRoot", r.scaleRoot, d.scaleRoot);

    if (!r.flexMarkers.empty())
    {
        Json list { Json::Array() };

        for (const FlexMarker &m : r.flexMarkers)
        {
            Json jm { Json::Array() };
            jm.push((long long)m.src);
            jm.push((long long)m.dst);

            if (m.anchor)
                jm.push(1);

            list.push(std::move(jm));
        }

        j.set("flexMarkers", std::move(list));
    }

    if (!r.pitchNotes.empty())
    {
        // [start, end, detected, pitch, fine, driftStart, driftEnd, vibrato, gainDb, formant]
        Json list { Json::Array() };

        for (const FlexNote &n : r.pitchNotes)
        {
            Json jn { Json::Array() };
            jn.push((long long)n.start);
            jn.push((long long)n.end);

            for (const float v : { n.detected, n.pitch, n.fine, n.driftStart, n.driftEnd, n.vibrato, n.gainDb, n.formant })
                jn.push(std::round(double(v) * 1000.0) / 1000.0);

            list.push(std::move(jn));
        }

        j.set("pitchNotes", std::move(list));
    }
}

static void RegionParamsFromJson(const Json &j, Region &r)
{
    const Region d;
    const auto get { [&j](const char *key, long long def, long long lo, long long hi) {
        return std::clamp<long long>((long long)std::llround(j[key].number(double(def))), lo, hi); } };

    r.muted = j["muted"].boolean();
    r.locked = j["locked"].boolean();
    r.reverse = !r.midi && j["reverse"].boolean();
    r.color = int(get("color", d.color, -1, ColorCount - 1));
    r.delay = get("delay", 0, -Ppq * 64, Ppq * 64);
    r.transpose = int(get("transpose", 0, -96, 96));
    r.velocity = int(get("velocity", 0, -99, 99));
    r.dynamics = int(get("dynamics", d.dynamics, 0, int(std::size(DynamicsValues)) - 1));
    r.gate = int(get("gate", d.gate, 0, int(std::size(GateValues)) - 1));
    r.quantize = int(get("quantize", 0, 0, QuantizeGridCount - 1));
    r.qSwing = int(get("qSwing", d.qSwing, 0, 100));
    r.qStrength = int(get("qStrength", d.qStrength, 0, 100));
    r.qRange = get("qRange", 0, -Ppq * 4, Ppq * 4);
    r.qFlam = get("qFlam", 0, -Ppq * 4, Ppq * 4);
    r.fadeIn = get("fadeIn", 0, 0, INT32_MAX);
    r.fadeOut = get("fadeOut", 0, 0, INT32_MAX);
    r.fadeInCurve = int(get("fadeInCurve", 0, -99, 99));
    r.fadeOutCurve = int(get("fadeOutCurve", 0, -99, 99));
    r.fadeOutType = FadeType(get("fadeOutType", 0, 0, 3));
    r.tempo = r.midi ? 0.0 : std::clamp(j["tempo"].number(), 0.0, 400.0);
    r.downbeat = r.midi ? -1 : std::max<int64_t>(-1, int64_t(j["downbeat"].number(-1)));
    r.follow = r.midi ? FlexFollow::Off : FlexFollow(get("follow", 0, 0, 3));
    r.flex = j["flex"].boolean(true);
    r.pitchCorrection = int(get("pitchCorrection", 0, 0, 100));
    r.scaleQuantize = int(get("scaleQuantize", 0, 0, int(Scales().size()) - 1));
    r.scaleRoot = int(get("scaleRoot", 0, 0, 11));
    r.flexMarkers.clear();

    for (const Json &jm : j["flexMarkers"].items())
    {
        const auto &v { jm.items() };

        if (v.size() >= 2)
            r.flexMarkers.push_back({ int64_t(v[0].number()), int64_t(v[1].number()), v.size() > 2 && v[2].number() != 0.0 });
    }

    std::stable_sort(r.flexMarkers.begin(), r.flexMarkers.end(), [](const FlexMarker &a, const FlexMarker &b){ return a.src < b.src; });
    r.pitchNotes.clear();

    for (const Json &jn : j["pitchNotes"].items())
    {
        const auto &v { jn.items() };

        if (v.size() < 10 || v[1].number() <= v[0].number())
            continue;

        FlexNote n;
        n.start = int64_t(v[0].number());
        n.end = int64_t(v[1].number());
        n.detected = float(v[2].number());
        n.pitch = std::clamp(float(v[3].number()), 0.f, 127.f);
        n.fine = std::clamp(float(v[4].number()), -100.f, 100.f);
        n.driftStart = std::clamp(float(v[5].number()), 0.f, 2.f);
        n.driftEnd = std::clamp(float(v[6].number()), 0.f, 2.f);
        n.vibrato = std::clamp(float(v[7].number()), 0.f, 2.f);
        n.gainDb = std::clamp(float(v[8].number()), -30.f, 30.f);
        n.formant = std::clamp(float(v[9].number()), -12.f, 12.f);
        r.pitchNotes.push_back(n);
    }
}

/// A Drummer region's settings.
static Json DrummerToJson(const DrummerParams &p)
{
    Json j { Json::Object() };
    j.set("preset", p.preset);
    j.set("complexity", double(p.complexity));
    j.set("loudness", double(p.loudness));
    Json pieces { Json::Array() };

    for (int i = 0; i < int(KitPiece::Count); i++)
    {
        Json piece { Json::Object() };
        piece.set("on", p.pieceOn[i]);
        piece.set("pattern", p.pattern[i]);
        pieces.push(piece);
    }

    j.set("pieces", pieces);
    j.set("fills", double(p.fills));
    j.set("fillsLocked", p.fillsLocked);
    j.set("swing", double(p.swing));
    j.set("swing16", p.swing16);
    j.set("swingLocked", p.swingLocked);
    j.set("feel", double(p.feel));
    j.set("ghostNotes", double(p.ghostNotes));
    j.set("hiHatOpen", double(p.hiHatOpen));
    j.set("halfTime", p.halfTime);
    j.set("seed", double(p.seed));
    return j;
}

DrummerParams DrummerFromJson(const Json &j)
{
    DrummerParams p;
    const auto unit { [&j](const char *key, float fallback) { return std::clamp(float(j[key].number(fallback)), 0.f, 1.f); } };
    p.preset = j["preset"].string("");
    p.complexity = unit("complexity", p.complexity);
    p.loudness = unit("loudness", p.loudness);

    for (size_t i = 0; i < j["pieces"].items().size() && i < size_t(KitPiece::Count); i++)
    {
        const Json &piece { j["pieces"].items()[i] };
        p.pieceOn[i] = piece["on"].boolean(p.pieceOn[i]);
        p.pattern[i] = std::clamp(int(piece["pattern"].number(p.pattern[i])), 0, KitPiecePatterns(KitPiece(i)) - 1);
    }

    p.fills = unit("fills", p.fills);
    p.fillsLocked = j["fillsLocked"].boolean();
    p.swing = unit("swing", p.swing);
    p.swing16 = j["swing16"].boolean();
    p.swingLocked = j["swingLocked"].boolean();
    p.feel = std::clamp(float(j["feel"].number()), -1.f, 1.f);
    p.ghostNotes = unit("ghostNotes", p.ghostNotes);
    p.hiHatOpen = unit("hiHatOpen", p.hiHatOpen);
    p.halfTime = j["halfTime"].boolean();
    p.seed = uint32_t(std::clamp(j["seed"].number(1), 0.0, 4294967295.0));
    return p;
}

Json DrummerParamsToJson(const DrummerParams &p) { return DrummerToJson(p); }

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

        // Edited where the groove plays it
        if (n.grooveShift || n.grooveExtend)
        {
            item.push((long long)n.grooveShift);
            item.push((long long)n.grooveExtend);
        }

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

        if (v.size() >= 6)
        {
            n.grooveShift = int64_t(v[4].number());
            n.grooveExtend = std::max<int64_t>(1 - n.length, int64_t(v[5].number()));
        }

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

    const float delta { db - t->gainDb };
    t->gainDb = db;
    t->params->gain.store(DbToGain(db));
    changed(MixerCh);

    if (controlMoved)
        controlMoved(id, { AutoTarget::Kind::Volume }, DbToFader(db));

    // Its group's channels by as much
    if (!m_linking)
    {
        m_linking = true;

        for (const uint64_t mate : linkedTracks(id, &Group::volume))
            if (const Track *o { track(mate) })
                setTrackGain(mate, o->gainDb + delta);

        m_linking = false;
    }
}

void Project::setTrackPan(uint64_t id, float pan) noexcept
{
    Track *t { track(id) };
    pan = std::clamp(pan, -1.f, 1.f);

    if (!t || t->pan == pan)
        return;

    const float delta { pan - t->pan };
    t->pan = pan;
    t->params->pan.store(pan);
    changed(MixerCh);

    if (controlMoved)
        controlMoved(id, { AutoTarget::Kind::Pan }, (pan + 1.f) * 0.5f);

    if (!m_linking)
    {
        m_linking = true;

        for (const uint64_t mate : linkedTracks(id, &Group::pan))
            if (const Track *o { track(mate) })
                setTrackPan(mate, o->pan + delta);

        m_linking = false;
    }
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

    if (!m_linking)
    {
        m_linking = true;

        for (const uint64_t mate : linkedTracks(id, &Group::mute))
            setTrackMute(mate, mute);

        m_linking = false;
    }
}

void Project::setTrackRecordEnabled(uint64_t id, bool enabled) noexcept
{
    Track *t { track(id) };

    if (!t || t->recordEnabled == enabled || (enabled && !t->canRecord()))
        return;

    t->recordEnabled = enabled;
    changed(Routing);

    if (!m_linking)
    {
        m_linking = true;

        for (const uint64_t mate : linkedTracks(id, &Group::record))
            setTrackRecordEnabled(mate, enabled);

        m_linking = false;
    }
}

void Project::setTrackInputMonitoring(uint64_t id, bool monitoring) noexcept
{
    Track *t { track(id) };

    if (!t || t->inputMonitoring == monitoring || (monitoring && !t->canRecord()))
        return;

    t->inputMonitoring = monitoring;
    changed(Routing);

    // The other selected tracks too
    if (!m_linking)
    {
        m_linking = true;

        for (const uint64_t mate : linkedTracks(id, nullptr))
            setTrackInputMonitoring(mate, monitoring);

        m_linking = false;
    }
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

    pushUndo("Record");
    m_undoHeld++;
    std::vector<uint64_t> ids;

    for (const Recording &r : recordings)
        if (const uint64_t id { r.midi ? addMidiRecording(r) : addTakes(r) })
            ids.push_back(id);

    m_undoHeld--;

    // All of them selected (addRegion() leaves only its own)
    for (const uint64_t id : ids)
        if (Region *region { findRegion(id) })
            region->selected = true;

    changed(Regions | Selection);
}

uint64_t Project::addMidiRecording(const Recording &rec)
{
    Track *t { track(rec.trackId) };

    if (!t || !t->instrumentTrack() || rec.length <= 0)
        return 0;

    const int64_t from { std::max<int64_t>(0, rec.position) }, to { from + rec.length };

    // The MIDI regions it was recorded over
    std::vector<size_t> under;

    for (size_t i = 0; i < t->regions.size(); i++)
        if (const Region &r { t->regions[i] }; r.midi && r.position < to && r.end() > from)
            under.push_back(i);

    if (under.empty() || rec.midiOverlap == MidiOverlap::Replace)
        return addMidiRegion(rec.trackId, from, rec.length, rec.notes);

    pushUndo();
    t = track(rec.trackId);

    // On a new track below (Logic's Create Tracks): same instrument and plug-ins, the regions
    // recorded over muted or not
    if (rec.midiOverlap == MidiOverlap::CreateTracks || rec.midiOverlap == MidiOverlap::CreateTracksAndMute)
    {
        if (rec.midiOverlap == MidiOverlap::CreateTracksAndMute)
            for (const size_t i : under)
                t->regions[i].muted = true;

        const uint64_t trackId { duplicateTrack(rec.trackId, false) };
        return trackId ? addMidiRegion(trackId, from, rec.length, rec.notes) : 0;
    }

    // Merge: one region with their notes and the new ones, from the first one's start to the
    // last one's end, playing as the first region it was recorded over does (its settings)
    const Region &base { t->regions[under.front()] };
    Region merged { base };
    merged.id = newId();
    merged.selected = true;
    merged.loop = false;
    merged.loopSpan = 0;
    merged.offset = 0;
    merged.muted = false;
    merged.position = from;
    int64_t end { to };

    for (const size_t i : under)
    {
        merged.position = std::min(merged.position, t->regions[i].position);
        end = std::max(end, t->regions[i].end());
    }

    merged.length = end - merged.position;
    merged.notes.clear();

    for (const size_t i : under)
    {
        const Region &r { t->regions[i] };
        int64_t first, last;
        contentTicks(r, first, last);
        const int64_t shift { contentOrigin(r) - framesToTicks(merged.position) };

        for (Note n : r.notes)
            if (n.start >= first && n.start < last)
            {
                n.start += shift;
                n.selected = false;
                merged.notes.push_back(n);
            }
    }

    const int64_t shift { framesToTicks(from) - framesToTicks(merged.position) };

    for (Note n : rec.notes)
    {
        n.start += shift;
        n.selected = false;
        merged.notes.push_back(n);
    }

    std::stable_sort(merged.notes.begin(), merged.notes.end(), [](const Note &a, const Note &b){ return a.start < b.start; });

    for (auto it = under.rbegin(); it != under.rend(); it++)
        t->regions.erase(t->regions.begin() + std::ptrdiff_t(*it));

    clearRegionSelection();
    const uint64_t id { merged.id };
    t->regions.emplace_back(std::move(merged));
    sortRegions(*t);
    changed(Regions | Selection | Notes);
    return id;
}

// The audio files a region plays: its source, or its takes' (each once)
static std::vector<const Source*> RegionSources(const Region &r)
{
    std::vector<const Source*> out;

    if (r.source)
        out.push_back(r.source.get());

    for (const Take &take : r.takes)
        if (take.source && std::find(out.begin(), out.end(), take.source.get()) == out.end())
            out.push_back(take.source.get());

    return out;
}

uint64_t Project::addTakes(const Recording &rec)
{
    Track *t { track(rec.trackId) };

    if (!t || t->kind != Track::Kind::Audio || !rec.source)
        return 0;

    std::vector<Recording::Pass> passes { rec.passes };

    if (passes.empty())
        passes.push_back({ rec.position, 0, rec.source->frames });

    std::erase_if(passes, [&rec](const Recording::Pass &p){ return p.length <= 0 || p.offset < 0 || p.offset + p.length > rec.source->frames; });

    if (passes.empty())
        return 0;

    int64_t from { INT64_MAX }, to { INT64_MIN };

    for (const Recording::Pass &p : passes)
    {
        from = std::min(from, p.position);
        to = std::max(to, p.position + p.length);
    }

    // The audio regions it's recorded over
    std::vector<size_t> under;

    for (size_t i = 0; i < t->regions.size(); i++)
        if (const Region &r { t->regions[i] }; !r.midi && r.position < to && r.end() > from)
            under.push_back(i);

    // Nothing under it (and a single pass), or Replace: a region, what it covers cut away
    if (passes.size() == 1 && (under.empty() || !rec.takeFolder))
    {
        const uint64_t id { addRegion(rec.trackId, rec.source, passes[0].position) };

        if (Region *r { findRegion(id) }; r && (passes[0].offset > 0 || passes[0].length < rec.source->frames))
        {
            r->offset = passes[0].offset;
            r->length = passes[0].length;
        }

        return id;
    }

    // A take folder (Logic's): the one recorded over, or a new one. The regions under it become
    // its takes, the passes recorded the newest ones, the last one playing
    t = track(rec.trackId);
    clearRegionSelection();
    Region folder;
    std::vector<Take> takes; // Absolute: start on the timeline
    std::vector<CompSection> played; // What played there, absolute: what isn't recorded over keeps playing
    int baseComp { -1 };     // The comp the folder recorded over played
    const auto absolute { [&takes](const Region &r){
        const int64_t origin { r.position - r.offset };

        for (Take take : r.takes)
        {
            take.start += origin;
            takes.push_back(std::move(take));
        }
    } };

    for (const size_t i : under)
    {
        const Region &r { t->regions[i] };

        if (r.takeFolder())
        {
            if (!folder.id)
            {
                folder = r;
                folder.takes.clear();
                baseComp = r.activeComp;

                // Its comps, from the new content's start (set below)
                for (Comp &c : folder.comps)
                    for (CompSection &sec : c.sections)
                    {
                        sec.start += r.position - r.offset;
                        sec.end += r.position - r.offset;
                    }
            }

            absolute(r);

            for (const CompSection &sec : r.playedSections())
            {
                const int64_t a { std::max(sec.start, r.offset) }, b { std::min(sec.end, r.offset + r.length) };

                if (b > a)
                    played.push_back({ sec.take, r.position - r.offset + a, r.position - r.offset + b });
            }
        }
        else if (r.source)
        {
            takes.push_back({ newId(), {}, r.source, r.position, r.offset, std::min(r.length, r.source->frames - r.offset) });
            played.push_back({ takes.back().id, r.position, r.position + takes.back().length });
        }

        from = std::min(from, r.position);
        to = std::max(to, r.end());
    }

    if (!folder.id)
    {
        folder.id = newId();
        folder.name = t->name;
        folder.comps.clear();
        folder.activeComp = -1;
    }

    for (const Recording::Pass &p : passes)
        takes.push_back({ newId(), {}, rec.source, p.position, p.offset, p.length });

    // Names: the takes that have one keep it, the others count on from the highest "Take n"
    int highest { 0 };

    for (const Take &take : takes)
        if (take.name.rfind("Take ", 0) == 0)
            highest = std::max(highest, std::atoi(take.name.c_str() + 5));

    for (Take &take : takes)
        if (take.name.empty())
            take.name = "Take " + std::to_string(++highest);

    // From its content's start: the earliest take, or where it starts on the timeline
    folder.position = std::max<int64_t>(0, from);
    folder.offset = 0;
    folder.length = to - folder.position;

    for (Take &take : takes)
        take.start -= folder.position;

    for (Comp &c : folder.comps)
        for (CompSection &sec : c.sections)
        {
            sec.start -= folder.position;
            sec.end -= folder.position;
        }

    folder.takes = std::move(takes);
    folder.activeTake = folder.takes.back().id;

    // The last take recorded plays where it was recorded; elsewhere what played goes on playing.
    // All of it the new take: it plays whole. Else it's in the comp that played (or a new one)
    const Take &last { folder.takes.back() };

    for (CompSection &sec : played)
    {
        sec.start -= folder.position;
        sec.end -= folder.position;
    }

    const std::vector<CompSection> sections { SwipeSections(played, last.id, last.start, last.end()) };

    if (sections == std::vector<CompSection> { { last.id, last.start, last.end() } })
        folder.activeComp = -1;
    else if (baseComp >= 0 && baseComp < int(folder.comps.size()))
    {
        folder.comps[size_t(baseComp)].sections = sections;
        folder.activeComp = baseComp;
    }
    else
    {
        folder.comps.push_back({ NextCompName(folder), sections });
        folder.activeComp = int(folder.comps.size()) - 1;
    }
    folder.source.reset();
    folder.loop = false;
    folder.loopSpan = 0;
    folder.reverse = false;
    folder.selected = true;

    // In place of the regions it's recorded over
    std::vector<Region> kept;

    for (size_t i = 0; i < t->regions.size(); i++)
        if (std::find(under.begin(), under.end(), i) == under.end())
            kept.push_back(std::move(t->regions[i]));

    t->regions = std::move(kept);
    const uint64_t id { folder.id };
    t->regions.push_back(std::move(folder));
    cutUnder(*t, { id });
    sortRegions(*t);
    changed(Regions | Selection);
    return id;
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

    if (!m_linking)
    {
        m_linking = true;

        for (const uint64_t mate : linkedTracks(id, &Group::solo))
            setTrackSolo(mate, solo);

        m_linking = false;
    }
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
    const Region *picked {};
    uint64_t pickedTrack { 0 };

    for (auto &t : m_state.tracks)
        for (auto &r : t.regions)
        {
            if (r.id == regionId)
            {
                r.selected = add ? !r.selected : true;
                picked = &r;
                pickedTrack = t.id;
            }
            else if (!add)
                r.selected = false;
        }

    // Groups with Editing (Selection): the regions of the others in the same range too
    if (picked)
        for (const uint64_t mate : groupMates(pickedTrack, &Group::editing))
            if (Track *o { track(mate) })
                for (Region &r : o->regions)
                    if (r.position < picked->end() && r.end() > picked->position)
                        r.selected = picked->selected;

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

            splitRegion(t, i, frame);
            i++;
        }
    }

    if (undoPushed)
        changed(Regions | Selection);

    return undoPushed;
}

bool Project::splitRegion(Track &t, size_t i, int64_t frame)
{
    Region &r { t.regions[i] };

    if (frame <= r.position || frame >= r.end())
        return false;

    Region right { r };
    right.id = newId();
    right.offset += frame - r.position;
    right.length = r.end() - frame;
    right.position = frame;
    right.loopSpan = r.loopSpan > 0 ? std::max<int64_t>(1, r.loopSpan - (frame - r.position)) : 0;
    right.fadeIn = 0;

    // Played backwards: the first piece is the end of what it plays
    if (r.reverse)
    {
        right.offset = r.offset;
        r.offset += right.length;
    }

    r.loop = false; // The first piece ends where the second starts
    r.loopSpan = 0;
    r.length = frame - r.position;
    r.fadeOut = 0;
    r.fadeOutType = FadeType::Out;
    t.regions.insert(t.regions.begin() + long(i) + 1, std::move(right));
    return true;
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

void Project::pushUndo(const std::string &name)
{
    if (m_undoHeld)
        return;

    m_undo.push_back({ m_state, std::chrono::system_clock::now(), name });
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
                t.notes = now->notes; // Nor the Note Pad

                for (auto &send : t.sends)
                    for (const auto &nowSend : now->sends)
                        if (nowSend.id == send.id)
                            send.levelDb = nowSend.levelDb;
            }

    state.masterGainDb = m_state.masterGainDb;
    state.cycle = m_state.cycle;

    // In frames: at the rate of the state coming back (undoing a sample rate change)
    const double rate { double(state.sampleRate) / double(m_state.sampleRate) };
    state.cycleStart = int64_t(std::llround(double(m_state.cycleStart) * rate));
    state.cycleEnd = int64_t(std::llround(double(m_state.cycleEnd) * rate));
    state.autoView = m_state.autoView;
    state.flexView = m_state.flexView;
    state.varispeed = m_state.varispeed;
    state.groupsActive = m_state.groupsActive;
    state.notes = std::move(m_state.notes);
    state.screensets = std::move(m_state.screensets);
    state.screenset = m_state.screenset;
    state.globalTracks = m_state.globalTracks;
    state.globalLanes = m_state.globalLanes;
    m_state = std::move(state);

    if (!track(m_selectedTrack))
        m_selectedTrack = m_state.tracks.empty() ? 0 : m_state.tracks.front().id;

    syncParams();
    changed(Everything);
}

void Project::undo()
{
    if (!m_undo.empty())
        undoTo(m_undo.size() - 1);
}

void Project::redo()
{
    if (!m_redo.empty())
        undoTo(m_undo.size() + 1);
}

void Project::undoTo(size_t done)
{
    done = std::min(done, m_undo.size() + m_redo.size());

    if (done == m_undo.size())
        return;

    // Through the states in between (restore() is done once, at the end: it needs the state it replaces)
    ProjectState current { m_state };

    while (m_undo.size() > done)
    {
        UndoState &last { m_undo.back() };

        if (last.name.empty())
            last.name = DescribeChange(last.state, current);

        UndoState redone { std::move(current), last.time, last.name };
        current = std::move(last.state);
        m_undo.pop_back();
        m_redo.push_back(std::move(redone));
    }

    while (m_undo.size() < done)
    {
        UndoState &next { m_redo.back() };
        UndoState undone { std::move(current), next.time, next.name };
        current = std::move(next.state);
        m_redo.pop_back();
        m_undo.push_back(std::move(undone));
    }

    restore(std::move(current));
}

void Project::clearUndoHistory()
{
    m_undo.clear();
    m_redo.clear();
    changed(Selection); // Not an edit: the views showing the history redraw
}

std::vector<Project::UndoStep> Project::undoHistory() const
{
    std::vector<UndoStep> steps;
    steps.reserve(m_undo.size() + m_redo.size());

    for (size_t i = 0; i < m_undo.size(); i++)
    {
        const UndoState &s { m_undo[i] };

        // Named once the state after it can't change any more (the last step's is the current one)
        if (s.name.empty() && i + 1 < m_undo.size())
            const_cast<UndoState&>(s).name = DescribeChange(s.state, m_undo[i + 1].state);

        steps.push_back({ s.name.empty() ? DescribeChange(s.state, m_state) : s.name, s.time, true });
    }

    for (auto it { m_redo.rbegin() }; it != m_redo.rend(); ++it)
        steps.push_back({ it->name, it->time, false });

    return steps;
}

std::string Project::undoName() const
{
    if (m_undo.empty())
        return {};

    const UndoState &s { m_undo.back() };
    return s.name.empty() ? DescribeChange(s.state, m_state) : s.name;
}

std::string Project::redoName() const
{
    return m_redo.empty() ? std::string() : m_redo.back().name;
}

namespace
{

// "Move Region" or "Move Regions"
std::string Plural(const std::string &what, size_t count)
{
    return count == 1 ? what : what + "s";
}

// Where every region is: its track and itself
std::map<uint64_t, std::pair<uint64_t, const Region*>> RegionsById(const ProjectState &s)
{
    std::map<uint64_t, std::pair<uint64_t, const Region*>> map;

    for (const Track &t : s.tracks)
        for (const Region &r : t.regions)
            map[r.id] = { t.id, &r };

    return map;
}

bool SamePoints(const std::vector<AutoPoint> &a, const std::vector<AutoPoint> &b)
{
    return std::ranges::equal(a, b, [](const AutoPoint &x, const AutoPoint &y){
        return x.frame == y.frame && x.value == y.value && x.curve == y.curve && x.step == y.step;
    });
}

// What changed in the notes of a MIDI region (empty: nothing)
std::string NotesChange(const std::vector<Note> &a, const std::vector<Note> &b)
{
    if (b.size() > a.size())
        return Plural("Create Note", b.size() - a.size());

    if (b.size() < a.size())
        return Plural("Delete Note", a.size() - b.size());

    bool moved { false }, length { false }, velocity { false };
    size_t count { 0 };

    for (size_t i = 0; i < a.size(); i++)
    {
        const bool m { a[i].start != b[i].start || a[i].pitch != b[i].pitch }, l { a[i].length != b[i].length }, v { a[i].velocity != b[i].velocity };
        moved |= m;
        length |= l;
        velocity |= v;
        count += m || l || v;
    }

    if (moved)
        return Plural("Move Note", count);

    if (length)
        return "Change Note Length";

    if (velocity)
        return "Change Velocity";

    return {};
}

}

std::string Project::DescribeChange(const ProjectState &a, const ProjectState &b)
{
    if (a.sampleRate != b.sampleRate)
        return "Sample Rate Change";

    if (a.tempo != b.tempo || a.tempoChanges != b.tempoChanges)
        return "Tempo Change";

    if (a.sigNum != b.sigNum || a.sigDen != b.sigDen || a.signatureChanges != b.signatureChanges)
        return "Time Signature Change";

    if (a.markers != b.markers)
        return "Marker";

    if (a.arrangement != b.arrangement)
        return "Arrangement";

    if (a.keyRoot != b.keyRoot || a.keyMinor != b.keyMinor)
        return "Key Signature Change";

    if (a.endBars != b.endBars)
        return "Project End Change";

    /* Tracks: added, removed or moved */

    const auto ids { [](const std::vector<Track> &list){
        std::vector<uint64_t> v;

        for (const Track &t : list)
            v.push_back(t.id);

        return v;
    } };

    const auto has { [](const std::vector<Track> &list, uint64_t id){
        return std::ranges::any_of(list, [id](const Track &t){ return t.id == id; });
    } };

    for (const auto &[before, after, kind] : { std::tuple { &a.tracks, &b.tracks, "Track" }, std::tuple { &a.auxes, &b.auxes, "Aux" } })
    {
        size_t added { 0 }, removed { 0 };
        bool stack { false };

        for (const Track &t : *after)
            if (!has(*before, t.id))
            {
                added++;
                stack |= t.folder();
            }

        for (const Track &t : *before)
            if (!has(*after, t.id))
            {
                removed++;
                stack |= t.folder();
            }

        if (added && !removed)
            return stack ? "Create Track Stack" : Plural(std::string("Create ") + kind, added);

        if (removed && !added)
            return stack ? "Flatten Stack" : Plural(std::string("Delete ") + kind, removed);

        if (added || removed)
            return std::string("Change ") + kind + "s";

        if (ids(*before) != ids(*after))
            return Plural(std::string("Move ") + kind, 1);
    }

    /* Regions */

    const auto ra { RegionsById(a) }, rb { RegionsById(b) };
    size_t added { 0 }, removed { 0 };
    bool shorter { false }, longer { false };

    for (const auto &[id, where] : rb)
        added += !ra.contains(id);

    for (const auto &[id, where] : ra)
    {
        const auto other { rb.find(id) };

        if (other == rb.end())
        {
            removed++;
            continue;
        }

        shorter |= other->second.second->length < where.second->length;
        longer |= other->second.second->length > where.second->length;
    }

    if (added && !removed)
        return shorter ? Plural("Split Region", added) : Plural("Create Region", added);

    if (removed && !added)
        return longer ? "Join Regions" : Plural("Delete Region", removed);

    if (added || removed)
        return "Edit Regions";

    // The same regions: what changed in them, the first kind of change found (by how Logic names them)
    enum Kind { Notes, Move, Resize, Rename, Mute, Loop, Gain, Fade, Reverse, Lock, Color, Params, Flex, Count };
    static constexpr const char *Names[] { "", "Move Region", "Resize Region", "Rename Region", "Mute Region", "Loop Region",
                                           "Region Gain", "Fade", "Reverse Region", "Lock Region Position", "Region Color", "Region Parameters", "Flex" };
    size_t counts[Count] {};
    std::string notes;

    for (const auto &[id, where] : ra)
    {
        const auto &[trackA, x] { where };
        const auto &[trackB, y] { rb.at(id) };

        if (x->midi && x->notes.size() + y->notes.size() > 0)
            if (std::string n { NotesChange(x->notes, y->notes) }; !n.empty())
            {
                counts[Notes]++;

                if (notes.empty())
                    notes = n;
            }

        counts[Move] += trackA != trackB || (x->position != y->position && x->length == y->length);
        counts[Resize] += x->length != y->length || x->offset != y->offset;
        counts[Rename] += x->name != y->name;
        counts[Mute] += x->muted != y->muted;
        counts[Loop] += x->loop != y->loop || x->loopSpan != y->loopSpan;
        counts[Gain] += x->gainDb != y->gainDb;
        counts[Fade] += x->fadeIn != y->fadeIn || x->fadeOut != y->fadeOut || x->fadeInCurve != y->fadeInCurve ||
                        x->fadeOutCurve != y->fadeOutCurve || x->fadeOutType != y->fadeOutType;
        counts[Reverse] += x->reverse != y->reverse;
        counts[Lock] += x->locked != y->locked;
        counts[Color] += x->color != y->color;
        counts[Params] += x->delay != y->delay || x->transpose != y->transpose || x->velocity != y->velocity || x->dynamics != y->dynamics ||
                          x->gate != y->gate || x->quantize != y->quantize || x->qSwing != y->qSwing || x->qStrength != y->qStrength ||
                          x->qRange != y->qRange || x->qFlam != y->qFlam || x->flex != y->flex ||
                          x->pitchCorrection != y->pitchCorrection || x->scaleQuantize != y->scaleQuantize || x->scaleRoot != y->scaleRoot;
        counts[Flex] += x->flexMarkers != y->flexMarkers || x->pitchNotes != y->pitchNotes;
    }

    if (counts[Notes])
        return notes;

    // Take folders: comps edited, or the takes and comps changed
    for (const auto &[id, where] : ra)
    {
        const Region &x { *where.second }, &y { *rb.at(id).second };

        if (x.comps.size() == y.comps.size() && x.comps != y.comps && x.takes == y.takes)
            return "Quick Swipe Comping";

        if (x.takes != y.takes || x.comps != y.comps || x.activeComp != y.activeComp || x.activeTake != y.activeTake)
            return "Take Folder";
    }

    for (int k = Move; k < Count; k++)
        if (counts[k])
            return k == Fade || k == Params || k == Gain || k == Color || k == Lock || k == Flex ? Names[k] : Plural(Names[k], counts[k]);

    /* Automation, then the tracks' settings */

    for (const auto *list : { &a.tracks, &a.auxes })
        for (const Track &t : *list)
        {
            const Track *u { nullptr };

            for (const auto *other : { &b.tracks, &b.auxes })
                for (const Track &x : *other)
                    if (x.id == t.id)
                        u = &x;

            if (!u)
                continue;

            size_t pointsA { 0 }, pointsB { 0 };
            bool moved { false }, off { false };

            for (const AutoLane &l : t.automation)
                pointsA += l.points.size();

            for (const AutoLane &l : u->automation)
            {
                pointsB += l.points.size();
                const AutoLane *before { t.lane(l.target) };
                moved |= !before ? !l.points.empty() : !SamePoints(before->points, l.points);
                off |= before && before->off != l.off;
            }

            if (pointsB > pointsA)
                return "Create Automation";

            if (pointsB < pointsA)
                return "Delete Automation";

            if (moved)
                return "Move Automation";

            if (off)
                return "Automation On/Off";

            if (t.name != u->name)
                return "Rename Track";

            if (t.color != u->color)
                return "Track Color";

            if (t.stack != u->stack || t.stackOpen != u->stackOpen)
                return "Track Stack";

            if (t.groups != u->groups)
                return "Group Assignment";

            if (t.groove != u->groove || t.matchGroove != u->matchGroove)
                return "Groove Track";

            if (u->plugins.size() != t.plugins.size())
                return u->plugins.size() > t.plugins.size() ? "Insert Plug-in" : "Remove Plug-in";

            // The same plug-ins in another order: one was dragged
            if (const auto sameId { [](const PluginSlot &a, const PluginSlot &b){ return a.id == b.id; } };
                !std::equal(t.plugins.begin(), t.plugins.end(), u->plugins.begin(), sameId) &&
                std::is_permutation(t.plugins.begin(), t.plugins.end(), u->plugins.begin(), sameId))
                return "Move Plug-in";

            for (size_t i = 0; i < t.plugins.size(); i++)
            {
                if (t.plugins[i].id != u->plugins[i].id || t.plugins[i].clapId != u->plugins[i].clapId)
                    return "Change Plug-in";

                if (t.plugins[i].bypass != u->plugins[i].bypass)
                    return "Bypass Plug-in";
            }

            if (u->sends.size() != t.sends.size())
                return u->sends.size() > t.sends.size() ? "Create Send" : "Remove Send";

            for (size_t i = 0; i < t.sends.size(); i++)
                if (t.sends[i].bus != u->sends[i].bus || t.sends[i].mode != u->sends[i].mode || t.sends[i].bypass != u->sends[i].bypass)
                    return "Send Settings";

            if (t.input != u->input || t.output != u->output || t.stereo != u->stereo)
                return "Routing";

            if (t.instrument.type != u->instrument.type || t.instrument.clapId != u->instrument.clapId || t.instrument.patch != u->instrument.patch)
                return "Change Instrument";

            if (t.height != u->height)
                return "Track Height";
        }

    if (a.groups != b.groups)
        return "Group Settings";

    if (a.masterPlugins.size() != b.masterPlugins.size())
        return b.masterPlugins.size() > a.masterPlugins.size() ? "Insert Plug-in" : "Remove Plug-in";

    if (const auto sameId { [](const PluginSlot &x, const PluginSlot &y){ return x.id == y.id; } };
        !std::equal(a.masterPlugins.begin(), a.masterPlugins.end(), b.masterPlugins.begin(), sameId))
        return std::is_permutation(a.masterPlugins.begin(), a.masterPlugins.end(), b.masterPlugins.begin(), sameId) ? "Move Plug-in" : "Change Plug-in";

    return "Edit";
}

/* ----------------------------------------- Note Pad -------------------------------------------- */

void Project::setNotes(const std::string &text)
{
    if (m_state.notes == text)
        return;

    m_state.notes = text;
    changed(NotePad);
}

void Project::setTrackNotes(uint64_t trackId, const std::string &text)
{
    Track *t { track(trackId) };

    if (!t || t->notes == text)
        return;

    t->notes = text;
    changed(NotePad);
}

/* --------------------------------------------- File -------------------------------------------- */

std::string Project::name() const
{
    return m_path.empty() ? "Untitled" : m_path.stem().string();
}

void Project::markDirty() noexcept
{
    if (m_dirty)
        return;

    m_dirty = true;
    onChanged.notify(Meta);
}

void Project::changed(uint32_t changes) noexcept
{
    // Drummer regions follow their settings, length, place and the signature
    if (changes & (Regions | Notes | Tempo | Structure | Global))
        syncDrummers();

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
            for (const Source *source : RegionSources(r))
            {
                if (source->path.empty())
                    continue;

                const fs::path from { source->path };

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
                const_cast<Source&>(*source).path = dest;
            }
    }

    Json root { Json::Object() };
    root.set("format", "levels-pro-project");
    root.set("version", 1);
    root.set("sampleRate", m_state.sampleRate);
    root.set("tempo", m_state.tempo);
    root.set("signature", std::to_string(m_state.sigNum) + "/" + std::to_string(m_state.sigDen));
    root.set("key", KeyName(m_state.keyRoot, m_state.keyMinor));

    if (m_state.endBars > 0)
        root.set("endBars", m_state.endBars);
    root.set("masterGainDb", double(m_state.masterGainDb));

    Json cycle { Json::Object() };
    cycle.set("enabled", m_state.cycle);
    cycle.set("start", (long long)m_state.cycleStart);
    cycle.set("end", (long long)m_state.cycleEnd);
    root.set("cycle", std::move(cycle));

    if (m_state.autoView)
        root.set("automationShown", true);

    if (m_state.flexView)
        root.set("flexShown", true);

    root.set("tempoMode", m_state.tempoMode == TempoMode::Keep ? "keep" : m_state.tempoMode == TempoMode::Adapt ? "adapt" : "auto");

    // The global tracks: tempo, signature and key changes, markers, the arrangement
    {
        Json tempos { Json::Array() }, signatures { Json::Array() }, keys { Json::Array() }, markers { Json::Array() }, sections { Json::Array() };

        for (const TempoChange &c : m_state.tempoChanges)
        {
            Json j { Json::Object() };
            j.set("tick", double(c.tick));
            j.set("bpm", c.bpm);
            tempos.push(std::move(j));
        }

        for (const SignatureChange &c : m_state.signatureChanges)
        {
            Json j { Json::Object() };
            j.set("bar", double(c.bar));
            j.set("signature", std::to_string(c.num) + "/" + std::to_string(c.den));
            signatures.push(std::move(j));
        }

        for (const KeyChange &c : m_state.keyChanges)
        {
            Json j { Json::Object() };
            j.set("bar", double(c.bar));
            j.set("key", KeyName(c.root, c.minor));
            keys.push(std::move(j));
        }

        for (const Marker &m : m_state.markers)
        {
            Json j { Json::Object() };
            j.set("tick", double(m.tick));
            j.set("name", m.name);

            if (m.length > 0)
                j.set("length", double(m.length));

            if (m.color >= 0)
                j.set("color", m.color);

            markers.push(std::move(j));
        }

        for (const Section &x : m_state.arrangement)
        {
            Json j { Json::Object() };
            j.set("tick", double(x.tick));
            j.set("length", double(x.length));
            j.set("name", x.name);
            j.set("color", x.color);
            sections.push(std::move(j));
        }

        root.set("tempoChanges", std::move(tempos));
        root.set("signatureChanges", std::move(signatures));
        root.set("keyChanges", std::move(keys));
        root.set("markers", std::move(markers));
        root.set("arrangement", std::move(sections));

        if (m_state.globalTracks)
            root.set("globalTracks", true);

        if (m_state.globalLanes != 0b1111)
            root.set("globalLanes", double(m_state.globalLanes));
    }

    if (m_state.followImported)
        root.set("followImported", true);

    if (m_state.varispeed != Varispeed {})
    {
        Json jv { Json::Object() };
        jv.set("on", m_state.varispeed.on);
        jv.set("percent", double(m_state.varispeed.percent));
        jv.set("mode", m_state.varispeed.mode == Varispeed::Mode::SpeedOnly ? "speedOnly" : m_state.varispeed.mode == Varispeed::Mode::Tape ? "varispeed" : "varispeedMidi");
        root.set("varispeed", std::move(jv));
    }

    if (!m_state.groupsActive)
        root.set("groupsActive", false);

    if (!m_state.notes.empty())
        root.set("notes", m_state.notes);

    if (!m_state.screensets.empty())
    {
        Json sets { Json::Array() };

        for (const auto &[number, set] : m_state.screensets)
        {
            Json j { Json::Object() };
            j.set("number", number);
            j.set("name", set.name);

            if (set.locked)
                j.set("locked", true);

            j.set("library", set.library);
            j.set("inspector", set.inspector);
            j.set("quickHelp", set.quickHelp);
            j.set("toolbar", set.toolbar);
            j.set("notePad", set.notePad);
            j.set("pane", set.pane == Screenset::Pane::Mixer ? "mixer" : set.pane == Screenset::Pane::Editor ? "editor" : "none");

            if (set.paneHeight > 0.f)
                j.set("paneHeight", double(set.paneHeight));

            if (set.pxPerSecond > 0.0)
                j.set("zoom", set.pxPerSecond);

            sets.push(std::move(j));
        }

        root.set("screensets", std::move(sets));
        root.set("screenset", m_state.screenset);
    }

    if (!m_state.groups.empty())
    {
        Json groups { Json::Array() };

        for (const Group &g : m_state.groups)
        {
            Json j { Json::Object() };
            j.set("id", g.id);
            j.set("name", g.name);
            j.set("on", g.on);
            j.set("editing", g.editing);
            j.set("automation", g.automation);
            j.set("volume", g.volume);
            j.set("mute", g.mute);
            j.set("pan", g.pan);
            j.set("solo", g.solo);
            j.set("record", g.record);
            j.set("sends", g.sends);
            groups.push(std::move(j));
        }

        root.set("groups", std::move(groups));
    }

    // Each audio file once. Those in the project's folder (or below it) by their relative path, so
    // the folder can be moved
    std::map<const Source*, int> sourceIds;
    Json sources { Json::Array() };

    for (const auto &t : m_state.tracks)
        for (const auto &r : t.regions)
            for (const Source *source : RegionSources(r))
                if (!sourceIds.contains(source))
                {
                    const int id { int(sourceIds.size()) + 1 };
                    sourceIds[source] = id;
                    std::error_code ec;
                    fs::path rel { fs::relative(source->path, dir, ec) };
                    const bool inside { !ec && !rel.empty() && *rel.begin() != ".." };
                    Json s { Json::Object() };
                    s.set("id", id);
                    s.set("file", inside ? rel.generic_string() : source->path.string());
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
        else if (t.folder())
            jt.set("kind", "folder");
        else if (t.aux())
            jt.set("kind", t.sum ? "summing" : "aux");

        if (!t.portBuses.empty())
        {
            Json ports { Json::Array() };

            for (const int b : t.portBuses)
                ports.push(b);

            jt.set("portBuses", ports);
        }

        // In a stack: its main track's place among the tracks
        if (t.stack)
            jt.set("stack", trackIndex(t.stack));

        if (stackMain(t) && !t.stackOpen)
            jt.set("stackOpen", false);

        jt.set("color", t.color);
        if (!t.icon.empty())
            jt.set("icon", t.icon);

        if (!t.drummer.empty())
            jt.set("drummer", t.drummer);
        jt.set("gainDb", double(t.gainDb));
        jt.set("pan", double(t.pan));
        jt.set("mute", t.mute);
        jt.set("solo", t.solo);

        if (t.recordEnabled)
            jt.set("recordEnabled", true);

        if (t.inputMonitoring)
            jt.set("inputMonitoring", true);
        jt.set("height", double(t.height));

        if (t.groove)
            jt.set("groove", true);

        // Flex: its button, its mode and the mode's parameters
        if (t.flexOn || t.flexMode != FlexMode::Off || t.flexParams != FlexParams {})
        {
            Json jf { Json::Object() };
            const FlexParams &fp { t.flexParams };
            jf.set("on", t.flexOn);
            jf.set("mode", FlexModeKeys[int(t.flexMode)]);
            jf.set("fillGaps", fp.fillGaps);
            jf.set("decay", double(fp.decay));
            jf.set("sliceLength", double(fp.sliceLength));
            jf.set("loopLength", double(fp.loopLength));
            jf.set("loopDecay", double(fp.loopDecay));
            jf.set("loopOffset", double(fp.loopOffset));
            jf.set("percussive", fp.percussive);
            jf.set("complex", fp.complex);
            jf.set("grainSize", double(fp.grainSize));
            jf.set("crossfade", double(fp.crossfade));
            jf.set("formantTrack", double(fp.formantTrack));
            jf.set("formantShift", double(fp.formantShift));
            jt.set("flex", std::move(jf));
        }

        if (!t.notes.empty())
            jt.set("notes", t.notes);

        if (t.matchGroove)
            jt.set("matchGroove", true);

        if (!t.groups.empty())
        {
            Json groups { Json::Array() };

            for (const int g : t.groups)
                groups.push((long long)g);

            jt.set("groups", std::move(groups));
        }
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

                // A Drummer region: its settings (its notes are generated from them)
                if (r.drummer)
                    jr.set("drummer", DrummerToJson(r.drummerParams));
                else
                    jr.set("notes", NotesToJson(r.notes));
            }
            else if (r.takeFolder())
            {
                // Its takes, and its comps' sections by take (their index)
                const auto indexOf { [&r](uint64_t take){
                    for (size_t k = 0; k < r.takes.size(); k++)
                        if (r.takes[k].id == take)
                            return (long long)k;
                    return -1LL;
                } };

                Json takes { Json::Array() };

                for (const Take &take : r.takes)
                {
                    Json jt { Json::Object() };
                    jt.set("name", take.name);
                    jt.set("source", sourceIds[take.source.get()]);
                    jt.set("start", (long long)take.start);
                    jt.set("offset", (long long)take.offset);
                    jt.set("length", (long long)take.length);
                    takes.push(std::move(jt));
                }

                Json comps { Json::Array() };

                for (const Comp &c : r.comps)
                {
                    Json jc { Json::Object() };
                    jc.set("name", c.name);
                    Json sections { Json::Array() };

                    for (const CompSection &sec : c.sections)
                    {
                        Json js { Json::Array() };
                        js.push(indexOf(sec.take));
                        js.push((long long)sec.start);
                        js.push((long long)sec.end);
                        sections.push(std::move(js));
                    }

                    jc.set("sections", std::move(sections));
                    comps.push(std::move(jc));
                }

                jr.set("takes", std::move(takes));
                jr.set("comps", std::move(comps));
                jr.set("activeComp", r.activeComp);
                jr.set("activeTake", indexOf(r.activeTake));

                if (r.takesOpen)
                    jr.set("takesOpen", true);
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

            RegionParamsToJson(r, jr);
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
        if (!a.icon.empty())
            ja.set("icon", a.icon);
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
    m_savedScreensets = m_state.screensets;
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

    // "F♯ minor": the tonic, then major or minor
    {
        const std::string key { root["key"].string("C major") };

        for (int i = 11; i >= 0; i--)
        {
            const std::string name { KeyName(i, false) };
            const std::string tonic { name.substr(0, name.find(' ')) };

            if (key.compare(0, tonic.size(), tonic) == 0 && key.size() > tonic.size() && key[tonic.size()] == ' ')
            {
                out.keyRoot = i;
                out.keyMinor = key.find("minor") != std::string::npos;
                break;
            }
        }
    }

    out.endBars = std::clamp(int(root["endBars"].number(0)), 0, 9999);

    if (sscanf(root["signature"].string("4/4").c_str(), "%d/%d", &num, &den) == 2 && num >= 1 && num <= 16 && (den == 2 || den == 4 || den == 8 || den == 16))
    {
        out.sigNum = num;
        out.sigDen = den;
    }

    out.cycle = root["cycle"]["enabled"].boolean();
    out.cycleStart = std::max<int64_t>(0, int64_t(root["cycle"]["start"].number()));
    out.cycleEnd = std::max(out.cycleStart, int64_t(root["cycle"]["end"].number()));
    out.autoView = root["automationShown"].boolean();
    out.flexView = root["flexShown"].boolean();
    out.tempoMode = root["tempoMode"].string() == "keep" ? TempoMode::Keep : root["tempoMode"].string() == "adapt" ? TempoMode::Adapt : TempoMode::Auto;
    out.followImported = root["followImported"].boolean();

    // The global tracks
    for (const Json &j : root["tempoChanges"].items())
        if (const int64_t tick { int64_t(j["tick"].number()) }; tick > 0)
            out.tempoChanges.push_back({ tick, std::clamp(j["bpm"].number(120), 20.0, 400.0) });

    std::stable_sort(out.tempoChanges.begin(), out.tempoChanges.end(), [](const TempoChange &a, const TempoChange &b){ return a.tick < b.tick; });

    for (const Json &j : root["signatureChanges"].items())
    {
        int num { 4 }, den { 4 };

        if (std::sscanf(j["signature"].string("4/4").c_str(), "%d/%d", &num, &den) == 2 && j["bar"].number() > 0)
            out.signatureChanges.push_back({ int64_t(j["bar"].number()), std::clamp(num, 1, 16), den == 2 || den == 8 || den == 16 ? den : 4 });
    }

    std::stable_sort(out.signatureChanges.begin(), out.signatureChanges.end(), [](const SignatureChange &a, const SignatureChange &b){ return a.bar < b.bar; });

    for (const Json &j : root["keyChanges"].items())
    {
        const std::string name { j["key"].string("C major") };

        for (int i = 0; i < 12; i++)
            for (const bool minor : { false, true })
                if (KeyName(i, minor) == name && j["bar"].number() > 0)
                    out.keyChanges.push_back({ int64_t(j["bar"].number()), i, minor });
    }

    // Their ids: given when the project is opened (reset())

    for (const Json &j : root["markers"].items())
    {
        Marker m;
        m.tick = std::max<int64_t>(0, int64_t(j["tick"].number()));
        m.length = std::max<int64_t>(0, int64_t(j["length"].number()));
        m.name = j["name"].string("Marker");
        m.color = std::clamp(int(j["color"].number(-1)), -1, 23);
        out.markers.push_back(std::move(m));
    }

    std::stable_sort(out.markers.begin(), out.markers.end(), [](const Marker &a, const Marker &b){ return a.tick < b.tick; });

    for (const Json &j : root["arrangement"].items())
    {
        Section x;
        x.tick = std::max<int64_t>(0, int64_t(j["tick"].number()));
        x.length = std::max<int64_t>(1, int64_t(j["length"].number(Ppq * 32)));
        x.name = j["name"].string("Verse");
        x.color = std::clamp(int(j["color"].number(0)), 0, 23);
        out.arrangement.push_back(std::move(x));
    }

    std::stable_sort(out.arrangement.begin(), out.arrangement.end(), [](const Section &a, const Section &b){ return a.tick < b.tick; });
    out.globalTracks = root["globalTracks"].boolean();
    out.globalLanes = uint32_t(root["globalLanes"].number(0b1111)) & 0b1111;

    if (const Json &jv { root["varispeed"] }; jv["mode"].string() != "")
    {
        out.varispeed.on = jv["on"].boolean();
        out.varispeed.percent = std::clamp(float(jv["percent"].number()), -50.f, 100.f);
        const std::string mode { jv["mode"].string() };
        out.varispeed.mode = mode == "varispeed" ? Varispeed::Mode::Tape : mode == "varispeedMidi" ? Varispeed::Mode::TapeMidi : Varispeed::Mode::SpeedOnly;
    }
    out.groupsActive = root["groupsActive"].boolean(true);
    out.notes = root["notes"].string();

    for (const Json &j : root["screensets"].items())
    {
        const int number { int(j["number"].number()) };

        if (number < 1 || number > 99)
            continue;

        Screenset set;
        set.name = j["name"].string();
        set.locked = j["locked"].boolean();
        set.library = j["library"].boolean();
        set.inspector = j["inspector"].boolean(true);
        set.quickHelp = j["quickHelp"].boolean();
        set.toolbar = j["toolbar"].boolean();
        set.notePad = j["notePad"].boolean();
        const std::string pane { j["pane"].string() };
        set.pane = pane == "mixer" ? Screenset::Pane::Mixer : pane == "editor" ? Screenset::Pane::Editor : Screenset::Pane::None;
        set.paneHeight = std::clamp(float(j["paneHeight"].number()), 0.f, 4000.f);
        set.pxPerSecond = std::clamp(j["zoom"].number(), 0.0, 100000.0);
        out.screensets[number] = std::move(set);
    }

    out.screenset = std::clamp(int(root["screenset"].number(1)), 1, 99);

    for (const Json &j : root["groups"].items())
    {
        Group g;
        g.id = int(j["id"].number());

        if (g.id < 1 || g.id > 64 || std::ranges::any_of(out.groups, [&g](const Group &x){ return x.id == g.id; }))
            continue;

        g.name = j["name"].string();
        g.on = j["on"].boolean(true);
        g.editing = j["editing"].boolean(true);
        g.automation = j["automation"].boolean(true);
        g.volume = j["volume"].boolean(true);
        g.mute = j["mute"].boolean(true);
        g.pan = j["pan"].boolean();
        g.solo = j["solo"].boolean(true);
        g.record = j["record"].boolean();
        g.sends = j["sends"].boolean();
        out.groups.push_back(g);
    }

    std::ranges::sort(out.groups, {}, &Group::id);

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
        else if (jt["kind"].string() == "folder")
            t.kind = Track::Kind::Folder;
        else if (jt["kind"].string() == "summing" || jt["kind"].string() == "aux")
        {
            t.kind = Track::Kind::Aux;
            t.sum = jt["kind"].string() == "summing";
        }

        for (const Json &b : jt["portBuses"].items())
            t.portBuses.push_back(std::clamp(int(b.number(-1)), -1, BusCount - 1));

        // Its main track's index for now (ids once they're all read)
        if (const int main { int(jt["stack"].number(-1)) }; main >= 0 && size_t(main) < out.tracks.size())
            t.stack = out.tracks[size_t(main)].id;

        t.stackOpen = jt["stackOpen"].boolean(true);
        t.color = std::clamp(int(jt["color"].number()), 0, ColorCount - 1);
        t.icon = jt["icon"].string("");
        t.drummer = t.instrumentTrack() ? jt["drummer"].string("") : "";
        t.gainDb = std::clamp(float(jt["gainDb"].number()), MinGainDb, MaxGainDb);
        t.pan = std::clamp(float(jt["pan"].number()), -1.f, 1.f);
        t.mute = jt["mute"].boolean();
        t.height = std::clamp(float(jt["height"].number(DefaultTrackHeight)), MinTrackHeight, MaxTrackHeight);
        t.groove = jt["groove"].boolean();
        t.matchGroove = !t.groove && jt["matchGroove"].boolean();

        if (const Json &jf { jt["flex"] }; t.kind == Track::Kind::Audio && !jf["mode"].string().empty())
        {
            const FlexParams d;
            FlexParams &fp { t.flexParams };
            const auto num { [&jf](const char *key, float def, float lo, float hi) { return std::clamp(float(jf[key].number(double(def))), lo, hi); } };

            for (int m = 0; m < FlexModeCount; m++)
                if (jf["mode"].string() == FlexModeKeys[m])
                    t.flexMode = FlexMode(m);

            t.flexOn = jf["on"].boolean() && t.flexMode != FlexMode::Off;
            fp.fillGaps = jf["fillGaps"].boolean(d.fillGaps);
            fp.decay = num("decay", d.decay, 0.f, 1.f);
            fp.sliceLength = num("sliceLength", d.sliceLength, 0.1f, 1.f);
            fp.loopLength = num("loopLength", d.loopLength, 0.01f, 0.5f);
            fp.loopDecay = num("loopDecay", d.loopDecay, 0.f, 1.f);
            fp.loopOffset = num("loopOffset", d.loopOffset, 0.f, 0.1f);
            fp.percussive = jf["percussive"].boolean(d.percussive);
            fp.complex = jf["complex"].boolean(d.complex);
            fp.grainSize = num("grainSize", d.grainSize, 0.01f, 0.25f);
            fp.crossfade = num("crossfade", d.crossfade, 0.f, 1.f);
            fp.formantTrack = num("formantTrack", d.formantTrack, 0.f, 1.f);
            fp.formantShift = num("formantShift", d.formantShift, -12.f, 12.f);
        }
        t.notes = jt["notes"].string();

        for (const Json &g : jt["groups"].items())
            if (const int id { int(g.number()) }; id >= 1 && id <= 64 && std::ranges::find(t.groups, id) == t.groups.end())
                t.groups.push_back(id);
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

                if (const Json &jd { jr["drummer"] }; jd.isObject())
                {
                    r.drummer = true;
                    r.drummerParams = DrummerFromJson(jd);
                }

                RegionParamsFromJson(jr, r);
                t.regions.emplace_back(std::move(r));
                continue;
            }

            if (t.instrumentTrack())
                continue;

            // A take folder: its takes (those whose file is there), its comps
            if (jr["takes"].isArray())
            {
                Region r;
                r.id = id++;
                r.name = jr["name"].string("Take Folder");

                for (const Json &jt : jr["takes"].items())
                {
                    Take take;
                    take.id = id++;
                    take.name = jt["name"].string("Take");

                    if (const auto found { sources.find(int(jt["source"].number())) }; found != sources.end())
                    {
                        take.source = found->second;
                        take.start = std::max<int64_t>(0, int64_t(jt["start"].number()));
                        take.offset = std::clamp<int64_t>(int64_t(jt["offset"].number()), 0, take.source->frames - 1);
                        take.length = std::clamp<int64_t>(int64_t(jt["length"].number()), 1, take.source->frames - take.offset);
                    }

                    r.takes.push_back(std::move(take)); // Kept without its file: the comps refer to it by index
                }

                const auto takeAt { [&r](const Json &j) -> uint64_t {
                    const long long k { (long long)j.number(-1) };
                    return k >= 0 && k < (long long)r.takes.size() ? r.takes[size_t(k)].id : 0;
                } };

                for (const Json &jc : jr["comps"].items())
                {
                    Comp c;
                    c.name = jc["name"].string("Comp");

                    for (const Json &js : jc["sections"].items())
                    {
                        const auto items { js.items() };

                        if (items.size() == 3)
                            if (const uint64_t take { takeAt(items[0]) }; take && items[2].number() > items[1].number())
                                c.sections.push_back({ take, int64_t(items[1].number()), int64_t(items[2].number()) });
                    }

                    r.comps.push_back(std::move(c));
                }

                std::erase_if(r.takes, [](const Take &take){ return !take.source; });

                if (r.takes.empty())
                    continue;

                for (Comp &c : r.comps)
                    std::erase_if(c.sections, [&r](const CompSection &sec){ return !r.take(sec.take); });

                r.activeComp = std::clamp(int(jr["activeComp"].number(-1)), -1, int(r.comps.size()) - 1);
                r.activeTake = takeAt(jr["activeTake"]);

                if (!r.take(r.activeTake))
                    r.activeTake = r.takes.back().id;

                r.takesOpen = jr["takesOpen"].boolean();
                r.position = std::max<int64_t>(0, int64_t(jr["position"].number()));
                r.offset = std::clamp<int64_t>(int64_t(jr["offset"].number()), 0, std::max<int64_t>(0, r.contentLength() - 1));
                r.length = std::clamp<int64_t>(int64_t(jr["length"].number()), 1, std::max<int64_t>(1, r.contentLength() - r.offset));
                r.gainDb = std::clamp(float(jr["gainDb"].number()), MinGainDb, 24.f);
                RegionParamsFromJson(jr, r);
                r.reverse = false;
                t.regions.emplace_back(std::move(r));
                continue;
            }

            const auto it { sources.find(int(jr["source"].number())) };

            if (it == sources.end())
                continue;

            // Whatever the file says, a region never reads outside its source
            Region r;
            r.id = id++;
            r.source = it->second;
            r.name = jr["name"].string(r.source->name);
            RegionParamsFromJson(jr, r); // First: its flex markers make its content longer
            r.position = std::max<int64_t>(0, int64_t(jr["position"].number()));
            r.offset = std::clamp<int64_t>(int64_t(jr["offset"].number()), 0, r.contentLength() - 1);
            r.length = std::clamp<int64_t>(int64_t(jr["length"].number()), 1, r.contentLength() - r.offset);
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
        if (t.instrumentTrack() || t.folder() || t.aux())
            t.stereo = true;
        else if (const std::string channels { jt["channels"].string() }; !channels.empty())
            t.stereo = channels == "stereo";
        else
            t.stereo = std::any_of(t.regions.begin(), t.regions.end(), [](const Region &r){ return r.source && r.source->channels == 2; });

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
        a.icon = ja["icon"].string("");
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
    m_savedScreensets = m_state.screensets;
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

    for (const Marker &m : m_state.markers)
        m_nextId = std::max(m_nextId, m.id + 1);

    for (const Section &x : m_state.arrangement)
        m_nextId = std::max(m_nextId, x.id + 1);

    // Read from a file: they have none yet
    for (Marker &m : m_state.markers)
        if (!m.id)
            m.id = newId();

    for (Section &x : m_state.arrangement)
        if (!x.id)
            x.id = newId();

    for (auto *list : { &m_state.tracks, &m_state.auxes })
        for (auto &t : *list)
            loadPlugins(t.plugins);

    for (auto &t : m_state.tracks)
        loadInstrument(t);

    loadPlugins(m_state.masterPlugins);
    syncParams();
    syncDrummers();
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

std::unique_ptr<MixSnapshot> Project::makeSnapshot(bool complete) const
{
    auto snap { std::make_unique<MixSnapshot>() };
    snap->sampleRate = m_state.sampleRate;
    snap->framesPerBeat = framesPerBeat();
    snap->beatsPerBar = m_state.sigNum;

    // The metronome's beats: a piece from each tempo or signature change
    {
        const TimeMap &map { timeMap() };
        std::vector<int64_t> starts { 0 };

        for (const TempoChange &c : m_state.tempoChanges)
            starts.push_back(c.tick);

        for (const SignatureChange &c : m_state.signatureChanges)
            starts.push_back(map.barTick(c.bar));

        std::sort(starts.begin(), starts.end());
        starts.erase(std::unique(starts.begin(), starts.end()), starts.end());

        for (const int64_t tick : starts)
        {
            const int64_t bar { map.barAt(double(tick)) };
            int num, den;
            map.signatureOf(bar, num, den);
            snap->clicks.push_back({ map.frameAt(double(tick)), double(tick), map.framesPerTickAt(double(tick)),
                                     double(map.barTick(bar)), double(Ppq * 4 / den), num });
        }
    }
    snap->master = masterParams;
    snap->tracks.reserve(m_state.tracks.size());

    const auto channel { [this, &snap](const Track &t) {
        MixTrack mt;
        mt.id = t.id;
        mt.params = t.params;
        mt.stereo = t.stereo;
        mt.output = t.output;

        if (t.output.kind == Route::Bus)
            snap->useBus(t.output.index);

        for (const Send &s : t.sends)
        {
            mt.sends.push_back({ s.bus, s.mode, s.params });
            snap->useBus(s.bus);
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

    const Groove grooveTiming { groove() };

    for (const auto &t : m_state.tracks)
    {
        // Main tracks: a folder plays nothing (its controls reach its subtracks), a summing stack is an aux
        if (t.folder() || t.aux())
            continue;

        MixTrack mt { channel(t) };

        if (t.stack)
            if (const Track *main { track(t.stack) }; main && main->folder())
                mt.vca = main->params;

        if (t.instrumentTrack())
        {
            // Its instrument plays the notes of its MIDI regions, converted to frames at the tempo
            mt.instrument = t.instrument.instance;
            mt.stereo = true;

            // A multi-output instrument: its other outputs to their auxes' buses
            if (mt.instrument)
                for (size_t i = 0; i < t.portBuses.size() && i + 1 < mt.instrument->outputPorts(); i++)
                {
                    const int b { t.portBuses[i] };
                    mt.portBuses.push_back(b >= 0 && b < BusCount ? b : -1);

                    if (b >= 0 && b < BusCount)
                        snap->useBus(b);
                }
            snap->hasPlugins |= mt.instrument != nullptr;

            for (const auto &r : t.regions)
            {
                if (!r.midi || r.length <= 0 || r.muted || (m_soloRegion && r.id != m_soloRegion))
                    continue;

                // Delayed (or early): the whole region, as if it was moved
                const int64_t delay { std::max(regionDelay(r), -r.position) };
                MixMidiRegion mr;
                mr.position = r.position + delay;
                mr.offset = r.offset;
                mr.length = r.length;
                mr.end = std::max(r.end(), soundingEnd(t, r)) + delay;
                const std::vector<Note> played { playedNotes(t, r, &grooveTiming) };
                mr.notes.reserve(played.size());

                for (const Note &n : played)
                {
                    MixNote mn;
                    mn.start = contentFrame(r, n.start);
                    mn.end = std::max(mn.start + 1, contentFrame(r, n.end()));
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

        // Take folders play their comps: a region for each piece of a take, crossfaded where they
        // meet. Flexed regions play their audio as rendered with their markers and notes
        std::vector<Region> expanded;
        const bool folders { std::any_of(t.regions.begin(), t.regions.end(), [](const Region &r){ return r.takeFolder(); }) };
        const bool flexed { t.flexActive() };

        if (folders || flexed)
            for (const Region &r : t.regions)
            {
                if (!r.takeFolder())
                {
                    expanded.push_back(flexed ? flexedRegion(t, r, complete) : r);
                    continue;
                }

                for (Region &piece : compRegions(r, compCrossfade()))
                    expanded.push_back(std::move(piece));
            }

        const std::vector<Region> &regions { folders || flexed ? expanded : t.regions };
        mt.regions.reserve(regions.size());

        constexpr int64_t ClickFade { 64 }; // The shortest fade: no clicks at a region's ends
        const auto shapeOf { [](FadeType type) {
            return type == FadeType::EqualPower ? MixRegion::Shape::EqualPower : type == FadeType::SCurve ? MixRegion::Shape::SCurve : MixRegion::Shape::Linear;
        } };

        for (size_t i = 0; i < regions.size(); i++)
        {
            const Region &r { regions[i] };

            if (r.length <= 0 || !r.source || r.muted || (m_soloRegion && r.id != m_soloRegion))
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
            mr.reverse = r.reverse;
            mr.fadeIn = std::min(std::max(ClickFade, r.fadeIn), mr.length);
            mr.fadeOut = std::min(std::max(ClickFade, r.fadeOut), mr.length);
            mr.inCurve = float(r.fadeInCurve) / 99.f;
            mr.outCurve = float(r.fadeOutCurve) / 99.f;
            mr.inShape = mr.outShape = MixRegion::Shape::Curve;

            if (r.fadeIn <= 0)
                mr.inShape = MixRegion::Shape::Linear;

            if (r.fadeOut <= 0)
                mr.outShape = MixRegion::Shape::Linear;

            // A crossfade with the region before: it starts earlier, if its source has more before
            // it, fading in over the same span the other one fades out
            if (i > 0)
            {
                const Region &prev { regions[i - 1] };

                if (!prev.muted && !prev.loop && prev.fadeOut > 0 && prev.fadeOutType != FadeType::Out && prev.source &&
                    std::abs(r.position - prev.end()) <= ClickFade && !r.reverse)
                {
                    const int64_t half { prev.fadeOut / 2 };
                    const int64_t before { std::min({ half, r.offset, r.position }) };
                    const int64_t after { std::min(half, prev.source->frames - (prev.offset + prev.length)) };
                    mr.position -= before;
                    mr.offset -= before;
                    mr.length += before;
                    mr.end += before;
                    mr.fadeIn = std::max(ClickFade, before + after > 0 ? before + after : half);
                    mr.inShape = shapeOf(prev.fadeOutType);
                    mr.inCurve = 0.f;
                }
            }

            // A crossfade with the next region: it goes on past its end, if its source has more
            if (!r.loop && r.fadeOut > 0 && r.fadeOutType != FadeType::Out && i + 1 < regions.size())
            {
                const Region &next { regions[i + 1] };

                if (!next.muted && next.source && std::abs(next.position - r.end()) <= ClickFade && !r.reverse)
                {
                    const int64_t half { r.fadeOut / 2 };
                    const int64_t after { std::min(half, r.source->frames - (r.offset + mr.length)) };
                    const int64_t before { std::min({ half, next.offset, next.position }) };
                    mr.length += after;
                    mr.end = mr.position + mr.length;
                    mr.fadeOut = std::max(ClickFade, before + after > 0 ? before + after : half);
                    mr.outShape = shapeOf(r.fadeOutType);
                    mr.outCurve = 0.f;
                }
            }

            // Delayed (or early): as if it was moved
            const int64_t delay { std::max(regionDelay(r), -mr.position) };
            mr.position += delay;
            mr.end += delay;
            mt.regions.emplace_back(std::move(mr));
        }

        std::sort(mt.regions.begin(), mt.regions.end(), [](const MixRegion &a, const MixRegion &b){ return a.position < b.position; });
        snap->tracks.emplace_back(std::move(mt));
    }

    // What flexed regions that are gone played can be let go of
    {
        std::vector<uint64_t> live;

        for (const Track &t : m_state.tracks)
            for (const Region &r : t.regions)
                live.push_back(r.id);

        m_flexCache.keepSlots(live);
    }

    // The auxes, each after those feeding it. Buses that loop can't be ordered: those auxes go
    // last as they are (what reaches a bus already mixed in a block is just lost, never fed back)
    std::vector<std::reference_wrapper<const Track>> auxes { m_state.auxes.begin(), m_state.auxes.end() };

    for (const Track &t : m_state.tracks)
        if (t.aux())
            auxes.emplace_back(t);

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
        const Track &aux { auxes[i].get() };
        MixTrack mt { channel(aux) };

        if (aux.input.kind == Route::Bus)
        {
            mt.inputBus = aux.input.index;
            snap->useBus(mt.inputBus);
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
