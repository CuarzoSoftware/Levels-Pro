#include <Model/Project.h>
#include <Audio/AudioFile.h>
#include <cmath>
#include <map>
#include <unordered_set>

using namespace LV;

/* -------------------------------------------- Groove ------------------------------------------- */

Project::Groove Project::groove() const
{
    Groove g;
    const Track *gt {};

    for (const Track &t : m_state.tracks)
        if (t.groove)
            gt = &t;

    if (!gt)
        return g;

    for (const Region &r : gt->regions)
    {
        if (r.muted || r.length <= 0)
            continue;

        const int64_t origin { framesToTicks(r.position - r.offset) + r.delay };

        if (r.midi)
        {
            int64_t from, to;
            contentTicks(r, from, to);

            for (const Note &n : r.notes)
                if (n.start >= from && n.start < to)
                    g.onsets.push_back(origin + n.start);
        }
        else if (r.source)
        {
            // Its attacks: the transients Flex finds (found now the first time, then kept), where
            // they play (flexed: Flex & Follow, its markers)
            const std::vector<Transient> *transients { m_flexCache.transients(r.source, true) };
            const Warp warp { regionWarp(*gt, r, true) };

            for (const Transient &t : transients ? *transients : std::vector<Transient> {})
            {
                const int64_t at { warp.identity() ? t.frame : int64_t(std::llround(warp.dst(double(t.frame)))) };

                if (t.strength >= TransientThreshold && at >= r.offset && at < r.offset + r.length)
                    g.onsets.push_back(framesToTicks(r.position - r.offset + at) + r.delay);
            }
        }
    }

    std::sort(g.onsets.begin(), g.onsets.end());
    g.onsets.erase(std::unique(g.onsets.begin(), g.onsets.end()), g.onsets.end());

    if (g.onsets.empty())
        return g;

    // The template: how far each 16th of the bar is played from the grid, on average
    constexpr int64_t Sixteenth { Ppq / 4 };
    const int64_t barTicks { Ppq * 4 * m_state.sigNum / std::max(1, m_state.sigDen) };
    const size_t slots { size_t(std::max<int64_t>(1, barTicks / Sixteenth)) };
    std::vector<double> sum(slots, 0.0);
    std::vector<int> count(slots, 0);

    for (const int64_t at : g.onsets)
    {
        const int64_t grid { int64_t(std::llround(double(at) / double(Sixteenth))) };
        const int64_t inBar { ((grid * Sixteenth) % barTicks + barTicks) % barTicks };
        const size_t slot { size_t(inBar / Sixteenth) % slots };
        sum[slot] += double(at - grid * Sixteenth);
        count[slot]++;
    }

    g.slots.assign(slots, NAN);

    for (size_t i = 0; i < slots; i++)
        if (count[i] > 0)
            g.slots[i] = sum[i] / count[i];

    return g;
}

int64_t Project::GrooveTick(int64_t tick, const Groove &groove) noexcept
{
    constexpr int64_t Sixteenth { Ppq / 4 };
    const auto &onsets { groove.onsets };
    const int64_t grid { int64_t(std::llround(double(tick) / double(Sixteenth))) * Sixteenth };
    auto it { std::lower_bound(onsets.begin(), onsets.end(), grid - Sixteenth / 2) };
    int64_t target { INT64_MIN };

    // A hit of the groove track near that grid point, the nearest one
    for (; it != onsets.end() && *it <= grid + Sixteenth / 2; ++it)
        if (target == INT64_MIN || std::abs(*it - grid) < std::abs(target - grid))
            target = *it;

    // None there: where the groove plays that 16th of the bar, on average
    if (target == INT64_MIN && !groove.slots.empty())
    {
        const int64_t barTicks { Sixteenth * int64_t(groove.slots.size()) };
        const size_t slot { size_t(((grid % barTicks + barTicks) % barTicks) / Sixteenth) };

        if (!std::isnan(groove.slots[slot]))
            target = grid + int64_t(std::llround(groove.slots[slot]));
    }

    return target;
}

Project::NoteTime Project::grooveTime(const Track &track, const Region &region, const Note &note, const Groove &groove) const noexcept
{
    if (!matchesGroove(track) || groove.empty())
        return { note.start, note.length };

    const int64_t origin { framesToTicks(region.position - region.offset) };
    const int64_t target { GrooveTick(origin + note.start, groove) };
    const int64_t base { target == INT64_MIN ? note.start : target - origin };
    return { base + note.grooveShift, std::max<int64_t>(1, note.length + note.grooveExtend) };
}

