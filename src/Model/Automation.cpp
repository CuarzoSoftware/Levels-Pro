// Project: track automation (see Automation.h)

#include <Model/Project.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace LV
{

AutoLane *Track::lane(const AutoTarget &target) noexcept
{
    for (auto &l : automation)
        if (l.target == target)
            return &l;

    return nullptr;
}

AutoLane *Project::autoLane(uint64_t trackId, const AutoTarget &target) noexcept
{
    Track *t { track(trackId) };

    if (!t)
        return nullptr;

    if (AutoLane *l { t->lane(target) })
        return l;

    AutoLane &l { t->automation.emplace_back() };
    l.target = target;
    return &l;
}

void Project::setAutoView(bool shown) noexcept
{
    if (m_state.autoView == shown)
        return;

    m_state.autoView = shown;
    changed(Automation | Layout);
}

void Project::dropAutomation(Track &t, const AutoTarget &target) noexcept
{
    const auto gone { [&target](const AutoTarget &a){ return a.kind == target.kind && a.id == target.id; } };
    std::erase_if(t.automation, [&gone](const AutoLane &l){ return gone(l.target); });

    if (gone(t.autoShown))
        t.autoShown = {};

    std::erase_if(t.autoSubLanes, gone);

    if (t.autoSubLanes.empty())
        t.autoSubLanesOpen = false;
}

void Project::setAutoMode(uint64_t trackId, AutoMode mode) noexcept
{
    Track *t { track(trackId) };

    if (!t || t->autoMode == mode)
        return;

    t->autoMode = mode;
    changed(Automation);

    for (const uint64_t mate : linkedTracks(trackId, &Group::automation))
        if (Track *o { track(mate) })
            o->autoMode = mode;
}

void Project::setAllAutoModes(AutoMode mode) noexcept
{
    for (auto *list : { &m_state.tracks, &m_state.auxes })
        for (auto &t : *list)
            t.autoMode = mode;

    changed(Automation);
}

void Project::showAutomation(uint64_t trackId, const AutoTarget &target) noexcept
{
    Track *t { track(trackId) };

    if (!t || (t->autoShown == target && !t->autoDisplayOff))
        return;

    t->autoDisplayOff = false;

    // A sub-lane showing it now shows what the track's lane did (they swap, like Logic's)
    for (auto &sub : t->autoSubLanes)
        if (sub == target)
            sub = t->autoShown;

    t->autoShown = target;
    changed(Automation | Layout);
}

void Project::setAutoSubLanesOpen(uint64_t trackId, bool open) noexcept
{
    Track *t { track(trackId) };

    if (!t || t->autoSubLanesOpen == open)
        return;

    t->autoSubLanesOpen = open;

    // Opened with none: one, as adding one picks it
    if (open && t->autoSubLanes.empty())
    {
        t->autoSubLanesOpen = false;
        addAutoSubLane(trackId);
        return;
    }

    changed(Automation | Layout);
}

void Project::addAutoSubLane(uint64_t trackId)
{
    Track *t { track(trackId) };

    if (!t)
        return;

    // A parameter with points that isn't shown yet (like Logic's), or else one that isn't shown at all
    const auto shown { [t](const AutoTarget &target) {
        return target == t->autoShown || std::find(t->autoSubLanes.begin(), t->autoSubLanes.end(), target) != t->autoSubLanes.end();
    } };

    const std::vector<AutoTarget> targets { autoTargets(*t) };
    const AutoTarget *pick { nullptr };

    for (const AutoTarget &target : targets)
        if (!shown(target) && t->automates(target))
        {
            pick = &target;
            break;
        }

    if (!pick)
        for (const AutoTarget &target : targets)
            if (!shown(target))
            {
                pick = &target;
                break;
            }

    t->autoSubLanes.push_back(pick ? *pick : t->autoShown);
    t->autoSubLanesOpen = true;
    changed(Automation | Layout);
}

void Project::setAutoSubLane(uint64_t trackId, size_t index, const AutoTarget &target) noexcept
{
    Track *t { track(trackId) };

    if (!t || index >= t->autoSubLanes.size())
        return;

    t->autoSubLanes[index] = target;
    changed(Automation | Layout);
}

void Project::removeAutoSubLane(uint64_t trackId, size_t index) noexcept
{
    Track *t { track(trackId) };

    if (!t || index >= t->autoSubLanes.size())
        return;

    // Its points stay (the lane only stops being shown)
    t->autoSubLanes.erase(t->autoSubLanes.begin() + long(index));

    if (t->autoSubLanes.empty())
        t->autoSubLanesOpen = false;

    changed(Automation | Layout);
}

void Project::showUsedAutoLanes(uint64_t trackId) noexcept
{
    Track *t { track(trackId) };

    if (!t)
        return;

    std::vector<AutoTarget> used;

    for (const AutoTarget &target : autoTargets(*t))
        if (t->automates(target) && !(target == t->autoShown && !t->autoDisplayOff))
            used.push_back(target);

    if (used.empty())
        return;

    t->autoSubLanes = std::move(used);
    t->autoSubLanesOpen = true;
    changed(Automation | Layout);
}

void Project::moveAutoSubLane(uint64_t trackId, size_t from, size_t to) noexcept
{
    Track *t { track(trackId) };

    if (!t || from >= t->autoSubLanes.size() || to >= t->autoSubLanes.size() || from == to)
        return;

    const AutoTarget moved { t->autoSubLanes[from] };
    t->autoSubLanes.erase(t->autoSubLanes.begin() + long(from));
    t->autoSubLanes.insert(t->autoSubLanes.begin() + long(to), moved);
    changed(Automation | Layout);
}

void Project::commitAutomation(bool sort)
{
    for (auto *list : { &m_state.tracks, &m_state.auxes })
        for (auto &t : *list)
        {
            // Edited while it's off: it plays again (like Logic)
            bool edited { false };

            for (auto &l : t.automation)
            {
                for (auto &pt : l.points)
                {
                    pt.value = std::clamp(pt.value, 0.f, 1.f);
                    pt.frame = std::max<int64_t>(0, pt.frame);
                }

                if (sort)
                    std::stable_sort(l.points.begin(), l.points.end(), [](const AutoPoint &a, const AutoPoint &b){ return a.frame < b.frame; });

                edited |= !l.points.empty();
            }

            if (edited && t.autoMode == AutoMode::Off)
                t.autoMode = AutoMode::Read;
        }

    changed(Automation);
}

void Project::clearAutomation(uint64_t trackId, const AutoTarget &target, bool all)
{
    Track *t { track(trackId) };

    if (!t)
        return;

    const bool any { all ? std::any_of(t->automation.begin(), t->automation.end(), [](const AutoLane &l){ return !l.points.empty(); })
                         : t->automates(target) };

    if (!any)
        return;

    pushUndo();
    t = track(trackId);

    for (auto &l : t->automation)
        if (all || l.target == target)
            l.points.clear();

    changed(Automation);
}

void Project::setAutoLaneOff(uint64_t trackId, const AutoTarget &target, bool off)
{
    Track *t { track(trackId) };
    const AutoLane *l { t ? t->lane(target) : nullptr };

    if (!l || l->off == off)
        return;

    pushUndo();
    track(trackId)->lane(target)->off = off;
    changed(Automation);
}

void Project::setAutoDisplayOff(uint64_t trackId, bool off) noexcept
{
    Track *t { track(trackId) };

    if (!t || t->autoDisplayOff == off)
        return;

    t->autoDisplayOff = off;
    changed(Automation | Layout);
}

bool Project::automationUnder(const std::vector<AutoMove> &moves) const noexcept
{
    for (const AutoMove &m : moves)
        if (const Track *t { track(m.fromTrack) })
            for (const AutoLane &l : t->automation)
                for (const AutoPoint &pt : l.points)
                    if (pt.frame >= m.start && pt.frame < m.end)
                        return true;

    return false;
}

void Project::moveAutomation(const std::vector<AutoMove> &moves, bool copy, int64_t ramp)
{
    // What each lane has under each region, as it was (taken out first: regions moved onto each
    // other's places get what was there before)
    struct Piece
    {
        const AutoMove *move;
        AutoTarget target;
        std::vector<AutoPoint> points; // Where they land
    };

    std::vector<Piece> pieces;

    for (const AutoMove &m : moves)
    {
        const Track *from { track(m.fromTrack) }, *to { track(m.toTrack) };

        if (!from || !to || m.end <= m.start || (m.shift == 0 && from == to))
            continue;

        const std::vector<AutoTarget> targets { autoTargets(*to) };

        for (const AutoLane &l : from->automation)
        {
            // Only points within it move (a region over a flat stretch leaves the lane alone), to a
            // track that has the parameter (volume, pan and mute: any; sends and plug-ins: its own)
            if (std::none_of(l.points.begin(), l.points.end(), [&m](const AutoPoint &pt){ return pt.frame >= m.start && pt.frame < m.end; }))
                continue;

            if (std::find(targets.begin(), targets.end(), l.target) == targets.end())
                continue;

            const bool stepped { autoStepped(*from, l.target) };
            Piece piece { &m, l.target, {} };
            const float first { AutoValueAt(l.points, m.start, stepped) }, last { AutoValueAt(l.points, m.end - 1, stepped) };

            if (std::none_of(l.points.begin(), l.points.end(), [&m](const AutoPoint &pt){ return pt.frame == m.start; }))
                piece.points.push_back({ m.start, first });

            for (const AutoPoint &pt : l.points)
                if (pt.frame >= m.start && pt.frame < m.end)
                    piece.points.push_back({ pt.frame, pt.value, pt.curve, false, pt.step });

            if (piece.points.back().frame < m.end - 1)
                piece.points.push_back({ m.end - 1, last });

            for (AutoPoint &pt : piece.points)
                pt.frame = std::max<int64_t>(0, pt.frame + m.shift);

            pieces.emplace_back(std::move(piece));
        }
    }

    if (pieces.empty())
        return;

    // Out of where they were: the value the lane had where the region started stays there, across
    // the place left (so what comes before doesn't run on: a mute turned off there stays off)
    if (!copy)
        for (const Piece &piece : pieces)
            if (AutoLane *l { autoLane(piece.move->fromTrack, piece.target) })
            {
                const AutoMove &m { *piece.move };
                const Track *t { track(m.fromTrack) };
                const float at { AutoValueAt(l->points, m.start, t && autoStepped(*t, piece.target)) };
                const bool before { std::any_of(l->points.begin(), l->points.end(), [&m](const AutoPoint &pt){ return pt.frame < m.start; }) };
                std::erase_if(l->points, [&m](const AutoPoint &pt){ return pt.frame >= m.start && pt.frame < m.end; });

                // Held across the place left (then what follows it, as it was)
                if (before)
                {
                    l->points.push_back({ m.start, at });

                    if (std::any_of(l->points.begin(), l->points.end(), [&m](const AutoPoint &pt){ return pt.frame >= m.end; }))
                        l->points.push_back({ m.end - 1, at });

                    std::stable_sort(l->points.begin(), l->points.end(), [](const AutoPoint &a, const AutoPoint &b){ return a.frame < b.frame; });
                }
            }

    // Into where they land: what was there before them holds up to them, and comes back after them
    for (Piece &piece : pieces)
    {
        Track *t { track(piece.move->toTrack) };
        AutoLane *l { autoLane(piece.move->toTrack, piece.target) };

        if (!t || !l || piece.points.empty())
            continue;

        const bool stepped { autoStepped(*t, piece.target) };
        const int64_t start { piece.points.front().frame }, end { piece.points.back().frame };
        const int64_t back { end + std::max<int64_t>(1, ramp) };
        const bool wasEmpty { l->points.empty() };
        const float control { autoControlValue(*t, piece.target) };
        const auto old { [&](int64_t frame){ return wasEmpty ? control : AutoValueAt(l->points, frame, stepped); } };
        const bool before { wasEmpty || l->points.front().frame < start };
        const bool after { wasEmpty || l->points.back().frame >= back };
        const float was { old(start) }, then { old(back) };

        std::erase_if(l->points, [start, back](const AutoPoint &pt){ return pt.frame >= start && pt.frame < back; });

        if (wasEmpty && start > 0)
            l->points.push_back({ 0, control });

        if (before && start > 0)
            l->points.push_back({ start, was });

        l->points.insert(l->points.end(), piece.points.begin(), piece.points.end());

        if (after)
            l->points.push_back({ back, then });

        std::stable_sort(l->points.begin(), l->points.end(), [](const AutoPoint &a, const AutoPoint &b){ return a.frame < b.frame; });

        if (t->autoMode == AutoMode::Off)
            t->autoMode = AutoMode::Read;
    }

    changed(Automation);
}

bool Project::hasSelectedAutoPoints() const noexcept
{
    for (const auto *list : { &m_state.tracks, &m_state.auxes })
        for (const auto &t : *list)
            for (const auto &l : t.automation)
                for (const auto &pt : l.points)
                    if (pt.selected)
                        return true;

    return false;
}

void Project::clearAutoSelection() noexcept
{
    bool any { false };

    for (auto *list : { &m_state.tracks, &m_state.auxes })
        for (auto &t : *list)
            for (auto &l : t.automation)
                for (auto &pt : l.points)
                {
                    any |= pt.selected;
                    pt.selected = false;
                }

    if (any)
        onChanged.notify(Automation | Selection);
}

bool Project::deleteSelectedAutoPoints()
{
    if (!hasSelectedAutoPoints())
        return false;

    pushUndo();

    for (auto *list : { &m_state.tracks, &m_state.auxes })
        for (auto &t : *list)
            for (auto &l : t.automation)
                std::erase_if(l.points, [](const AutoPoint &pt){ return pt.selected; });

    changed(Automation);
    return true;
}

void Project::writeAutomation(uint64_t trackId, const AutoTarget &target, int64_t from, int64_t to, const std::vector<AutoPoint> &points)
{
    AutoLane *l { autoLane(trackId, target) };

    if (!l || to < from)
        return;

    std::erase_if(l->points, [from, to](const AutoPoint &pt){ return pt.frame >= from && pt.frame <= to; });

    for (const AutoPoint &pt : points)
    {
        AutoPoint p { pt };
        p.frame = std::clamp(p.frame, from, to);
        p.selected = false;
        l->points.push_back(p);
    }

    std::stable_sort(l->points.begin(), l->points.end(), [](const AutoPoint &a, const AutoPoint &b){ return a.frame < b.frame; });
    changed(Automation);
}

ParamSource *Project::autoSource(const Track &track, const AutoTarget &target, int *index) const
{
    if (index)
        *index = -1;

    if (target.kind != AutoTarget::Kind::Plugin)
        return nullptr;

    ParamSource *source { nullptr };

    if (target.id == 0)
        source = track.instrument.instance.get();
    else
        for (const auto &slot : track.plugins)
            if (slot.id == target.id)
                source = slot.instance.get();

    if (source && index)
        *index = source->paramIndexOf(target.param);

    return source;
}

std::vector<AutoTarget> Project::autoTargets(const Track &track) const
{
    using K = AutoTarget::Kind;
    std::vector<AutoTarget> list { { K::Volume }, { K::Pan }, { K::Mute } };

    for (const Send &s : track.sends)
        list.push_back({ K::Send, s.id });

    const auto params { [&list](const ParamSource *source, uint64_t slotId) {
        if (!source)
            return;

        for (const PluginParam &p : source->params())
            if (!p.hidden && !p.readOnly)
                list.push_back({ K::Plugin, slotId, p.id });
    } };

    if (track.instrumentTrack())
        params(track.instrument.instance.get(), 0);

    for (const auto &slot : track.plugins)
        params(slot.instance.get(), slot.id);

    return list;
}

std::string Project::autoName(const Track &track, const AutoTarget &target) const
{
    using K = AutoTarget::Kind;

    switch (target.kind)
    {
    case K::Volume: return "Volume";
    case K::Pan: return "Pan";
    case K::Mute: return "Mute";
    case K::Send:
        for (const Send &s : track.sends)
            if (s.id == target.id)
                return "Send to " + RouteName({ Route::Bus, s.bus }, false, true);

        return "Send (removed)";
    case K::Plugin:
    {
        int index;
        const ParamSource *source { autoSource(track, target, &index) };
        std::string plugin { target.id == 0 ? track.instrument.name : std::string() };

        for (const auto &slot : track.plugins)
            if (slot.id == target.id)
                plugin = slot.name;

        if (!source || index < 0)
            return (plugin.empty() ? std::string("Plug-in") : plugin) + ": (missing)";

        return plugin + ": " + source->params()[size_t(index)].name;
    }
    }

    return {};
}

bool Project::autoStepped(const Track &track, const AutoTarget &target) const
{
    if (target.kind == AutoTarget::Kind::Mute)
        return true;

    int index;
    const ParamSource *source { autoSource(track, target, &index) };
    return source && index >= 0 && source->params()[size_t(index)].stepped;
}

std::string Project::autoText(const Track &track, const AutoTarget &target, float v) const
{
    using K = AutoTarget::Kind;
    char buf[64];
    v = std::clamp(v, 0.f, 1.f);

    switch (target.kind)
    {
    case K::Volume:
    case K::Send:
    {
        const float db { FaderToDb(v) };

        if (db <= MinGainDb)
            return "-∞ dB";

        snprintf(buf, sizeof(buf), "%.1f dB", std::abs(db) < 0.05f ? 0.0 : double(db));
        return buf;
    }
    case K::Pan:
    {
        // Like the pan knob: -64 … +63, 0 centered
        const int pan { int(std::lround((v * 2.f - 1.f) * 64.f)) };
        snprintf(buf, sizeof(buf), "%+d", std::clamp(pan, -64, 63));
        return pan == 0 ? "0" : buf;
    }
    case K::Mute:
        return v >= 0.5f ? "On" : "Off";
    case K::Plugin:
    {
        int index;
        const ParamSource *source { autoSource(track, target, &index) };

        if (!source || index < 0)
            break;

        const PluginParam &p { source->params()[size_t(index)] };
        double value { p.min + double(v) * (p.max - p.min) };

        if (p.stepped)
            value = std::round(value);

        return source->paramText(size_t(index), value);
    }
    }

    snprintf(buf, sizeof(buf), "%.2f", double(v));
    return buf;
}

float Project::autoControlValue(const Track &track, const AutoTarget &target) const
{
    using K = AutoTarget::Kind;

    switch (target.kind)
    {
    case K::Volume: return DbToFader(track.gainDb);
    case K::Pan: return (track.pan + 1.f) * 0.5f;
    case K::Mute: return track.mute ? 1.f : 0.f;
    case K::Send:
        for (const Send &s : track.sends)
            if (s.id == target.id)
                return DbToFader(s.levelDb);

        return -1.f;
    case K::Plugin:
    {
        int index;
        const ParamSource *source { autoSource(track, target, &index) };

        if (!source || index < 0)
            return -1.f;

        const PluginParam &p { source->params()[size_t(index)] };
        return p.max > p.min ? float(std::clamp((source->paramValue(size_t(index)) - p.min) / (p.max - p.min), 0.0, 1.0)) : 0.f;
    }
    }

    return -1.f;
}

void Project::setAutoControlValue(uint64_t trackId, const AutoTarget &target, float v)
{
    using K = AutoTarget::Kind;
    Track *t { track(trackId) };

    if (!t)
        return;

    v = std::clamp(v, 0.f, 1.f);

    switch (target.kind)
    {
    case K::Volume: setTrackGain(trackId, FaderToDb(v)); break;
    case K::Pan: setTrackPan(trackId, v * 2.f - 1.f); break;
    case K::Mute: setTrackMute(trackId, v >= 0.5f); break;
    case K::Send: setSendLevel(trackId, target.id, FaderToDb(v)); break;
    case K::Plugin:
    {
        int index;
        ParamSource *source { autoSource(*t, target, &index) };

        if (!source || index < 0)
            break;

        const PluginParam &p { source->params()[size_t(index)] };
        source->setParam(size_t(index), p.min + double(v) * (p.max - p.min));

        if (controlMoved)
            controlMoved(trackId, target, v);
        break;
    }
    }
}

}
