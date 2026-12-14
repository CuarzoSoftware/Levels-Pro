#include <Model/Project.h>
#include <algorithm>

using namespace LV;

/* ----------------------------------------- Track stacks ---------------------------------------- */

bool Project::stackMain(const Track &t) const noexcept
{
    return t.folder() || summingStack(t);
}

std::vector<uint64_t> Project::subtracks(uint64_t mainId) const
{
    std::vector<uint64_t> out;

    for (const Track &t : m_state.tracks)
        if (t.stack == mainId)
            out.push_back(t.id);

    return out;
}

bool Project::trackHidden(const Track &t) const noexcept
{
    if (!t.stack)
        return false;

    const Track *main { track(t.stack) };
    return main && !main->stackOpen;
}

// A bus nothing uses: no aux plays it, nothing goes to it
static int FreeBus(const ProjectState &s)
{
    for (int bus = 0; bus < BusCount; bus++)
    {
        bool used { false };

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

uint64_t Project::createStack(std::vector<uint64_t> ids, bool summing)
{
    // Tracks (not main tracks), in their order
    std::erase_if(ids, [this](uint64_t id){ const Track *t { track(id) }; return !t || trackIndex(id) < 0 || stackMain(*t); });
    std::ranges::sort(ids, {}, [this](uint64_t id){ return trackIndex(id); });
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());

    if (ids.empty())
        return 0;

    const int bus { summing ? FreeBus(m_state) : 0 };

    if (bus < 0)
        return 0;

    pushUndo();
    const int at { trackIndex(ids.front()) };
    std::vector<Track> subs;

    for (const uint64_t id : ids)
    {
        const int i { trackIndex(id) };
        subs.push_back(std::move(m_state.tracks[size_t(i)]));
        m_state.tracks.erase(m_state.tracks.begin() + i);
    }

    Track main;
    main.id = newId();
    main.color = subs.front().color;
    main.stereo = true;
    main.input = { Route::None, 0 };
    main.output = { Route::Master, 0 };

    if (summing)
    {
        // Named like Logic's: "Sum 1", "Sum 2"…
        int n { 1 };

        while (std::ranges::any_of(m_state.tracks, [n](const Track &t){ return t.name == "Sum " + std::to_string(n); }))
            n++;

        main.kind = Track::Kind::Aux;
        main.sum = true;
        main.name = "Sum " + std::to_string(n);
        main.input = { Route::Bus, bus };

        // Where they went (all the same), or Stereo Out
        const Route out { subs.front().output };
        if (std::ranges::all_of(subs, [&out](const Track &t){ return t.output == out; }) && out.kind != Route::Bus)
            main.output = out;
    }
    else
    {
        int n { 1 };

        while (std::ranges::any_of(m_state.tracks, [n](const Track &t){ return t.name == "Folder " + std::to_string(n); }))
            n++;

        main.kind = Track::Kind::Folder;
        main.name = "Folder " + std::to_string(n);
    }

    for (Track &t : subs)
    {
        t.stack = main.id;

        if (summing)
            t.output = { Route::Bus, bus };
    }

    const int pos { std::min(at, int(m_state.tracks.size())) };
    m_state.tracks.insert(m_state.tracks.begin() + pos, std::move(main));
    m_state.tracks.insert(m_state.tracks.begin() + pos + 1, std::make_move_iterator(subs.begin()), std::make_move_iterator(subs.end()));
    m_selectedTrack = m_state.tracks[size_t(pos)].id;
    m_moreTracks.clear();
    syncParams();
    changed(Structure | Regions | Routing | MixerCh | Selection);
    return m_selectedTrack;
}

void Project::flattenStack(uint64_t mainId)
{
    const int i { trackIndex(mainId) };

    if (i < 0 || !stackMain(m_state.tracks[size_t(i)]))
        return;

    pushUndo();
    const Track main { m_state.tracks[size_t(i)] };

    for (Track &t : m_state.tracks)
        if (t.stack == mainId)
        {
            t.stack = 0;

            if (main.aux() && t.output.kind == Route::Bus && main.input == t.output)
                t.output = main.output;
        }

    m_state.tracks.erase(m_state.tracks.begin() + i);

    if (m_selectedTrack == mainId)
        m_selectedTrack = size_t(i) < m_state.tracks.size() ? m_state.tracks[size_t(i)].id : m_state.tracks.empty() ? 0 : m_state.tracks.back().id;

    std::erase(m_moreTracks, mainId);
    syncParams();
    changed(Structure | Regions | Routing | MixerCh | Selection);
}

void Project::setStackOpen(uint64_t mainId, bool open, bool all)
{
    bool any { false };

    for (Track &t : m_state.tracks)
        if ((all ? stackMain(t) : t.id == mainId) && t.stackOpen != open)
        {
            t.stackOpen = open;
            any = true;
        }

    if (!any)
        return;

    // The selected track hidden: its main track instead
    if (const Track *sel { track(m_selectedTrack) }; sel && trackHidden(*sel))
        m_selectedTrack = sel->stack;

    std::erase_if(m_moreTracks, [this](uint64_t id){ const Track *t { track(id) }; return !t || trackHidden(*t); });
    changed(Layout | Structure | Selection);
}

void Project::fixStacks()
{
    auto &tracks { m_state.tracks };

    for (size_t i = 0; i < tracks.size(); i++)
    {
        Track &t { tracks[i] };

        if (stackMain(t))
        {
            t.stack = 0; // Stacks don't nest
            continue;
        }

        // The stack whose range it's in: right after its main track or one of its subtracks
        const uint64_t before { i == 0 ? 0 : stackMain(tracks[i - 1]) ? tracks[i - 1].id : tracks[i - 1].stack };
        const uint64_t after { i + 1 < tracks.size() ? tracks[i + 1].stack : 0 };
        uint64_t stack { 0 };

        if (before && (t.stack == before || after == before))
            stack = before; // Still in its own, or between two subtracks of one

        if (stack == t.stack)
            continue;

        setTrackStack(t, stack);
    }
}

void Project::setTrackStack(Track &t, uint64_t stack)
{
    if (t.stack == stack)
        return;

    // Summing stacks: the bus of the one it joins; Stereo Out leaving one
    const Track *was { t.stack ? track(t.stack) : nullptr };
    const Track *now { stack ? track(stack) : nullptr };

    if (was && was->aux() && t.output == was->input)
        t.output = { Route::Master, 0 };

    if (now && now->aux())
        t.output = now->input;

    t.stack = stack;
}

uint64_t Project::stackAtGap(int gap) const noexcept
{
    const auto &tracks { m_state.tracks };

    if (gap <= 0 || size_t(gap) >= tracks.size())
        return 0;

    const Track &before { tracks[size_t(gap) - 1] }, &after { tracks[size_t(gap)] };
    const uint64_t stack { stackMain(before) ? before.id : before.stack };
    return stack && after.stack == stack ? stack : 0;
}

void Project::moveTracks(std::vector<uint64_t> ids, int gap)
{
    auto &tracks { m_state.tracks };
    gap = std::clamp(gap, 0, int(tracks.size()));

    // Tracks only (not auxes); a main track with its subtracks
    std::vector<uint64_t> moving;

    for (const Track &t : tracks)
    {
        const bool picked { std::ranges::find(ids, t.id) != ids.end() };
        const bool underPicked { t.stack && std::ranges::find(ids, t.stack) != ids.end() };

        if (picked || underPicked)
            moving.push_back(t.id);
    }

    if (moving.empty())
        return;

    // A main track never goes into another stack: past the end of the one it would land in
    const bool movesMain { std::ranges::any_of(moving, [this](uint64_t id){ const Track *t { track(id) }; return t && stackMain(*t); }) };
    uint64_t stack { stackAtGap(gap) };

    if (movesMain && stack)
    {
        while (size_t(gap) < tracks.size() && tracks[size_t(gap)].stack == stack)
            gap++;

        stack = 0;
    }

    // Where they'd go is where they are, in the stack they're in: nothing to do
    {
        const int first { trackIndex(moving.front()) };
        bool together { true };

        for (size_t k = 0; k < moving.size(); k++)
            together &= trackIndex(moving[k]) == first + int(k);

        const bool sameStack { std::ranges::all_of(moving, [&](uint64_t id){
            const Track *t { track(id) }; return stackMain(*t) || std::ranges::find(moving, t->stack) != moving.end() || t->stack == stack; }) };

        if (together && sameStack && gap >= first && gap <= first + int(moving.size()))
            return;
    }

    pushUndo();

    // Taken out, in order; the gap counted without them
    std::vector<Track> block;
    int at { gap };

    for (const uint64_t id : moving)
    {
        const int i { trackIndex(id) };

        if (i < gap)
            at--;

        block.push_back(std::move(tracks[size_t(i)]));
        tracks.erase(tracks.begin() + i);
    }

    at = std::clamp(at, 0, int(tracks.size()));
    tracks.insert(tracks.begin() + at, std::make_move_iterator(block.begin()), std::make_move_iterator(block.end()));

    // Into the stack where they landed, or out of theirs (subtracks of a main track moved with it stay)
    for (size_t k = 0; k < moving.size(); k++)
    {
        Track &t { tracks[size_t(at) + k] };

        if (stackMain(t) || (t.stack && std::ranges::find(moving, t.stack) != moving.end()))
            continue;

        setTrackStack(t, stack);
    }

    fixStacks();
    changed(Structure | Regions | Routing);
}

/* ----------------------------------------- Selection ------------------------------------------- */

std::vector<uint64_t> Project::selectedTrackIds() const
{
    std::vector<uint64_t> out;

    for (const auto *list : { &m_state.tracks, &m_state.auxes })
        for (const Track &t : *list)
            if (trackSelected(t.id))
                out.push_back(t.id);

    return out;
}

bool Project::trackSelected(uint64_t id) const noexcept
{
    return id == m_selectedTrack || std::ranges::find(m_moreTracks, id) != m_moreTracks.end();
}

void Project::selectTrackRange(uint64_t id) noexcept
{
    std::vector<const Track*> order;

    for (const auto *list : { &m_state.tracks, &m_state.auxes })
        for (const Track &t : *list)
            order.push_back(&t);

    const auto at { [&](uint64_t x){ return int(std::ranges::find_if(order, [x](const Track *t){ return t->id == x; }) - order.begin()); } };
    const int to { at(id) }, from { track(m_selectedTrack) ? at(m_selectedTrack) : to };

    if (size_t(to) >= order.size())
        return;

    if (!track(m_selectedTrack))
        m_selectedTrack = id;

    m_moreTracks.clear();

    for (int i = std::min(from, to); i <= std::max(from, to); i++)
        if (order[size_t(i)]->id != m_selectedTrack && !trackHidden(*order[size_t(i)]))
            m_moreTracks.push_back(order[size_t(i)]->id);

    changed(Selection);
}

void Project::toggleTrackSelected(uint64_t id) noexcept
{
    if (!track(id))
        return;

    if (!m_selectedTrack)
        m_selectedTrack = id;
    else if (id == m_selectedTrack)
    {
        // The selected one taken out: another becomes it
        if (m_moreTracks.empty())
            return;

        m_selectedTrack = m_moreTracks.back();
        m_moreTracks.pop_back();
    }
    else if (const auto it { std::ranges::find(m_moreTracks, id) }; it != m_moreTracks.end())
        m_moreTracks.erase(it);
    else
        m_moreTracks.push_back(id);

    changed(Selection);
}
