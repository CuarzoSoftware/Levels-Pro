// The Tracks area's Flex (Logic's Flex view, ⌘F): flexed waveforms, transient and flex markers,
// Flex Pitch's notes and their hotspots, and the Flex tool.

#include <UI/TracksArea.h>
#include <UI/Tools.h>
#include <UI/QuickHelp.h>
#include <Audio/Midi.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkRRect.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>

using namespace LV;
using namespace LV::Theme;
using namespace CZ;

namespace
{

constexpr SkColor TransientLine { 0x58D8D8D8 }; // Faded gray (Logic's transient markers)
constexpr SkColor FlexLine      { 0xF0FFFFFF }; // White
constexpr SkColor FlexHandle    { 0xFFF0922E }; // Orange
constexpr SkColor Compressed    { 0xFF3FC867 }; // Green: the audio plays faster there
constexpr SkColor Expanded      { 0xFFF0922E }; // Orange: slower
constexpr float MarkerReach { 4.f };            // How far from a marker it's grabbed (points)
constexpr float TransientSnap { 8.f };          // A marker made this close to a transient goes on it

// Flex Pitch: the rows of the pitches a region's notes use (at least an octave)
struct PitchRows
{
    float lo { 48.f }, span { 12.f }, top { 0.f }, bottom { 0.f };

    PitchRows(const std::vector<FlexNote> &notes, float top_, float bottom_) noexcept : top(top_), bottom(bottom_)
    {
        if (notes.empty())
            return;

        float a { 127.f }, b { 0.f };

        for (const FlexNote &n : notes)
        {
            const float p { n.pitch + n.fine / 100.f };
            a = std::min({ a, p, n.detected });
            b = std::max({ b, p, n.detected });
        }

        lo = std::floor(a) - 1.f;
        span = std::max(std::ceil(b) + 2.f - lo, 12.f);
        lo -= std::floor((span - (std::ceil(b) + 2.f - lo)) * 0.5f);
    }

    float row() const noexcept { return (bottom - top) / span; }
    float y(float pitch) const noexcept { return bottom - (pitch - lo + 0.5f) * row(); }
};

// A note's bar, and its six hotspots around it
struct NoteShape
{
    SkRect bar;
    SkPoint hot[6];
};

NoteShape ShapeOf(const FlexNote &n, const PitchRows &rows, double x0, double x1)
{
    const float thick { std::clamp(rows.row() * 0.9f, 3.f, 8.f) };
    const float y { rows.y(n.pitch + n.fine / 100.f) };
    NoteShape s;
    s.bar = SkRect::MakeLTRB(float(std::max(x0, -1e6)), y - thick * 0.5f, float(std::min(std::max(x1, x0 + 2.0), 1e6)), y + thick * 0.5f);
    const float l { s.bar.left() + std::min(6.f, s.bar.width() * 0.2f) }, r { s.bar.right() - std::min(6.f, s.bar.width() * 0.2f) };
    const float up { s.bar.top() - 6.f }, down { s.bar.bottom() + 6.f };
    s.hot[0] = { l, up };
    s.hot[1] = { s.bar.centerX(), up };
    s.hot[2] = { r, up };
    s.hot[3] = { l, down };
    s.hot[4] = { s.bar.centerX(), down };
    s.hot[5] = { r, down };
    return s;
}

const char *const HotspotNames[6] { "Pitch Drift (Start)", "Vibrato", "Pitch Drift (End)", "Gain", "Fine Pitch", "Formant Shift" };

std::string HotspotValue(const FlexNote &n, int hot)
{
    char text[48];

    switch (hot)
    {
    case 0: snprintf(text, sizeof(text), "%d %%", int(std::lround(n.driftStart * 100.f))); break;
    case 1: snprintf(text, sizeof(text), "%d %%", int(std::lround(n.vibrato * 100.f))); break;
    case 2: snprintf(text, sizeof(text), "%d %%", int(std::lround(n.driftEnd * 100.f))); break;
    case 3: snprintf(text, sizeof(text), "%+.1f dB", double(n.gainDb)); break;
    case 4: snprintf(text, sizeof(text), "%+d cents", int(std::lround(n.fine))); break;
    default: snprintf(text, sizeof(text), "%+.1f", double(n.formant)); break;
    }

    return text;
}

}

/* -------------------------------------------- Where -------------------------------------------- */

bool Workspace::flexShown(const Track &track) const noexcept
{
    if (m_session.project.flexView() && track.flexActive())
        return true;

    // The Flex tool shows the markers of the region it drags, without the Flex view
    if (m_flexDrag == FlexDrag::Marker && m_flexTool)
        for (const Region &r : track.regions)
            if (r.id == m_flexRegion)
                return true;

    return false;
}