void Project::placeNote(const Track &track, const Region &region, Note &note, const Note &pressed, NoteTime time,
                        const Groove &groove, bool flex) const noexcept
{
    time.length = std::max<int64_t>(1, time.length);

    if (!matchesGroove(track) || groove.empty())
    {
        note.start = std::max<int64_t>(0, time.start);
        note.length = time.length;
        return;
    }

    if (flex)
    {
        // Where the groove plays it: its own timing (the original) stays
        Note base { pressed };
        base.grooveShift = base.grooveExtend = 0;
        const NoteTime grooved { grooveTime(track, region, base, groove) };
        note.start = pressed.start;
        note.length = pressed.length;
        note.grooveShift = time.start - grooved.start;
        note.grooveExtend = time.length - pressed.length;
        return;
    }

    // Its own timing, by as much (what was edited where the groove plays it stays edited)
    const NoteTime was { grooveTime(track, region, pressed, groove) };
    note.start = std::max<int64_t>(0, pressed.start + time.start - was.start);
    note.length = std::max<int64_t>(1, pressed.length + time.length - was.length);
    note.grooveShift = pressed.grooveShift;
    note.grooveExtend = pressed.grooveExtend;
}

void Project::setGrooveTrack(uint64_t id)
{
    const Track *t { track(id) };

    if (id && (!t || t->aux()))
        return;

    pushUndo();

    for (Track &other : m_state.tracks)
    {
        other.groove = other.id == id;

        if (other.groove)
            other.matchGroove = false;
    }

    changed(Structure | Regions);
}

void Project::setMatchGroove(uint64_t id, bool match)
{
    Track *t { track(id) };

    if (!t || t->aux() || t->groove || t->matchGroove == match)
        return;

    pushUndo();
    t->matchGroove = match;

    // Audio follows the groove through Flex (Logic's): turned on if it isn't
    if (match && t->kind == Track::Kind::Audio && !t->flexActive())
    {
        t->flexOn = true;

        if (t->flexMode == FlexMode::Off)
            t->flexMode = automaticFlexMode(*t);
    }

    changed(Structure | Regions | Flex);
}

/* ------------------------------------------- Quantize ------------------------------------------ */

int64_t Project::QuantizeTick(int64_t tick, const QuantizeGrid &grid, int swing, int strength, int64_t range) noexcept
{
    if (grid.ticks <= 0)
        return tick;

    // The nearest point: every second one of the main grid moved by the swing
    const auto nearest { [tick](int64_t step, double swingOffset) {
        const int64_t k0 { int64_t(std::floor(double(tick) / double(step))) };
        int64_t best { tick }, bestDistance { INT64_MAX };

        for (int64_t k = k0 - 1; k <= k0 + 2; k++)
        {
            const int64_t at { k * step + ((k & 1) ? int64_t(std::llround(swingOffset)) : 0) };
            const int64_t distance { std::abs(at - tick) };

            if (distance < bestDistance)
            {
                best = at;
                bestDistance = distance;
            }
        }

        return best;
    } };

    int64_t target { nearest(grid.ticks, double(swing - 50) / 50.0 * double(grid.ticks)) };

    if (grid.alt > 0)
        if (const int64_t other { nearest(grid.alt, 0.0) }; std::abs(other - tick) < std::abs(target - tick))
            target = other;

    const int64_t d { target - tick };

    if ((range > 0 && std::abs(d) <= range) || (range < 0 && std::abs(d) > -range))
        return tick;

    return tick + int64_t(std::llround(double(d) * std::clamp(strength, 0, 100) / 100.0));
}

