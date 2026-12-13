// Project: Smart Tempo (Logic's): the tempo of audio, the project's tempo mode, Flex & Follow

#include <Model/Project.h>
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace LV
{

void Project::setTempoMode(TempoMode mode) noexcept
{
    if (m_state.tempoMode == mode)
        return;

    m_state.tempoMode = mode;
    changed(Tempo);
}

void Project::setFollowImported(bool on) noexcept
{
    if (m_state.followImported == on)
        return;

    m_state.followImported = on;
    changed(Meta);
}

double Project::regionTempo(const Region &region, bool wait) const
{
    if (region.midi || !region.source || region.takeFolder())
        return 0.0;

    if (region.tempo > 0.0)
        return region.tempo;

    const TempoAnalysis *found { m_flexCache.tempo(region.source, m_state.sigNum, wait) };
    return found ? found->bpm : 0.0;
}

const TempoAnalysis *Project::detectedTempo(const Region &region, bool wait) const
{
    if (region.midi || !region.source || region.takeFolder())
        return nullptr;

    return m_flexCache.tempo(region.source, m_state.sigNum, wait);
}

int64_t Project::regionDownbeat(const Region &region, bool wait) const
{
    if (region.midi || !region.source || region.takeFolder())
        return -1;

    if (region.downbeat >= 0)
        return std::min(region.downbeat, region.source->frames - 1);

    const TempoAnalysis *found { m_flexCache.tempo(region.source, m_state.sigNum, wait) };
    return found && found->bpm > 0.0 ? found->downbeat : -1;
}

void Project::setRegionDownbeat(uint64_t regionId, int64_t downbeat, bool undo)
{
    Track *t {};
    Region *r { findRegion(regionId, &t) };

    if (!r || r->midi || !r->source || r->takeFolder())
        return;

    downbeat = downbeat < 0 ? -1 : std::min(downbeat, r->source->frames - 1);

    if (r->downbeat == downbeat)
        return;

    if (undo)
        pushUndo("Set Downbeat");

    r->downbeat = downbeat;

    if (m_state.tempoMode != TempoMode::Keep && r->follow == FlexFollow::Off && std::abs(regionTempo(*r, true) - m_state.tempo) < 0.01)
        alignDownbeat(*t, *r);

    changed(Regions | Flex);
}

void Project::resetRegionTempo(uint64_t regionId)
{
    Region *r { findRegion(regionId) };

    if (!r || (r->tempo == 0.0 && r->downbeat < 0))
        return;

    pushUndo("Reset Smart Tempo");
    m_undoHeld++;
    setRegionTempo({ regionId }, 0.0, false);
    setRegionDownbeat(regionId, -1, false);
    m_undoHeld--;
    changed(Regions | Flex);
}

void Project::alignDownbeat(Track &t, Region &region)
{
    Region *r { &region };
    const int64_t downbeat { regionDownbeat(*r, true) };
    const double tempo { regionTempo(*r, true) };

    if (downbeat < 0 || tempo <= 0.0 || r->locked)
        return;

    // The first bar in it: at the project's tempo it plays as recorded
    const double beat { double(m_state.sampleRate) * 60.0 / tempo };
    const double barInFile { beat * std::max(1, m_state.sigNum) };
    const double first { double(downbeat) + std::ceil((double(r->offset) - double(downbeat)) / barInFile) * barInFile };
    const double at { double(r->position - r->offset) + first };

    // The nearest bar
    const int64_t before { barAtFrame(int64_t(std::floor(at))) };
    const double a { double(barFrame(before)) }, b { double(barFrame(before + 1)) };
    int64_t position { r->position + int64_t(std::llround((at - a <= b - at ? a : b) - at)) };

    // Not before the project's start: what would be is trimmed instead
    if (position < 0)
    {
        r->offset = std::min(r->source->frames - 1, r->offset - position);
        r->length = std::max<int64_t>(1, r->length + position);
        position = 0;
    }

    r->position = position;
    sortRegions(t);
}

void Project::setRegionTempo(const std::vector<uint64_t> &ids, double bpm, bool undo)
{
    bpm = bpm > 0.0 ? std::clamp(bpm, 20.0, 400.0) : 0.0;
    bool pushed { false };

    for (const uint64_t id : ids)
    {
        Region *r { findRegion(id) };

        if (!r || r->midi || !r->source || r->tempo == bpm)
            continue;

        if (!pushed)
        {
            if (undo)
                pushUndo("Region Tempo");

            pushed = true;
        }

        // Following the project's tempo: as long as its audio is at the new speed
        const double before { regionTempo(*r, true) };
        r->tempo = bpm;
        const double after { regionTempo(*r, true) };

        if (r->follow != FlexFollow::Off && before > 0.0 && after > 0.0)
            r->length = std::max<int64_t>(1, int64_t(std::llround(double(r->length) * after / before)));
    }

    if (pushed)
        changed(Regions | Flex);
}

void Project::setFlexFollow(const std::vector<uint64_t> &ids, FlexFollow follow)
{
    bool pushed { false };

    for (const uint64_t id : ids)
    {
        Track *t {};
        Region *r { findRegion(id, &t) };

        if (!r || r->midi || !r->source || r->takeFolder() || r->follow == follow)
            continue;

        if (!pushed)
        {
            pushUndo("Flex & Follow");
            pushed = true;
        }

        // Like Logic: Flex is turned on for it
        if (follow != FlexFollow::Off && !t->flexActive())
        {
            t->flexOn = true;

            if (t->flexMode == FlexMode::Off)
                t->flexMode = automaticFlexMode(*t);
        }

        r = findRegion(id, &t);
        r->flex = r->flex || follow != FlexFollow::Off;

        // As long as its audio lasts at the project's tempo (or, no longer following, at its own)
        if (const double tempo { regionTempo(*r, true) }; tempo > 0.0 && (r->follow == FlexFollow::Off) != (follow == FlexFollow::Off))
        {
            const double ratio { tempo / m_state.tempo };

            if (follow != FlexFollow::Off)
                r->length = std::max<int64_t>(1, int64_t(std::llround(double(r->length) * ratio)));
            else
                r->length = std::clamp<int64_t>(int64_t(std::llround(double(r->length) / ratio)), 1, r->source->frames - r->offset);
        }

        r->follow = follow;
    }

    if (pushed)
        changed(Regions | Flex | Structure);
}

bool Project::applyRegionTempo(uint64_t regionId)
{
    Track *t {};
    Region *r { findRegion(regionId, &t) };

    if (!r)
        return false;

    const double tempo { std::round(regionTempo(*r, true) * 100.0) / 100.0 };

    if (tempo <= 0.0)
        return false;

    pushUndo("Apply Region Tempo to Project Tempo");
    m_undoHeld++;
    setTempo(tempo);

    // Its downbeat on the nearest bar
    if ((r = findRegion(regionId, &t)))
        alignDownbeat(*t, *r);

    m_undoHeld--;
    changed(Tempo | Regions | Flex);
    return true;
}

void Project::applyProjectTempoToRegions(const std::vector<uint64_t> &ids)
{
    std::vector<uint64_t> audio;

    for (const uint64_t id : ids)
        if (const Region *r { findRegion(id) }; r && !r->midi && r->source)
            audio.push_back(id);

    setRegionTempo(audio, m_state.tempo);
}

bool Project::smartTempoImport(uint64_t regionId, const TempoAnalysis &tempo)
{
    Track *t {};
    Region *r { findRegion(regionId, &t) };

    if (!r || !r->source)
        return false;

    // Found while it was read: not again
    m_flexCache.setTempo(r->source, m_state.sigNum, tempo);

    if (tempo.bpm <= 0.0)
        return false;

    // Auto: Adapt while nothing else in the project keeps time (another region, MIDI or audio)
    bool alone { true };

    for (const auto *list : { &m_state.tracks, &m_state.auxes })
        for (const Track &other : *list)
            for (const Region &x : other.regions)
                if (x.id != regionId)
                    alone = false;

    const bool adapt { m_state.tempoMode == TempoMode::Adapt || (m_state.tempoMode == TempoMode::Auto && alone) };

    if (adapt)
        return applyRegionTempo(regionId);

    if (m_state.followImported)
        setFlexFollow({ regionId }, FlexFollow::On);

    return false;
}

}
