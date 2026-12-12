#include <Model/Project.h>
#include <algorithm>

using namespace LV;

/* -------------------------------------------- Groups ------------------------------------------- */

const Group *Project::group(int id) const noexcept
{
    for (const Group &g : m_state.groups)
        if (g.id == id)
            return &g;

    return nullptr;
}

int Project::addGroup()
{
    int id { 1 };

    while (group(id))
        id++;

    if (id > 64)
        return 0;

    pushUndo();
    Group g;
    g.id = id;
    const auto at { std::find_if(m_state.groups.begin(), m_state.groups.end(), [id](const Group &x){ return x.id > id; }) };
    m_state.groups.insert(at, g);
    changed(MixerCh);
    return id;
}

void Project::setGroupSettings(const Group &settings)
{
    for (Group &g : m_state.groups)
        if (g.id == settings.id)
        {
            pushUndo();
            g = settings;
            changed(MixerCh | Selection);
            return;
        }
}

void Project::deleteGroup(int id)
{
    if (!group(id))
        return;

    pushUndo();
    std::erase_if(m_state.groups, [id](const Group &g){ return g.id == id; });

    for (Track &t : m_state.tracks)
        std::erase(t.groups, id);

    changed(MixerCh);
}

void Project::setTrackGroup(uint64_t trackId, int id, bool member)
{
    Track *t { track(trackId) };

    if (!t || (id != 0 && !group(id)))
        return;

    if (id == 0)
    {
        if (t->groups.empty())
            return;

        pushUndo();
        t->groups.clear();
    }
    else
    {
        const bool in { std::ranges::find(t->groups, id) != t->groups.end() };

        if (in == member)
            return;

        pushUndo();

        if (member)
        {
            t->groups.push_back(id);
            std::ranges::sort(t->groups);
        }
        else
            std::erase(t->groups, id);
    }

    changed(MixerCh);
}

void Project::setGroupsActive(bool active)
{
    if (m_state.groupsActive == active)
        return;

    m_state.groupsActive = active;
    changed(MixerCh);
}

std::vector<uint64_t> Project::linkedTracks(uint64_t trackId, bool Group::*setting) const
{
    std::vector<uint64_t> out { setting ? groupMates(trackId, setting) : std::vector<uint64_t> {} };

    if (trackSelected(trackId))
    {
        const auto selected { selectedTrackIds() };

        if (selected.size() > 1)
            for (const uint64_t id : selected)
                if (id != trackId && std::ranges::find(out, id) == out.end())
                    out.push_back(id);
    }

    return out;
}

std::vector<uint64_t> Project::groupMates(uint64_t trackId, bool Group::*setting) const
{
    std::vector<uint64_t> out;
    const Track *t { track(trackId) };

    if (!t || t->groups.empty() || !m_state.groupsActive || groupClutch)
        return out;

    for (const int id : t->groups)
    {
        const Group *g { group(id) };

        if (!g || !g->on || !(g->*setting))
            continue;

        for (const Track &o : m_state.tracks)
            if (o.id != trackId && std::ranges::find(o.groups, id) != o.groups.end() && std::ranges::find(out, o.id) == out.end())
                out.push_back(o.id);
    }

    return out;
}