bool Workspace::flexAt(const SkPoint &p, FlexAt &at, bool tool) const
{
    const Project &project { m_session.project };
    const auto &tracks { project.tracks() };
    const int i { trackAt(p.y()) };

    if (i < 0 || i >= int(tracks.size()))
        return false;

    if (Lane lane; laneAt(p.y(), lane) && (lane.sub >= 0 || lane.take >= 0))
        return false;

    const Track &track { tracks[size_t(i)] };

    if (track.kind != Track::Kind::Audio || (!tool && !flexShown(track)))
        return false;

    const float laneY { float(project.trackTop(i) - m_session.scrollY) }, h { project.laneHeight(track) };
    const float top { laneY + 1.f + RegionNameStrip }, bottom { laneY + h - 4.f };

    if (p.y() < top || p.y() > bottom || bottom - top < 8.f)
        return false;

    for (size_t k = 0; k < track.regions.size(); k++)
    {
        const Region &r { track.regions[k] };
        const double x0 { m_session.frameToX(r.position) }, x1 { m_session.frameToX(r.end()) };

        if (p.x() < x0 || p.x() >= x1)
            continue;

        if (!r.source || r.midi || r.takeFolder() || r.reverse)
            return false;

        // The edges still resize it (unless it's the Flex tool)
        if (!tool && (p.x() - x0 < 4.0 || x1 - p.x() < 4.0))
            return false;

        at = {};
        at.region = r.id;
        at.track = i;
        at.wave = SkRect::MakeLTRB(float(x0), top, float(x1), bottom);
        at.upper = p.y() < (top + bottom) * 0.5f;
        at.content = r.offset + m_session.xToFrame(p.x()) - r.position;
        at.pitch = !tool && track.flexMode == FlexMode::Pitch;
        const int64_t origin { r.position - r.offset };

        if (at.pitch)
        {
            const std::vector<FlexNote> notes { project.pitchNotes(r) };
            const Warp warp { project.regionWarp(track, r) };
            const PitchRows rows { notes, top, bottom };

            for (size_t n = 0; n < notes.size(); n++)
            {
                const NoteShape s { ShapeOf(notes[n], rows, m_session.frameToX(origin + int64_t(warp.dst(double(notes[n].start)))),
                                                           m_session.frameToX(origin + int64_t(warp.dst(double(notes[n].end))))) };

                // Its hotspots show on the note under the pointer, or a selected one
                for (int hs = 0; hs < 6; hs++)
                    if (std::abs(s.hot[hs].x() - p.x()) < 5.f && std::abs(s.hot[hs].y() - p.y()) < 5.f && p.x() >= s.bar.left() - 4.f && p.x() <= s.bar.right() + 4.f)
                    {
                        at.note = int(n);
                        at.hotspot = hs;
                        return true;
                    }

                if (s.bar.makeOutset(1.f, 3.f).contains(p.x(), p.y()))
                    at.note = int(n);
            }

            return true;
        }

        // Flex Time: a marker of its own, or a quantize one, under the pointer
        float best { MarkerReach };

        for (size_t m = 0; m < r.flexMarkers.size(); m++)
        {
            const FlexMarker &fm { r.flexMarkers[m] };

            if (fm.anchor)
                continue;

            const float d { float(std::abs(m_session.frameToX(origin + fm.dst) - double(p.x()))) };

            if (d <= best)
            {
                best = d;
                at.marker = int(m);
            }
        }

        if (at.marker < 0 && !tool)
        {
            const std::vector<FlexMarker> q { project.quantizeMarkers(track, r) };

            for (size_t m = 0; m < q.size(); m++)
                if (!q[m].anchor && std::abs(m_session.frameToX(origin + q[m].dst) - double(p.x())) <= MarkerReach)
                    at.quantize = int(m);
        }

        return true;
    }

    return false;
}

/* --------------------------------------------- Draw -------------------------------------------- */

bool Workspace::drawFlexWave(SkCanvas &c, const Track &track, const Region &r, double x0d, float top, float bottom, SkColor color, float width)
{
    const Project &p { m_session.project };

    if (!Project::Flexed(track, r) || r.reverse)
        return false;

    const double framesPerPx { double(p.sampleRate()) / m_session.pxPerSecond };

    // As rendered (what's heard: slices' gaps, pitch and gain too)
    if (const FlexCache::Rendered audio { p.flexAudio(track, r) }; audio.source && audio.current)
    {
        const int64_t offset { r.offset - audio.from };
        m_waves.draw(c, audio.source, x0d - double(offset) / framesPerPx, false, offset, offset + r.length, top, bottom, color, framesPerPx);
        return true;
    }

    // Being rendered: the recording through the warp, a column at a time (it follows a drag at once)
    const Warp warp { p.regionWarp(track, r) };

    if (warp.identity())
        return false;

    const float mid { (top + bottom) * 0.5f }, amp { (bottom - top) * 0.5f };
    const int first { int(std::floor(std::max(x0d, 0.0))) };
    const int last { int(std::ceil(std::min(x0d + double(r.length) / framesPerPx, double(width)))) };
    const int64_t frames { r.source->frames };
    SkPathBuilder path;

    for (int x = first; x < last; x++)
    {
        const double c0 { double(r.offset) + (double(x) - x0d) * framesPerPx };
        const double s0 { warp.src(c0) }, s1 { warp.src(c0 + framesPerPx) };
        const int64_t a { std::clamp<int64_t>(int64_t(std::floor(std::min(s0, s1))), 0, frames) };
        const int64_t b { std::clamp<int64_t>(int64_t(std::ceil(std::max(s0, s1))) + 1, 0, frames) };

        if (b <= a)
            continue;

        float lo { 0.f }, hi { 0.f };
        r.source->peak(a, b, lo, hi);
        const float gain { DbToGain(r.gainDb) };
        lo = std::clamp(lo * gain, -1.f, 1.f);
        hi = std::clamp(hi * gain, -1.f, 1.f);
        path.addRect(SkRect::MakeLTRB(float(x), mid - hi * amp, float(x + 1), std::max(mid - lo * amp, mid - hi * amp + 1.f)));
    }

    SkPaint paint;
    paint.setColor(color);
    c.drawPath(path.detach(), paint);
    return true;
}