std::vector<Note> Project::playedNotes(const Track &track, const Region &region, const Groove *groove) const
{
    std::vector<Note> notes { region.notes };
    const int64_t origin { framesToTicks(region.position - region.offset) };
    Groove own;

    if (track.matchGroove && !track.groove && !groove)
    {
        own = this->groove();
        groove = &own;
    }

    // Timing: the groove track's (as edited there), or the region's Quantize
    if (track.matchGroove && !track.groove && groove && !groove->empty())
    {
        for (Note &n : notes)
        {
            const NoteTime time { grooveTime(track, region, n, *groove) };
            n.start = time.start;
            n.length = time.length;
        }
    }
    else if (region.quantize > 0 && region.quantize < QuantizeGridCount)
        for (Note &n : notes)
            n.start = QuantizeTick(origin + n.start, QuantizeGrids[region.quantize], region.qSwing, region.qStrength, region.qRange) - origin;

    std::stable_sort(notes.begin(), notes.end(), [](const Note &a, const Note &b){ return a.start < b.start; });

    // Q-Flam: the notes of a chord one after another, from the lowest (or the highest)
    if (region.qFlam != 0)
        for (size_t i = 0; i < notes.size();)
        {
            size_t j { i };

            while (j < notes.size() && notes[j].start == notes[i].start)
                j++;

            std::sort(notes.begin() + long(i), notes.begin() + long(j), [up = region.qFlam > 0](const Note &a, const Note &b){
                return up ? a.pitch < b.pitch : a.pitch > b.pitch; });

            for (size_t k = i; k < j; k++)
                notes[k].start += int64_t(k - i) * std::abs(region.qFlam);

            i = j;
        }

    // Pitch and velocity
    const float dynamics { DynamicsValues[std::clamp(region.dynamics, 0, int(std::size(DynamicsValues)) - 1)] };
    const bool fixed { region.dynamics == 0 };

    for (Note &n : notes)
    {
        const int pitch { int(n.pitch) + region.transpose };
        n.pitch = uint8_t(std::clamp(pitch, 0, 127));
        n.selected = pitch < 0 || pitch > 127; // Out of range: dropped below
        float v { fixed ? 64.f : 64.f + (float(n.velocity) - 64.f) * dynamics };
        v += float(region.velocity);
        n.velocity = uint8_t(std::clamp(int(std::lround(v)), 1, 127));
    }

    std::erase_if(notes, [](const Note &n){ return n.selected; });

    // Gate Time
    const int gate { std::clamp(region.gate, 0, int(std::size(GateValues)) - 1) };

    if (gate != GateDefault)
    {
        std::stable_sort(notes.begin(), notes.end(), [](const Note &a, const Note &b){ return a.start < b.start; });

        for (size_t i = 0; i < notes.size(); i++)
        {
            Note &n { notes[i] };

            if (gate == 0)
                n.length = Ppq / 32;
            else if (GateValues[gate] < 0.f)
            {
                // Legato: up to the next note that starts later
                size_t k { i + 1 };

                while (k < notes.size() && notes[k].start <= n.start)
                    k++;

                if (k < notes.size())
                    n.length = notes[k].start - n.start;
            }
            else
                n.length = std::max<int64_t>(1, int64_t(std::llround(double(n.length) * GateValues[gate])));
        }
    }

    std::stable_sort(notes.begin(), notes.end(), [](const Note &a, const Note &b){ return a.start < b.start; });
    return notes;
}

/* --------------------------------------------- Edit -------------------------------------------- */

std::vector<uint64_t> Project::selectedRegionIds() const
{
    std::vector<uint64_t> ids;

    for (const Track &t : m_state.tracks)
        for (const Region &r : t.regions)
            if (r.selected)
                ids.push_back(r.id);

    return ids;
}

void Project::editRegions(const std::vector<uint64_t> &ids, const std::function<void(Track &, Region &)> &edit, bool undo)
{
    const std::vector<uint64_t> which { ids.empty() ? selectedRegionIds() : ids };

    if (which.empty())
        return;

    const std::unordered_set<uint64_t> set { which.begin(), which.end() };

    if (undo)
        pushUndo();

    for (Track &t : m_state.tracks)
        for (Region &r : t.regions)
            if (set.contains(r.id))
            {
                edit(t, r);

                // Take folders are never looped nor reversed (Logic's aren't)
                if (r.takeFolder())
                {
                    r.loop = r.reverse = false;
                    r.loopSpan = 0;
                }
            }

    for (Track &t : m_state.tracks)
        sortRegions(t);

    changed(Regions);
}

