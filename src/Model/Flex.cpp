// Project: Flex Time and Flex Pitch (see Audio/Flex.h)

#include <Model/Project.h>
#include <algorithm>
#include <cmath>

namespace LV
{

void Project::setFlexView(bool shown) noexcept
{
    if (m_state.flexView == shown)
        return;

    m_state.flexView = shown;
    changed(Flex | Layout);
}

FlexMode Project::automaticFlexMode(const Track &track)
{
    for (const Region &r : track.regions)
    {
        const std::shared_ptr<const Source> source { r.source ? r.source : !r.takes.empty() ? r.takes.back().source : nullptr };

        if (!source)
            continue;

        const std::vector<Transient> *transients { m_flexCache.transients(source, true) };
        const std::shared_ptr<const PitchTrack> pitch { m_flexCache.pitch(source, true) };
        return AutomaticFlexMode(*pitch, *transients, source->frames, source->sampleRate);
    }

    // Nothing to listen to yet: the one that suits most
    return FlexMode::Polyphonic;
}

void Project::setTrackFlex(const std::vector<uint64_t> &ids, bool on)
{
    bool pushed { false };

    for (const uint64_t id : ids)
    {
        Track *t { track(id) };

        if (!t || t->kind != Track::Kind::Audio || t->flexOn == on)
            continue;

        if (!pushed)
        {
            pushUndo(on ? "Flex On" : "Flex Off");
            pushed = true;
        }

        t->flexOn = on;

        // The first time, Logic's Flex Time - Automatic picks the mode
        if (on && t->flexMode == FlexMode::Off)
            t->flexMode = automaticFlexMode(*t);
    }

    if (pushed)
        changed(Flex | Regions);
}

void Project::setFlexMode(const std::vector<uint64_t> &ids, FlexMode mode, bool automatic)
{
    bool pushed { false };

    for (const uint64_t id : ids)
    {
        Track *t { track(id) };

        if (!t || t->kind != Track::Kind::Audio)
            continue;

        const FlexMode m { automatic ? automaticFlexMode(*t) : mode };

        if (t->flexMode == m && t->flexOn == (m != FlexMode::Off))
            continue;

        if (!pushed)
        {
            pushUndo("Flex Mode");
            pushed = true;
        }

        t->flexMode = m;
        t->flexOn = m != FlexMode::Off;
    }

    if (pushed)
        changed(Flex | Regions);
}

void Project::setFlexParams(uint64_t trackId, const FlexParams &params, bool undo)
{
    Track *t { track(trackId) };

    if (!t || t->flexParams == params)
        return;

    if (undo)
        pushUndo("Flex Parameters");

    t->flexParams = params;
    changed(Flex | Regions);
}

/* --------------------------------------------- Markers ------------------------------------------- */

std::vector<int64_t> Project::regionTransients(const Track &track, const Region &region, bool wait) const
{
    std::vector<int64_t> out;
    const std::vector<Transient> *all { m_flexCache.transients(region.source, wait) };

    if (!all)
        return out;

    // Polyphonic's Complex counts the weaker ones too
    const float threshold { track.flexMode == FlexMode::Polyphonic && track.flexParams.complex ? ComplexThreshold : TransientThreshold };

    for (const Transient &t : *all)
        if (t.strength >= threshold)
            out.push_back(t.frame);

    return out;
}

static Warp WarpOf(const std::vector<FlexMarker> &markers)
{
    std::vector<WarpPoint> points;
    points.reserve(markers.size());

    for (const FlexMarker &m : markers)
        points.push_back({ double(m.dst), double(m.src) });

    return Warp(std::move(points));
}

/// Sorted by where they come from, each after the one before in both (what doesn't fit is left out).
static void SortMarkers(std::vector<FlexMarker> &markers)
{
    std::stable_sort(markers.begin(), markers.end(), [](const FlexMarker &a, const FlexMarker &b){ return a.src < b.src; });
    std::vector<FlexMarker> kept;

    for (const FlexMarker &m : markers)
    {
        if (!kept.empty() && (m.src <= kept.back().src || m.dst <= kept.back().dst))
        {
            // An anchor wins over a marker made by hand at the same place
            if (m.anchor && m.src == kept.back().src)
                kept.back() = m;

            continue;
        }

        kept.push_back(m);
    }

    markers = std::move(kept);
}

std::vector<FlexMarker> Project::followMarkers(const Track &track, const Region &region, bool wait) const
{
    std::vector<FlexMarker> out;

    if (region.follow == FlexFollow::Off || !Flexed(track, region))
        return out;

    const double tempo { regionTempo(region, wait) };

    if (tempo <= 0.0)
        return out;

    // As a whole: from its own tempo to the project's, from its start
    const double ratio { tempo / m_state.tempo };
    const double rate { double(m_state.sampleRate) }, offset { double(region.offset) };
    double shift { 0.0 };
    std::vector<std::pair<int64_t, double>> beats; // A hit, where it goes

    if (region.follow != FlexFollow::On)
        if (const int64_t downbeat { regionDownbeat(region, wait) }; downbeat >= 0)
        {
            // Each of its beats (Bars: its downbeats) where its tempo puts it, all of them moved so
            // the first is on the project's nearest beat
            const double beat { rate * 60.0 / tempo };
            const int step { region.follow == FlexFollow::Bars ? std::max(1, m_state.sigNum) : 1 };
            const double first { std::ceil((offset - double(downbeat)) / (beat * step)) * step };
            const double origin { double(region.position - region.offset) };
            const double firstAt { origin + offset + (double(downbeat) + first * beat - offset) * ratio };
            const double projectBeat { framesPerBeat() };
            shift = std::round(firstAt / projectBeat) * projectBeat - firstAt;

            // The hits nearest them (within an eighth of a beat), where it has some
            const std::vector<int64_t> hits { regionTransients(track, region, wait) };
            const double end { offset + double(region.length) / ratio };

            for (double k = first; ; k += step)
            {
                const double ideal { double(downbeat) + k * beat };

                if (ideal >= end)
                    break;

                int64_t src { int64_t(std::llround(ideal)) };
                auto it { std::lower_bound(hits.begin(), hits.end(), int64_t(ideal - beat / 8.0)) };

                for (int64_t best { INT64_MAX }; it != hits.end() && double(*it) <= ideal + beat / 8.0; ++it)
                    if (const int64_t d { std::abs(*it - int64_t(std::llround(ideal))) }; d < best)
                    {
                        best = d;
                        src = *it;
                    }

                beats.emplace_back(src, offset + (ideal - offset) * ratio + shift);
            }
        }

    // Its ends: where they are in the region (the audio moved by the shift)
    const int64_t minGap { int64_t(rate) / 200 };
    const int64_t srcStart { int64_t(std::llround(offset - shift / ratio)) };
    const int64_t srcEnd { int64_t(std::llround(offset + (double(region.length) - shift) / ratio)) };
    out.push_back({ srcStart, region.offset, true });

    for (const auto &[src, dst] : beats)
    {
        const int64_t d { int64_t(std::llround(dst)) };

        if (src > srcStart + minGap && src < srcEnd - minGap && d > region.offset + minGap && d < region.offset + region.length - minGap)
            out.push_back({ src, d, true });
    }

    out.push_back({ srcEnd, region.offset + region.length, true });
    SortMarkers(out);
    return out;
}

std::vector<FlexMarker> Project::baseMarkers(const Track &track, const Region &region, bool wait) const
{
    const std::vector<FlexMarker> follow { followMarkers(track, region, wait) };

    if (follow.empty())
        return region.flexMarkers;

    if (region.flexMarkers.empty())
        return follow;

    // Its own markers, followed: where they put their audio, stretched as Flex & Follow does
    const Warp own { WarpOf(region.flexMarkers) }, followed { WarpOf(follow) };
    std::vector<FlexMarker> out;

    for (const FlexMarker &m : region.flexMarkers)
        out.push_back({ m.src, int64_t(std::llround(followed.dst(double(m.dst)))), m.anchor });

    for (const FlexMarker &m : follow)
        out.push_back({ m.src, int64_t(std::llround(followed.dst(own.dst(double(m.src))))), true });

    SortMarkers(out);
    return out;
}

std::vector<FlexMarker> Project::quantizeMarkers(const Track &track, const Region &region, bool wait) const
{
    std::vector<FlexMarker> out;

    // Matching the groove track: its transients go to the groove's hits, not to the grid
    const bool matching { matchesGroove(track) };

    if (!Flexed(track, region) || (!matching && (region.quantize <= 0 || region.quantize >= QuantizeGridCount)))
        return out;

    const Groove groove { matching ? this->groove() : Groove {} };

    if (matching && groove.empty())
        return out;

    const std::vector<int64_t> transients { regionTransients(track, region, wait) };

    if (transients.empty())
        return out;

    const std::vector<FlexMarker> own { baseMarkers(track, region, wait) };
    const Warp base { WarpOf(own) };
    const int64_t origin { region.position - region.offset };
    const QuantizeGrid &grid { QuantizeGrids[matching ? 0 : region.quantize] };
    const int64_t minGap { int64_t(m_state.sampleRate) / 200 };

    // The region's edges stay where they are, unless it has anchors of its own
    if (own.empty())
    {
        out.push_back({ int64_t(std::llround(base.src(double(region.offset)))), region.offset, true });
        out.push_back({ int64_t(std::llround(base.src(double(region.offset + region.length)))), region.offset + region.length, true });
    }

    for (const int64_t t : transients)
    {
        const int64_t at { int64_t(std::llround(base.dst(double(t)))) };

        if (at <= region.offset + minGap || at >= region.offset + region.length - minGap)
            continue;

        // Not where a marker made by hand is
        if (std::any_of(region.flexMarkers.begin(), region.flexMarkers.end(), [t, minGap](const FlexMarker &m){ return std::abs(m.src - t) < minGap * 2; }))
            continue;

        const int64_t tick { framesToTicks(origin + at) };
        const int64_t q { matching ? GrooveTick(tick, groove) : QuantizeTick(tick, grid, region.qSwing, region.qStrength, region.qRange) };

        if (q == INT64_MIN)
            continue;

        const int64_t dst { ticksToFrames(q) - origin };

        if (dst > region.offset && dst < region.offset + region.length)
            out.push_back({ t, dst, false });
    }

    SortMarkers(out);
    return out;
}

std::vector<FlexMarker> Project::playedMarkers(const Track &track, const Region &region, bool wait) const
{
    std::vector<FlexMarker> all { baseMarkers(track, region, wait) };

    for (const FlexMarker &m : quantizeMarkers(track, region, wait))
        all.push_back(m);

    SortMarkers(all);
    return all;
}

Warp Project::regionWarp(const Track &track, const Region &region, bool wait) const
{
    if (!Flexed(track, region))
        return {};

    return WarpOf(playedMarkers(track, region, wait));
}

void Project::setFlexMarkers(uint64_t regionId, std::vector<FlexMarker> markers, bool undo)
{
    Track *t {};
    Region *r { findRegion(regionId, &t) };

    if (!r || r->midi || r->takeFolder())
        return;

    if (undo)
        pushUndo("Flex Marker");

    // Its Quantize's markers become ones of its own the first time it's edited (as in Logic)
    if (r->quantize > 0 && t->flexActive())
    {
        for (const FlexMarker &m : quantizeMarkers(*t, *r))
            if (std::none_of(markers.begin(), markers.end(), [&m](const FlexMarker &x){ return std::abs(x.src - m.src) < 32; }))
                markers.push_back(m);

        r->quantize = 0;
    }

    // The first markers: the region's edges become anchors (a marker moved stretches up to them)
    const bool anchored { std::any_of(markers.begin(), markers.end(), [](const FlexMarker &m){ return m.anchor; }) };
    const bool manual { std::any_of(markers.begin(), markers.end(), [](const FlexMarker &m){ return !m.anchor; }) };

    if (!manual)
        markers.clear();
    else if (!anchored)
    {
        const Warp now { WarpOf(r->flexMarkers) };
        markers.push_back({ int64_t(std::llround(now.src(double(r->offset)))), r->offset, true });
        markers.push_back({ int64_t(std::llround(now.src(double(r->offset + r->length)))), r->offset + r->length, true });
    }

    SortMarkers(markers);
    r->flexMarkers = std::move(markers);
    changed(Flex | Regions);
}

void Project::deleteFlexMarkers(uint64_t regionId, bool manualOnly)
{
    Region *r { findRegion(regionId) };

    if (!r || (r->flexMarkers.empty() && (manualOnly || r->quantize == 0)))
        return;

    pushUndo(manualOnly ? "Delete Manually Created Flex Markers" : "Delete All Flex Markers");
    r->flexMarkers.clear();

    if (!manualOnly)
        r->quantize = 0;

    changed(Flex | Regions);
}

void Project::sliceAtTransients(const std::vector<uint64_t> &ids)
{
    bool pushed { false };

    for (const uint64_t id : ids)
    {
        Track *t {};
        const Region *r { findRegion(id, &t) };

        if (!r || !r->source || r->takeFolder())
            continue;

        // On a track without Flex: the transients as recorded (Logic finds them for this too)
        Track probe { *t };

        if (!probe.flexActive())
        {
            probe.flexOn = true;
            probe.flexMode = FlexMode::Slicing;
        }

        const Warp warp { regionWarp(probe, *r, true) };
        const int64_t origin { r->position - r->offset };
        std::vector<int64_t> frames;

        for (const int64_t tr : regionTransients(probe, *r, true))
        {
            const int64_t at { origin + int64_t(std::llround(warp.dst(double(tr)))) };

            if (at > r->position && at < r->end())
                frames.push_back(at);
        }

        if (frames.empty())
            continue;

        if (!pushed)
        {
            pushUndo("Slice at Transient Markers");
            pushed = true;
        }

        m_undoHeld++;
        splitRegions({ id }, frames);
        m_undoHeld--;
    }

    if (pushed)
        changed(Regions | Selection);
}

/* ------------------------------------------- Flex Pitch ------------------------------------------ */

std::vector<FlexNote> Project::pitchNotes(const Region &region, bool wait) const
{
    if (!region.pitchNotes.empty() || !region.source)
        return region.pitchNotes;

    std::vector<FlexNote> out;
    const std::shared_ptr<const PitchTrack> pitch { m_flexCache.pitch(region.source, wait) };

    if (!pitch)
        return out;

    for (const DetectedNote &d : pitch->notes)
    {
        FlexNote n;
        n.start = d.start;
        n.end = d.end;
        n.detected = n.pitch = d.pitch;
        out.push_back(n);
    }

    return out;
}

std::vector<FlexNote> Project::soundingNotes(const Region &region, bool wait) const
{
    std::vector<FlexNote> notes { pitchNotes(region, wait) };

    // Pitch Correction: each note pulled that much of the way to the scale
    if (region.pitchCorrection > 0)
        for (FlexNote &n : notes)
        {
            const float target { ScalePitch(n.pitch, region.scaleQuantize, region.scaleRoot) };
            n.pitch += (target - n.pitch) * float(std::clamp(region.pitchCorrection, 0, 100)) / 100.f;
        }

    std::stable_sort(notes.begin(), notes.end(), [](const FlexNote &a, const FlexNote &b){ return a.start < b.start; });
    return notes;
}

void Project::setPitchNotes(uint64_t regionId, std::vector<FlexNote> notes, bool undo)
{
    Region *r { findRegion(regionId) };

    if (!r || r->midi)
        return;

    if (undo)
        pushUndo("Flex Pitch");

    std::stable_sort(notes.begin(), notes.end(), [](const FlexNote &a, const FlexNote &b){ return a.start < b.start; });
    r->pitchNotes = std::move(notes);
    changed(Flex | Regions);
}

uint64_t Project::createMidiFromFlexPitch(uint64_t trackId)
{
    const Track *t { track(trackId) };

    if (!t || t->kind != Track::Kind::Audio)
        return 0;

    // Each region's notes as MIDI, from the region's start (in ticks)
    struct Part { int64_t position, length; std::vector<Note> notes; std::string name; };
    std::vector<Part> parts;

    for (const Region &r : t->regions)
    {
        if (!r.source || r.takeFolder())
            continue;

        Track probe { *t };
        probe.flexOn = true;
        probe.flexMode = FlexMode::Pitch;
        const Warp warp { regionWarp(probe, r, true) };
        const std::shared_ptr<const PitchTrack> pitch { m_flexCache.pitch(r.source, true) };
        const int64_t origin { r.position - r.offset };
        Part part { r.position, r.length, {}, r.name };

        for (const FlexNote &n : soundingNotes(r, true))
        {
            const int64_t a { std::max(r.position, origin + int64_t(std::llround(warp.dst(double(n.start))))) };
            const int64_t b { std::min(r.end(), origin + int64_t(std::llround(warp.dst(double(n.end))))) };

            if (b <= a)
                continue;

            // The velocity from how loud it is: -40 dBFS 30 … 0 dBFS 127
            float level { 0.f };
            int count { 0 };

            for (int64_t h = n.start / pitch->hop; h <= n.end / pitch->hop && h < int64_t(pitch->level.size()); h++)
            {
                level += pitch->level[size_t(h)];
                count++;
            }

            const float db { count ? GainToDb(level / float(count) * std::pow(10.f, n.gainDb / 20.f)) : -20.f };
            Note note;
            note.start = ticksBetween(r.position, a);
            note.length = std::max<int64_t>(1, ticksBetween(r.position, b) - note.start);
            note.pitch = uint8_t(std::clamp(int(std::lround(n.pitch + n.fine / 100.f)), 0, 127));
            note.velocity = uint8_t(std::clamp(int(std::lround(30.f + (db + 40.f) / 40.f * 97.f)), 1, 127));
            part.notes.push_back(note);
        }

        if (!part.notes.empty())
            parts.push_back(std::move(part));
    }

    if (parts.empty())
        return 0;

    // One step: the track and its regions
    pushUndo("Create MIDI Track from Flex Pitch Data");
    m_undoHeld++;
    selectTrack(trackId);
    const uint64_t id { addTrack({}, Track::Kind::Instrument).id };

    for (Part &p : parts)
        addMidiRegion(id, p.position, p.length, std::move(p.notes), p.name);

    m_undoHeld--;
    changed(Structure | Regions | Selection | Notes);
    return id;
}

/* -------------------------------------------- Rendering ------------------------------------------ */

FlexCache::Rendered Project::flexAudio(const Track &track, const Region &region, bool wait) const
{
    if (!Flexed(track, region))
        return {};

    FlexJob job;
    job.source = region.source;
    job.mode = track.flexMode;
    job.params = track.flexParams;

    // What the modes need first: the transients (slices, what isn't stretched, quantizing) and,
    // for Flex Pitch, the pitch. Not there yet: as recorded, until they are
    const std::vector<Transient> *transients { m_flexCache.transients(region.source, wait) };

    if (!transients)
        return {};

    job.warp = regionWarp(track, region, wait);
    job.transients = regionTransients(track, region, wait);

    if (job.mode == FlexMode::Pitch)
    {
        job.pitchOwner = m_flexCache.pitch(region.source, wait);

        if (!job.pitchOwner)
            return {};

        job.pitch = job.pitchOwner.get();
        job.notes = soundingNotes(region, wait);

        if (std::all_of(job.notes.begin(), job.notes.end(), [](const FlexNote &n){ return n.neutral(); }))
            job.notes.clear();
    }

    if (job.warp.identity() && job.notes.empty())
        return {};

    // Its part of the content, and a second around it (crossfades read past the ends)
    const int64_t pad { int64_t(m_state.sampleRate) };
    job.from = region.offset - pad;
    job.to = region.offset + region.length + pad;
    return m_flexCache.render(job, region.id, wait);
}

Region Project::flexedRegion(const Track &track, const Region &region, bool complete) const
{
    const FlexCache::Rendered audio { flexAudio(track, region, complete) };

    if (!audio.source)
        return region;

    Region r { region };
    r.source = audio.source;
    r.offset = region.offset - audio.from;

    // An older rendering (the new one is on its way) that doesn't cover the region: as recorded meanwhile
    if (r.offset < 0 || r.offset + r.length > audio.source->frames)
        return region;

    r.flexMarkers.clear();
    r.pitchNotes.clear();
    return r;
}

void Project::setVarispeed(const Varispeed &v) noexcept
{
    Varispeed clamped { v };
    clamped.percent = std::clamp(v.percent, -50.f, 100.f);

    if (clamped == m_state.varispeed)
        return;

    m_state.varispeed = clamped;
    changed(Flex);
}

}