void Workspace::drawFlex(SkCanvas &c, const Track &track, const Region &r, double x0d, float top, float bottom, SkColor color, float width)
{
    if (track.flexMode == FlexMode::Pitch && !(m_flexTool && m_flexDrag == FlexDrag::Marker))
    {
        drawFlexPitch(c, track, r, x0d, top, bottom, color, width);
        return;
    }

    const Project &p { m_session.project };
    const double framesPerPx { double(p.sampleRate()) / m_session.pxPerSecond };
    const auto xOf { [&](double content) { return float(x0d + (content - double(r.offset)) / framesPerPx); } };
    const auto inView { [&](float x) { return x >= -2.f && x <= width + 2.f; } };
    Track shown { track };

    // The Flex tool on a track without Flex yet: its markers as Monophonic's would be
    if (!shown.flexActive())
    {
        shown.flexOn = true;
        shown.flexMode = FlexMode::Monophonic;
    }

    const std::vector<FlexMarker> played { p.playedMarkers(shown, r) };
    const Warp warp { [&]{
        std::vector<WarpPoint> points;

        for (const FlexMarker &m : played)
            points.push_back({ double(m.dst), double(m.src) });

        return Warp(std::move(points));
    }() };

    // The stretching on both sides of the marker clicked or dragged: green where the audio is
    // compressed, orange where it's expanded, stronger the more it is
    if (r.id == m_flexRegion)
        for (size_t i = 0; i + 1 < played.size(); i++)
        {
            if (played[i].src != m_flexSrc && played[i + 1].src != m_flexSrc)
                continue;

            const double ds { double(played[i + 1].src - played[i].src) }, dd { double(played[i + 1].dst - played[i].dst) };

            if (ds <= 0.0 || dd <= 0.0 || std::abs(dd / ds - 1.0) < 0.005)
                continue;

            const double ratio { dd / ds };
            const float strength { float(std::min(1.0, std::abs(std::log2(ratio)) * 2.0)) };
            const SkColor tint { ratio < 1.0 ? Compressed : Expanded };
            FillRect(c, SkRect::MakeLTRB(xOf(double(played[i].dst)), top, xOf(double(played[i + 1].dst)), bottom),
                     SkColorSetA(tint, uint8_t(40.f + 70.f * strength)));
        }

    // Transient markers: faded lines where each attack plays
    for (const int64_t t : p.regionTransients(shown, r))
    {
        const double at { warp.dst(double(t)) };

        if (at <= double(r.offset) || at >= double(r.offset + r.length))
            continue;

        const float x { std::round(xOf(at)) };

        if (inView(x))
            FillRect(c, SkRect::MakeXYWH(x, top, 1.f, bottom - top), TransientLine);
    }

    // Quantize markers: white lines without a handle
    for (const FlexMarker &m : p.quantizeMarkers(shown, r))
        if (!m.anchor)
            if (const float x { std::round(xOf(double(m.dst))) }; inView(x))
                FillRect(c, SkRect::MakeXYWH(x, top, 1.f, bottom - top), SkColorSetA(FlexLine, 0xC0));

    // Flex markers: white lines with an orange handle on top
    for (const FlexMarker &m : r.flexMarkers)
    {
        if (m.anchor || m.dst <= r.offset || m.dst >= r.offset + r.length)
            continue;

        const float x { std::round(xOf(double(m.dst))) };

        if (!inView(x))
            continue;

        FillRect(c, SkRect::MakeXYWH(x, top, 1.f, bottom - top), FlexLine);
        SkPathBuilder flag;
        flag.moveTo(x - 4.f, top);
        flag.lineTo(x + 5.f, top);
        flag.lineTo(x + 5.f, top + 5.f);
        flag.lineTo(x + 0.5f, top + 9.f);
        flag.lineTo(x - 4.f, top + 5.f);
        flag.close();
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setColor(FlexHandle);
        c.drawPath(flag.detach(), paint);
    }

    CZ_UNUSED(color)
}