bool Project::splitRegions(const std::vector<uint64_t> &ids, const std::vector<int64_t> &frames)
{
    const std::unordered_set<uint64_t> set { ids.begin(), ids.end() };
    bool undoPushed { false };

    for (Track &t : m_state.tracks)
        for (size_t i = 0; i < t.regions.size(); i++)
        {
            if (!set.contains(t.regions[i].id))
                continue;

            // At each frame inside it, in order: the right piece is the next one cut
            std::vector<int64_t> at { frames };
            std::sort(at.begin(), at.end());

            for (const int64_t frame : at)
            {
                const Region &r { t.regions[i] };

                if (frame <= r.position || frame >= r.end())
                    continue;

                if (!undoPushed)
                {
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

int Project::joinRegions(const std::vector<uint64_t> &ids, std::string &error)
{
    const std::unordered_set<uint64_t> set { ids.begin(), ids.end() };
    bool undoPushed { false };
    int made { 0 };

    for (Track &t : m_state.tracks)
    {
        std::vector<size_t> which;

        for (size_t i = 0; i < t.regions.size(); i++)
            if (set.contains(t.regions[i].id))
                which.push_back(i);

        // Take folders are flattened first (Logic's Join asks to)
        if (which.size() < 2 || std::any_of(which.begin(), which.end(), [&t](size_t i){ return t.regions[i].takeFolder(); }))
        {
            if (which.size() >= 2)
                error = "Take folders can't be joined: flatten them first.";

            continue;
        }

        const Region &first { t.regions[which.front()] };
        int64_t end { 0 };

        for (const size_t i : which)
            end = std::max(end, t.regions[i].end());

        Region joined { first };
        joined.id = newId();
        joined.selected = true;
        joined.loop = false;
        joined.loopSpan = 0;
        joined.offset = 0;
        joined.length = end - first.position;

        if (first.midi)
        {
            // Every region's notes where they play, from the first one's start
            joined.notes.clear();

            for (const size_t i : which)
            {
                const Region &r { t.regions[i] };
                int64_t from, to;
                contentTicks(r, from, to);
                const int64_t shift { contentOrigin(r) - framesToTicks(first.position) };

                for (Note n : r.notes)
                    if (n.start >= from && n.start < to)
                    {
                        n.start += shift;
                        n.selected = false;
                        joined.notes.push_back(n);
                    }
            }

            std::stable_sort(joined.notes.begin(), joined.notes.end(), [](const Note &a, const Note &b){ return a.start < b.start; });
        }
        else
        {
            // Pieces of one file in a row, as they are: the piece of the file they make up
            bool contiguous { true };

            for (size_t k = 0; k < which.size(); k++)
            {
                const Region &r { t.regions[which[k]] };
                contiguous &= r.source == first.source && !r.reverse && r.gainDb == first.gainDb && r.fadeIn == 0 && r.fadeOut == 0 &&
                              r.offset - first.offset == r.position - first.position && r.delay == first.delay;
            }

            if (contiguous)
            {
                joined.offset = first.offset;
                joined.length = std::min(joined.length, first.source->frames - first.offset);
            }
            else
            {
                // Mixed into a new file: each region as it plays (gain, fades, backwards)
                int channels { 1 };

                for (const size_t i : which)
                    if (t.regions[i].source && t.regions[i].source->channels > 1)
                        channels = 2;

                std::vector<std::vector<float>> data(size_t(channels), std::vector<float>(size_t(joined.length), 0.f));

                for (const size_t i : which)
                {
                    const Region &r { t.regions[i] };

                    if (!r.source || r.muted)
                        continue;

                    const float gain { DbToGain(r.gainDb) };
                    const int64_t length { std::min(r.length, r.source->frames - r.offset) };

                    for (int ch = 0; ch < channels; ch++)
                    {
                        const float *src { r.source->channel(ch) };
                        float *dst { data[size_t(ch)].data() + (r.position - first.position) };

                        for (int64_t k = 0; k < length; k++)
                        {
                            float g { gain };

                            if (k < r.fadeIn)
                                g *= FadeGain(float(k) / float(r.fadeIn), MixRegion::Shape::Curve, float(r.fadeInCurve) / 99.f);

                            if (length - 1 - k < r.fadeOut)
                                g *= FadeGain(float(length - 1 - k) / float(r.fadeOut), MixRegion::Shape::Curve, float(r.fadeOutCurve) / 99.f);

                            dst[k] += src[r.offset + (r.reverse ? length - 1 - k : k)] * g;
                        }
                    }
                }

                // Its file: next to the project's audio, or with the recordings of a project not saved yet
                std::error_code ec;
                const std::filesystem::path folder { m_path.empty() ? UnsavedRecordingsDir() / "Joined" : m_path.parent_path() / AudioFolder };
                std::filesystem::create_directories(folder, ec);
                std::filesystem::path file { folder / (first.name + ".wav") };

                for (int n = 2; std::filesystem::exists(file, ec); n++)
                    file = folder / (first.name + "-" + std::to_string(n) + ".wav");

                std::vector<const float*> pointers;

                for (const auto &ch : data)
                    pointers.push_back(ch.data());

                if (!WriteWav(file, pointers.data(), channels, joined.length, m_state.sampleRate, WavFormat::Float32, error))
                    continue;

                auto source { Source::FromSamples(std::move(data), m_state.sampleRate, first.name) };
                source->path = file;
                joined.source = source;
                joined.gainDb = 0.f;
                joined.fadeIn = joined.fadeOut = 0;
                joined.fadeOutType = FadeType::Out;
                joined.reverse = false;
                joined.delay = 0;
            }
        }

        if (!undoPushed)
        {
            pushUndo();
            undoPushed = true;
        }

        // In place of the first one; the others go
        const std::unordered_set<uint64_t> gone { [&]{
            std::unordered_set<uint64_t> g;
            for (const size_t i : which) g.insert(t.regions[i].id);
            return g; }() };

        t.regions[which.front()] = std::move(joined);
        const uint64_t keep { t.regions[which.front()].id };
        std::erase_if(t.regions, [&gone, keep](const Region &r){ return r.id != keep && gone.contains(r.id); });
        made++;
    }

    if (made)
        changed(Regions | Selection);
    else if (error.empty())
        error = "Select two regions or more on a track to join them.";

    return made;
}

void Project::slipRegions(const std::vector<uint64_t> &ids, int64_t frames)
{
    const std::unordered_set<uint64_t> set { ids.begin(), ids.end() };

    for (Track &t : m_state.tracks)
        for (Region &r : t.regions)
        {
            if (!set.contains(r.id))
                continue;

            if (r.midi)
            {
                // The notes move (a MIDI region's content has no end)
                const int64_t ticks { ticksBetween(r.position, r.position + frames) };

                for (Note &n : r.notes)
                    n.start += ticks;
            }
            else if (r.source)
                r.offset = std::clamp<int64_t>(r.offset - frames, 0, std::max<int64_t>(0, r.source->frames - r.length));
        }

    changed(Regions | Notes);
}

void Project::rotateRegions(const std::vector<uint64_t> &ids, int64_t ticks)
{
    const std::unordered_set<uint64_t> set { ids.begin(), ids.end() };

    for (Track &t : m_state.tracks)
        for (Region &r : t.regions)
        {
            if (!set.contains(r.id) || !r.midi)
                continue;

            int64_t from, to;
            contentTicks(r, from, to);
            const int64_t span { std::max<int64_t>(1, to - from) };

            for (Note &n : r.notes)
                if (n.start >= from && n.start < from + span)
                    n.start = from + (((n.start - from + ticks) % span) + span) % span;

            std::stable_sort(r.notes.begin(), r.notes.end(), [](const Note &a, const Note &b){ return a.start < b.start; });
        }

    changed(Regions | Notes);
}

void Project::deleteRegions(const std::vector<uint64_t> &ids)
{
    const std::unordered_set<uint64_t> set { ids.begin(), ids.end() };
    bool any { false };

    for (const Track &t : m_state.tracks)
        for (const Region &r : t.regions)
            any |= set.contains(r.id);

    if (!any)
        return;

    pushUndo();

    for (Track &t : m_state.tracks)
        std::erase_if(t.regions, [&set](const Region &r){ return set.contains(r.id); });

    changed(Regions | Selection);
}

void Project::renameRegion(uint64_t id, const std::string &name)
{
    const Region *r { findRegion(id) };

    if (!r || r->name == name || name.empty())
        return;

    editRegions({ id }, [&name](Track &, Region &region){ region.name = name; });
}

std::vector<uint64_t> Project::splitRange(const std::vector<uint64_t> &tracks, int64_t from, int64_t to, bool undo)
{
    std::vector<uint64_t> inside;

    if (to <= from)
        return inside;

    const std::unordered_set<uint64_t> set { tracks.begin(), tracks.end() };
    bool undoPushed { !undo };

    for (Track &t : m_state.tracks)
    {
        if (!set.contains(t.id))
            continue;

        for (size_t i = 0; i < t.regions.size(); i++)
            for (const int64_t at : { from, to })
            {
                const Region &r { t.regions[i] };

                if (at <= r.position || at >= r.end())
                    continue;

                if (!undoPushed)
                {
                    pushUndo();
                    undoPushed = true;
                }

                splitRegion(t, i, at);

                // At the start: the piece after it is the one to split at the end
                if (at == from)
                    i++;
            }

        for (const Region &r : t.regions)
            if (r.position >= from && r.end() <= to)
                inside.push_back(r.id);
    }

    if (undoPushed && undo)
        changed(Regions | Selection);

    return inside;
}

void Project::deleteRange(const std::vector<uint64_t> &tracks, int64_t from, int64_t to)
{
    pushUndo();
    const std::vector<uint64_t> inside { splitRange(tracks, from, to, false) };
    const std::unordered_set<uint64_t> set { inside.begin(), inside.end() };

    for (Track &t : m_state.tracks)
        std::erase_if(t.regions, [&set](const Region &r){ return set.contains(r.id); });

    changed(Regions | Selection);
}

void Project::setSoloRegion(uint64_t id) noexcept
{
    if (m_soloRegion == id)
        return;

    m_soloRegion = id;
    changed(Regions);
}