void Workspace::drawFlexPitch(SkCanvas &c, const Track &track, const Region &r, double x0d, float top, float bottom, SkColor color, float width)
{
    const Project &p { m_session.project };
    const std::vector<FlexNote> notes { p.pitchNotes(r) };
    const std::shared_ptr<const PitchTrack> pitch { p.flexCache().pitch(r.source, false) };

    if (notes.empty() || !pitch)
        return;

    const double framesPerPx { double(p.sampleRate()) / m_session.pxPerSecond };
    const Warp warp { p.regionWarp(track, r) };
    const auto xOf { [&](double content) { return x0d + (content - double(r.offset)) / framesPerPx; } };
    const PitchRows rows { notes, top, bottom };

    // The notes: a bar each at the pitch it's moved to, a fainter one where it was sung if it moved
    for (const FlexNote &n : notes)
    {
        const double a { xOf(warp.dst(double(n.start))) }, b { xOf(warp.dst(double(n.end))) };

        if (b < 0.0 || a > double(width))
            continue;

        const NoteShape s { ShapeOf(n, rows, a, b) };

        if (std::abs(n.pitch + n.fine / 100.f - n.detected) > 0.05f)
        {
            const float y { rows.y(n.detected) };
            FillRRect(c, SkRect::MakeLTRB(s.bar.left(), y - 1.f, s.bar.right(), y + 1.f), 1.f, SkColorSetA(color, 0x60));
        }

        const float radius { std::min(3.f, s.bar.height() * 0.5f) };
        FillRRect(c, s.bar.makeOutset(1.f, 1.f), radius + 1.f, 0x90000000);
        FillRRect(c, s.bar, radius, n.selected ? 0xFFFFFFFF : color);

        if (n.selected)
        {
            SkPaint dot;
            dot.setAntiAlias(true);

            for (const SkPoint &h : s.hot)
            {
                dot.setColor(0xFF202020);
                c.drawCircle(h.x(), h.y(), 3.f, dot);
                dot.setColor(0xFFFFFFFF);
                c.drawCircle(h.x(), h.y(), 2.f, dot);
            }
        }
    }

    // The pitch curve: as sung, moved with its note
    SkPathBuilder curve;
    bool down { false };
    const int first { int(std::floor(std::max(x0d, 0.0))) };
    const int last { int(std::ceil(std::min(xOf(double(r.offset + r.length)), double(width)))) };
    size_t k { 0 };

    for (int x = first; x < last; x++)
    {
        const double s { warp.src(double(r.offset) + (double(x) - x0d) * framesPerPx) };
        const float f0 { pitch->at(s) };

        while (k < notes.size() && notes[k].end < int64_t(s))
            k++;

        const FlexNote *n { k < notes.size() && notes[k].start <= int64_t(s) ? &notes[k] : nullptr };

        if (f0 <= 0.f || !n)
        {
            down = false;
            continue;
        }

        const float y { rows.y(f0 + n->pitch + n->fine / 100.f - n->detected) };

        if (down)
            curve.lineTo(float(x), y);
        else
            curve.moveTo(float(x), y);

        down = true;
    }

    SkPaint line;
    line.setAntiAlias(true);
    line.setStyle(SkPaint::kStroke_Style);
    line.setStrokeWidth(1.f);
    line.setColor(SkColorSetA(0xFFFFFFFF, 0xA0));
    c.drawPath(curve.detach(), line);
}

void Workspace::drawFlexOverlay(SkCanvas &c, const SkSize &size)
{
    CZ_UNUSED(size)

    // Where a click would make markers: one in the upper half, three in the lower one
    for (const float x : m_flexGhost)
        if (x >= m_flexGhostWave.left() && x <= m_flexGhostWave.right())
            FillRect(c, SkRect::MakeLTRB(std::round(x), m_flexGhostWave.top(), std::round(x) + 1.f, m_flexGhostWave.bottom()), 0x90FFFFFF);
}

/* -------------------------------------------- Edit --------------------------------------------- */

std::vector<FlexMarker> Workspace::movedMarkers(const Track &track, const Region &r, int index, int64_t dst, bool slide) const
{
    std::vector<FlexMarker> m { m_flexOrigin };

    if (index < 0 || index >= int(m.size()))
        return m;

    const Project &p { m_session.project };
    const int64_t gap { std::max<int64_t>(16, p.sampleRate() / 200) };
    const auto warpOf { [](const std::vector<FlexMarker> &markers, int skip) {
        std::vector<WarpPoint> points;

        for (int i = 0; i < int(markers.size()); i++)
            if (i != skip)
                points.push_back({ double(markers[size_t(i)].dst), double(markers[size_t(i)].src) });

        return Warp(std::move(points));
    } };

    // Option: the marker moves, the audio doesn't (it's tied to what plays there now)
    if (slide)
    {
        const int64_t lo { index > 0 ? m[size_t(index - 1)].dst + gap : r.offset + gap };
        const int64_t hi { index + 1 < int(m.size()) ? m[size_t(index + 1)].dst - gap : r.offset + r.length - gap };
        const int64_t d { std::clamp(dst, lo, std::max(lo, hi)) };
        m[size_t(index)].src = int64_t(std::llround(warpOf(m, index).src(double(d))));
        m[size_t(index)].dst = d;
        return m;
    }

    // Past a neighbour, it jumps to the next transient (the previous one, leftward), where that
    // plays now: the stretch reaches further. Anchors (the region's edges) stop it
    const Warp before { warpOf(m, -1) };
    const std::vector<int64_t> transients { p.regionTransients(track, r) };

    while (index + 1 < int(m.size()) && !m[size_t(index + 1)].anchor && dst >= m[size_t(index + 1)].dst - gap)
    {
        const int64_t from { m[size_t(index + 1)].src };
        const int64_t limit { index + 2 < int(m.size()) ? m[size_t(index + 2)].src : INT64_MAX };
        const auto t { std::find_if(transients.begin(), transients.end(), [&](int64_t x){
            return x > from && x < limit && before.dst(double(x)) > double(dst + gap);
        }) };

        if (t == transients.end())
            m.erase(m.begin() + index + 1);
        else
            m[size_t(index + 1)] = { *t, int64_t(std::llround(before.dst(double(*t)))), false };
    }

    while (index > 0 && !m[size_t(index - 1)].anchor && dst <= m[size_t(index - 1)].dst + gap)
    {
        const int64_t from { m[size_t(index - 1)].src };
        const int64_t limit { index >= 2 ? m[size_t(index - 2)].src : INT64_MIN };
        const auto t { std::find_if(transients.rbegin(), transients.rend(), [&](int64_t x){
            return x < from && x > limit && before.dst(double(x)) < double(dst - gap);
        }) };

        if (t == transients.rend())
            m.erase(m.begin() + --index);
        else
            m[size_t(index - 1)] = { *t, int64_t(std::llround(before.dst(double(*t)))), false };
    }

    const int64_t lo { index > 0 ? m[size_t(index - 1)].dst + gap : r.offset + gap };
    const int64_t hi { index + 1 < int(m.size()) ? m[size_t(index + 1)].dst - gap : r.offset + r.length - gap };
    m[size_t(index)].dst = std::clamp(dst, lo, std::max(lo, hi));
    return m;
}

void Workspace::showFlexMarkerMenu(uint64_t regionId, int marker, const CZInputEvent *event)
{
    if (!m_session.showMenu)
        return;

    Project &project { m_session.project };
    std::vector<MenuItem> items;

    items.push_back({ "Delete Flex Marker", [this, regionId, marker]{
        Project &p { m_session.project };

        if (const Region *r { p.findRegion(regionId) }; r && marker < int(r->flexMarkers.size()))
        {
            std::vector<FlexMarker> m { r->flexMarkers };
            m.erase(m.begin() + marker);
            p.setFlexMarkers(regionId, std::move(m));
        }
    } });

    items.push_back({ "Set to Neutral Position", [this, regionId, marker]{
        Project &p { m_session.project };

        if (const Region *r { p.findRegion(regionId) }; r && marker < int(r->flexMarkers.size()))
        {
            // Where its audio would play without it: it stretches nothing
            std::vector<FlexMarker> m { r->flexMarkers };
            std::vector<WarpPoint> points;

            for (int i = 0; i < int(m.size()); i++)
                if (i != marker)
                    points.push_back({ double(m[size_t(i)].dst), double(m[size_t(i)].src) });

            m[size_t(marker)].dst = int64_t(std::llround(Warp(std::move(points)).dst(double(m[size_t(marker)].src))));
            p.setFlexMarkers(regionId, std::move(m));
        }
    } });

    items.push_back({});
    items.push_back({ "Delete All Flex Markers", [this, regionId]{ m_session.project.deleteFlexMarkers(regionId, false); } });
    items.push_back({ "Delete Manually Created Flex Markers", [this, regionId]{ m_session.project.deleteFlexMarkers(regionId, true); } });
    items.push_back({});
    items.push_back({ "Slice at Transient Markers", [this, regionId]{ m_session.project.sliceAtTransients({ regionId }); } });
    CZ_UNUSED(project)
    m_session.showMenu(items, event);
}

bool Workspace::flexPress(const CZPointerButtonEvent &e, const SkPoint &p, bool twice)
{
    Project &project { m_session.project };
    const bool tool { m_tool == Tool::Flex };

    if (!tool && m_tool != Tool::Pointer && m_tool != Tool::Eraser)
        return false;

    FlexAt at;

    if (!flexAt(p, at, tool))
        return false;

    Track *t {};
    const Region *r { project.findRegion(at.region, &t) };

    if (!r || !t)
        return false;

    if (e.button == BTN_RIGHT)
    {
        if (at.pitch || at.marker < 0)
            return false;

        if (!r->selected)
            project.selectRegion(at.region);

        showFlexMarkerMenu(at.region, at.marker, &e);
        return true;
    }

    if (e.button != BTN_LEFT)
        return false;

    m_flexPress = p;
    m_flexRegion = at.region;
    m_flexMoved = false;
    m_flexTool = tool;
    m_flexSlide = Alt();
    m_flexGhost.clear();

    /* Flex Pitch: the notes and their hotspots */

    if (at.pitch)
    {
        if (at.note < 0 || m_tool == Tool::Eraser)
            return false;

        std::vector<FlexNote> notes { project.pitchNotes(*r) };
        FlexNote &n { notes[size_t(at.note)] };

        // A double click puts the note on the nearest semitone
        if (twice && at.hotspot < 0)
        {
            n.pitch = std::round(n.pitch + n.fine / 100.f);
            n.fine = 0.f;
            project.setPitchNotes(at.region, std::move(notes));
            return true;
        }

        if (at.hotspot < 0 && Shift())
            n.selected = !n.selected;
        else if (!n.selected)
        {
            for (FlexNote &x : notes)
                x.selected = false;

            n.selected = true;
        }

        // Selecting isn't an edit of its own
        if (notes != project.pitchNotes(*r) || std::any_of(notes.begin(), notes.end(), [&](const FlexNote &x){ return x.selected; }))
            project.setPitchNotes(at.region, notes, false);

        m_flexNotes = std::move(notes);
        m_flexIndex = at.note;
        m_flexHot = at.hotspot;
        m_flexDrag = at.hotspot >= 0 ? FlexDrag::Hotspot : FlexDrag::Note;
        grabPointer(true);
        redraw();
        return true;
    }

    /* Flex Time: markers */

    if (m_tool == Tool::Eraser || (twice && at.marker >= 0))
    {
        if (at.marker < 0)
            return false;

        std::vector<FlexMarker> m { r->flexMarkers };
        m.erase(m.begin() + at.marker);
        project.setFlexMarkers(at.region, std::move(m));
        m_flexRegion = 0;
        return true;
    }

    // The Flex tool turns its track's Flex on (Automatic picks the mode the first time)
    if (tool && !t->flexActive())
    {
        project.setTrackFlex({ t->id }, true);
        r = project.findRegion(at.region, &t);

        if (!r || !t->flexActive())
            return false;
    }

    if (!r->selected)
        project.selectRegion(at.region);

    int64_t grabbed { -1 }; // The source frame of the marker dragged

    if (at.marker >= 0)
    {
        grabbed = r->flexMarkers[size_t(at.marker)].src;
        project.pushUndo("Move Flex Marker");
    }
    else if (at.quantize >= 0)
    {
        // A quantize marker grabbed: the region's quantize markers become its own (Quantize off)
        const std::vector<FlexMarker> q { project.quantizeMarkers(*t, *r) };
        grabbed = q[size_t(at.quantize)].src;
        project.setFlexMarkers(at.region, r->flexMarkers);
    }
    else
    {
        // A new marker where it's clicked (on a transient if it's near one) and, in the lower
        // half, on the transients before and after it
        const Warp warp { project.regionWarp(*t, *r, true) };
        const std::vector<int64_t> transients { project.regionTransients(*t, *r, true) };
        const int64_t origin { r->position - r->offset };
        int64_t src { int64_t(std::llround(warp.src(double(at.content)))) }, dst { at.content };
        float best { TransientSnap };

        for (const int64_t tr : transients)
        {
            const int64_t d { int64_t(std::llround(warp.dst(double(tr)))) };
            const float dx { float(std::abs(m_session.frameToX(origin + d) - double(p.x()))) };

            if (dx < best && d > r->offset && d < r->offset + r->length)
            {
                best = dx;
                src = tr;
                dst = d;
            }
        }

        std::vector<FlexMarker> markers { r->flexMarkers };
        const int64_t gap { std::max<int64_t>(16, project.sampleRate() / 200) };
        const auto add { [&](int64_t s, int64_t d) {
            if (d <= r->offset || d >= r->offset + r->length)
                return;

            if (std::none_of(markers.begin(), markers.end(), [&](const FlexMarker &m){ return std::abs(m.src - s) < gap; }))
                markers.push_back({ s, d, false });
        } };

        add(src, dst);

        if (!at.upper)
        {
            const auto next { std::upper_bound(transients.begin(), transients.end(), src + gap) };

            if (next != transients.end())
                add(*next, int64_t(std::llround(warp.dst(double(*next)))));

            const auto prev { std::lower_bound(transients.begin(), transients.end(), src - gap) };

            if (prev != transients.begin())
                add(*(prev - 1), int64_t(std::llround(warp.dst(double(*(prev - 1))))));
        }

        project.setFlexMarkers(at.region, std::move(markers));
        grabbed = src;
    }

    r = project.findRegion(at.region, &t);

    if (!r)
        return false;

    m_flexOrigin = r->flexMarkers;
    m_flexIndex = -1;

    for (int i = 0; i < int(m_flexOrigin.size()); i++)
        if (!m_flexOrigin[size_t(i)].anchor && (m_flexIndex < 0 || std::abs(m_flexOrigin[size_t(i)].src - grabbed) < std::abs(m_flexOrigin[size_t(m_flexIndex)].src - grabbed)))
            m_flexIndex = i;

    if (m_flexIndex < 0)
        return true;

    m_flexGrab = double(at.content - m_flexOrigin[size_t(m_flexIndex)].dst);
    m_flexSrc = m_flexOrigin[size_t(m_flexIndex)].src;
    m_flexDrag = FlexDrag::Marker;
    grabPointer(true);
    redraw();
    return true;
}

void Workspace::flexMove(const SkPoint &p)
{
    Project &project { m_session.project };
    Track *t {};
    const Region *r { project.findRegion(m_flexRegion, &t) };

    if (!r || !t)
        return;

    if (!m_flexMoved && std::abs(p.x() - m_flexPress.x()) < 3.f && std::abs(p.y() - m_flexPress.y()) < 3.f)
        return;

    const bool first { !m_flexMoved };
    m_flexMoved = true;
    m_helpAt = p;

    if (m_flexDrag == FlexDrag::Marker)
    {
        const int64_t origin { r->position - r->offset };
        const int64_t frame { m_session.snapFrame(m_session.xToFrame(p.x()) - int64_t(m_flexGrab) + origin) - origin };
        const std::vector<FlexMarker> moved { movedMarkers(*t, *r, m_flexIndex, frame, m_flexSlide) };
        project.setFlexMarkers(m_flexRegion, moved, false);

        // Option moves its source frame too (else neighbours crossed may go, not it)
        if (m_flexSlide && m_flexIndex < int(moved.size()))
            m_flexSrc = moved[size_t(m_flexIndex)].src;

        // The help tag: where it is, and how much the audio before it is stretched
        r = project.findRegion(m_flexRegion, &t);
        std::string stretch { "—" };

        if (r)
            for (size_t i = 1; i < r->flexMarkers.size(); i++)
                if (r->flexMarkers[i].dst >= frame - 1 && !r->flexMarkers[i].anchor)
                {
                    const double ds { double(r->flexMarkers[i].src - r->flexMarkers[i - 1].src) };
                    const double dd { double(r->flexMarkers[i].dst - r->flexMarkers[i - 1].dst) };
                    char text[32];
                    snprintf(text, sizeof(text), "%.1f %%", ds > 0.0 ? dd / ds * 100.0 : 100.0);
                    stretch = text;
                    break;
                }

        m_helpTag = TagInfo { m_flexSlide ? "Move Flex Marker" : "Flex Marker", { { "Position", barsText(origin + frame, false) }, { "Stretch", stretch } } };
        redrawOverlay();
        return;
    }

    if (m_flexNotes.empty() || m_flexIndex < 0 || m_flexIndex >= int(m_flexNotes.size()))
        return;

    if (first)
        project.pushUndo("Flex Pitch");

    const float laneY { float(project.trackTop(project.trackIndex(t->id)) - m_session.scrollY) };
    const PitchRows rows { m_flexNotes, laneY + 1.f + RegionNameStrip, laneY + project.laneHeight(*t) - 4.f };
    const float up { m_flexPress.y() - p.y() };
    std::vector<FlexNote> notes { m_flexNotes };

    for (FlexNote &n : notes)
    {
        if (!n.selected)
            continue;

        if (m_flexDrag == FlexDrag::Note)
        {
            // By semitones (Logic's), what's fine-tuned keeps its cents
            n.pitch = std::clamp(n.pitch + std::round(up / std::max(rows.row(), 2.f)), 0.f, 127.f);
            continue;
        }

        switch (m_flexHot)
        {
        case 0: n.driftStart = std::clamp(n.driftStart + up / 60.f, 0.f, 1.f); break;
        case 1: n.vibrato = std::clamp(n.vibrato + up / 60.f, 0.f, 2.f); break;
        case 2: n.driftEnd = std::clamp(n.driftEnd + up / 60.f, 0.f, 1.f); break;
        case 3: n.gainDb = std::clamp(std::round((n.gainDb + up * 0.25f) * 10.f) / 10.f, -30.f, 30.f); break;
        case 4: n.fine = std::clamp(std::round(n.fine + up), -50.f, 50.f); break;
        default: n.formant = std::clamp(std::round((n.formant + up * 0.05f) * 10.f) / 10.f, -12.f, 12.f); break;
        }
    }

    project.setPitchNotes(m_flexRegion, notes, false);
    const FlexNote &n { notes[size_t(m_flexIndex)] };

    if (m_flexDrag == FlexDrag::Note)
    {
        char cents[32];
        snprintf(cents, sizeof(cents), "%+d cents", int(std::lround((n.pitch + n.fine / 100.f - std::round(n.pitch + n.fine / 100.f)) * 100.f)));
        m_helpTag = TagInfo { "Flex Pitch", { { "Pitch", NoteName(int(std::lround(n.pitch + n.fine / 100.f))) }, { "Detune", cents } } };
    }
    else
        m_helpTag = TagInfo { "Flex Pitch", { { HotspotNames[m_flexHot], HotspotValue(n, m_flexHot) } } };

    redrawOverlay();
}

void Workspace::flexRelease()
{
    m_flexDrag = FlexDrag::None;
    m_flexNotes.clear();
    m_flexOrigin.clear();
    grabPointer(false);

    if (m_flexTool)
        m_flexRegion = 0;

    m_helpTag.reset();
    redraw();
}

bool Workspace::updateFlexCursor(const SkPoint &p)
{
    const Tool tool { currentTool() };
    FlexAt at;
    const bool over { (tool == Tool::Pointer || tool == Tool::Flex) && flexAt(p, at, tool == Tool::Flex) };
    std::vector<float> ghost;

    if (over && !at.pitch && at.marker < 0 && at.quantize < 0)
    {
        // Where markers would go: here (on a transient near it) and, in the lower half, on the
        // transients around it
        const Project &project { m_session.project };
        const Track &track { project.tracks()[size_t(at.track)] };
        const Region *r { const_cast<Project&>(project).findRegion(at.region) };

        if (r)
        {
            Track shown { track };

            if (!shown.flexActive())
            {
                shown.flexOn = true;
                shown.flexMode = FlexMode::Monophonic;
            }

            const Warp warp { project.regionWarp(shown, *r) };
            const std::vector<int64_t> transients { project.regionTransients(shown, *r) };
            const int64_t origin { r->position - r->offset };
            const double s { warp.src(double(at.content)) };
            float x { p.x() }, best { TransientSnap };
            int64_t src { int64_t(s) };

            for (const int64_t tr : transients)
            {
                const float tx { float(m_session.frameToX(origin + int64_t(warp.dst(double(tr))))) };

                if (std::abs(tx - p.x()) < best)
                {
                    best = std::abs(tx - p.x());
                    x = tx;
                    src = tr;
                }
            }

            ghost.push_back(x);

            if (!at.upper)
            {
                const auto next { std::upper_bound(transients.begin(), transients.end(), src + 16) };

                if (next != transients.end())
                    ghost.push_back(float(m_session.frameToX(origin + int64_t(warp.dst(double(*next))))));

                const auto prev { std::lower_bound(transients.begin(), transients.end(), src - 16) };

                if (prev != transients.begin())
                    ghost.push_back(float(m_session.frameToX(origin + int64_t(warp.dst(double(*(prev - 1)))))));
            }
        }
    }

    if (ghost != m_flexGhost || (over && at.wave != m_flexGhostWave))
    {
        m_flexGhost = std::move(ghost);
        m_flexGhostWave = at.wave;
        redrawOverlay();
    }

    if (!over || tool == Tool::Flex)
        return false;

    if (m_toolCursorShown)
    {
        ClearCursorImage();
        m_toolCursorShown = false;
    }

    showLoopPointer(false);

    if (at.pitch)
        setCursor(at.hotspot >= 0 ? CZCursorShape::ResizeRow : at.note >= 0 ? CZCursorShape::Grab : CZCursorShape::Default);
    else if (at.marker >= 0 || at.quantize >= 0)
        setCursor(CZCursorShape::ResizeColumn);
    else
    {
        // The Flex pointer: the Flex tool's
        setCursor(ToolCursorShape(Tool::Flex));
        ShowToolCursor(Tool::Flex);
        m_toolCursorShown = true;
    }

    return true;
}

/* ------------------------------------------ Track header --------------------------------------- */

void LV::ShowFlexModeMenu(Session &session, const std::vector<uint64_t> &ids, FlexMode current, const CZInputEvent *event)
{
    if (!session.showMenu)
        return;

    Session *s { &session };
    std::vector<MenuItem> items;
    const auto item { [&](const char *title, FlexMode mode, bool automatic) {
        MenuItem m { title, [s, ids, mode, automatic]{ s->project.setFlexMode(ids, mode, automatic); } };
        m.checked = !automatic && mode == current;
        items.push_back(std::move(m));
    } };

    item("Off", FlexMode::Off, false);
    items.push_back({});
    item("Flex Pitch", FlexMode::Pitch, false);
    items.push_back({});
    item("Automatic", FlexMode::Off, true);
    item("Slicing", FlexMode::Slicing, false);
    item("Rhythmic", FlexMode::Rhythmic, false);
    item("Monophonic", FlexMode::Monophonic, false);
    item("Polyphonic", FlexMode::Polyphonic, false);
    item("Speed (FX)", FlexMode::Speed, false);
    item("Tempophone (FX)", FlexMode::Tempophone, false);
    session.showMenu(items, event);
}

FlexMenu::FlexMenu(Session &session, uint64_t trackId, AKNode *parent) noexcept :
    AKCanvas(parent),
    m_session(session),
    m_id(trackId)
{
    layout().setWidth(Width);
    layout().setHeight(Height);
    layout().setFlexShrink(0.f);
    QuickHelp::Set(this, "Flex Mode", "How the track's audio is stretched: Monophonic for single voices, Polyphonic for chords and mixes, Slicing "
                                      "and Rhythmic for drums, Speed and Tempophone as effects; or Flex Pitch, to edit each note's pitch. "
                                      "Automatic picks one by listening. Shift-click: every audio track.");
}

void FlexMenu::draw(SkCanvas &c, const SkSize &s)
{
    const Track *t { m_session.project.track(m_id) };

    if (!t)
        return;

    const bool on { t->flexActive() };
    const SkRect m { SkRect::MakeWH(s.width(), s.height()) };
    DrawPlate(c, m, 0xFF4A4A4A, 3.f);
    const SkFont font { Font(10.5f) };
    const std::string name { t->flexMode == FlexMode::Off ? "Off" : FlexModeNames[size_t(t->flexMode)] };
    DrawText(c, Elide(name, font, m.width() - 20.f), m.left() + 6.f, CenterBaseline(font, m.top(), m.height()), font, on ? Text : TextSecondary);

    // Its up and down arrows
    SkPaint arrow;
    arrow.setAntiAlias(true);
    arrow.setColor(TextSecondary);
    const float ax { m.right() - 8.f }, ay { m.centerY() };
    SkPathBuilder up, down;
    up.moveTo(ax - 2.5f, ay - 1.f);
    up.lineTo(ax + 2.5f, ay - 1.f);
    up.lineTo(ax, ay - 4.f);
    up.close();
    down.moveTo(ax - 2.5f, ay + 1.f);
    down.lineTo(ax + 2.5f, ay + 1.f);
    down.lineTo(ax, ay + 4.f);
    down.close();
    c.drawPath(up.detach(), arrow);
    c.drawPath(down.detach(), arrow);
}

void FlexMenu::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (!e.pressed || e.button != BTN_LEFT)
        return;

    Project &project { m_session.project };
    const Track *t { project.track(m_id) };

    if (!t)
        return;

    // Shift: every audio track
    std::vector<uint64_t> ids { m_id };

    if (Shift())
    {
        ids.clear();

        for (const Track &x : project.tracks())
            if (x.kind == Track::Kind::Audio)
                ids.push_back(x.id);
    }

    m_session.menuBelow = worldRect();
    ShowFlexModeMenu(m_session, ids, t->flexOn ? t->flexMode : FlexMode::Off, &e);
}
