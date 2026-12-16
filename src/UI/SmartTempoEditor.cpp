#include <UI/SmartTempoEditor.h>
#include <UI/QuickHelp.h>
#include <UI/Theme.h>
#include <CZ/AK/AKApp.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/Core/Events/CZLayoutEvent.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkPath.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace CZ;
using namespace LV::Theme;

namespace LV
{

static constexpr SkColor DownbeatColor { 0xFFE8A33C }, BeatColor { 0xFF8A8A8A }, InspectorBg { 0xFF2E2E2E }; // The Piano Roll's inspector's
static constexpr float BeatGrab { 5.f }; // Points either side of a beat's line that grab it

SmartTempoEditor::SmartTempoEditor(Session &s, AKNode *parent) noexcept : AKCanvas(parent), session(s)
{
    layout().setFlex(1.f);
    layout().setMinHeight(0.f);

    s.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Selection | Project::Regions | Project::Structure))
            updateRegion();

        if (changes & (Project::Selection | Project::Regions | Project::Structure | Project::Tempo | Project::Flex | Project::FlexAudio |
                       Project::MixerCh | Project::Meta))
            redraw();
    });

    s.onTick.subscribe(this, [this]{
        if (!visible())
            return;

        // The playhead, where it is in the file (the region playing it as recorded)
        int64_t frame { -1 };

        if (const Region *r { region() })
        {
            const int64_t at { session.playhead() };

            if (at >= r->position && at < r->end() && r->follow == FlexFollow::Off && !r->reverse)
                frame = at - r->position + r->offset;
        }

        if (frame != m_playheadFrame)
        {
            m_playheadFrame = frame;
            redraw();
        }
    });

    QuickHelp::Set(this, "Smart Tempo Editor",
                   "The beats Smart Tempo found in the selected audio region, over its waveform: downbeats bright, with their bar numbers. "
                   "Drag the flag of bar 1 to move the downbeat, or another beat to change the tempo. ×2 and ÷2 double or halve it. "
                   "Edits only change how the region is read, never its file.");
    updateRegion();
}

const Region *SmartTempoEditor::region() const noexcept
{
    const Region *r { const_cast<Project&>(session.project).findRegion(m_regionId) };
    return r && !r->midi && r->source && !r->takeFolder() ? r : nullptr;
}

void SmartTempoEditor::updateRegion() noexcept
{
    uint64_t id { 0 };

    for (const Track &t : session.project.tracks())
    {
        for (const Region &r : t.regions)
            if (r.selected && !r.midi && r.source && !r.takeFolder())
            {
                id = r.id;
                break;
            }

        if (id)
            break;
    }

    // Nothing selected: the last one shown stays (while it's there)
    if (!id && region())
        return;

    if (id != m_regionId)
    {
        m_regionId = id;
        m_fitPending = true;
        m_drag = Part::None;
        redraw();
    }
}

void SmartTempoEditor::fit() noexcept
{
    const Region *r { region() };
    const float width { size().width() - InspectorWidth - 1.f };

    if (!r || width < 50.f)
        return;

    m_framesPerPx = std::max(1.0, double(r->source->frames) / double(width - 16.f));
    m_scrollX = -8.0;
    m_fitPending = false;
    redraw();
}

void SmartTempoEditor::scroll(double dx, double dy, bool zoom) noexcept
{
    const Region *r { region() };

    if (!r)
        return;

    if (zoom)
    {
        // Around the pointer
        const double x { std::max(double(InspectorWidth) + 1.0, double(pointerPos().x())) };
        const double frame { xToFrame(x) };
        m_framesPerPx = std::clamp(m_framesPerPx * std::exp(dy * 0.01), 4.0, double(r->source->frames));
        m_scrollX = frame / m_framesPerPx - (x - double(InspectorWidth) - 1.0);
    }
    else
        m_scrollX += dx != 0.0 ? dx : dy;

    const double width { double(r->source->frames) / m_framesPerPx };
    m_scrollX = std::clamp(m_scrollX, -40.0, std::max(-40.0, width - 40.0));
    redraw();
}

void SmartTempoEditor::layoutEvent(const CZLayoutEvent &e)
{
    AKCanvas::layoutEvent(e);

    if (m_fitPending)
        fit();
}

bool SmartTempoEditor::beats(const Region &r, double &downbeat, double &beat) const noexcept
{
    const double tempo { session.project.regionTempo(r) };
    const int64_t first { session.project.regionDownbeat(r) };

    if (tempo <= 0.0)
        return false;

    downbeat = double(std::max<int64_t>(0, first));
    beat = double(session.project.state().sampleRate) * 60.0 / tempo;
    return beat > 1.0;
}

SmartTempoEditor::Layout SmartTempoEditor::layoutFor() const noexcept
{
    Layout l;
    const float w { (InspectorWidth - 24.f - 6.f) * 0.5f };
    l.twice = SkRect::MakeXYWH(12.f, 112.f, w, 22.f);
    l.half = SkRect::MakeXYWH(12.f + w + 6.f, 112.f, w, 22.f);
    l.reset = SkRect::MakeXYWH(12.f, 214.f, w, 22.f);
    l.apply = SkRect::MakeXYWH(12.f + w + 6.f, 214.f, w, 22.f);
    return l;
}

static std::string Bpm(double bpm)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.2f", bpm);
    return text;
}

void SmartTempoEditor::draw(SkCanvas &c, const SkSize &s)
{
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), Workspace);
    setOpaque();
    Project &p { session.project };
    const Region *r { region() };
    const Track *track {};

    if (r)
        p.findRegion(r->id, const_cast<Track**>(&track));

    /* The local inspector */
    FillRect(c, SkRect::MakeWH(InspectorWidth, s.height()), InspectorBg);
    FillRect(c, SkRect::MakeXYWH(InspectorWidth, 0.f, 1.f, s.height()), Divider);
    const SkFont title { Font(12.5f, Weight::Semibold) }, small { Font(11.f) }, label { Font(11.5f) }, value { Font(11.5f, Weight::Medium) },
                 big { Font(20.f, Weight::Medium) };
    const float iw { InspectorWidth - 24.f };
    DrawText(c, Elide(r ? r->name : "No Audio Region Selected", title, iw), 12.f, 22.f, title, Text);

    if (track)
        DrawText(c, Elide("on Track " + track->name, small, iw), 12.f, 39.f, small, TextSecondary);

    FillRect(c, SkRect::MakeXYWH(0.f, 52.f, InspectorWidth, 1.f), Divider);
    const Layout l { layoutFor() };
    const TempoAnalysis *found { r ? p.detectedTempo(*r) : nullptr };
    const double tempo { r ? p.regionTempo(*r) : 0.0 };
    const bool analysing { r && !found && r->tempo <= 0.0 };
    const bool enabled { r && tempo > 0.0 };

    DrawText(c, "Tempo", 12.f, 70.f, label, TextSecondary);
    DrawText(c, !r ? "—" : analysing ? "Analyzing…" : tempo > 0.0 ? Bpm(tempo) : "No Beat", 12.f, 98.f, analysing || tempo <= 0.0 ? title : big,
             r ? Text : TextTertiary);

    if (tempo > 0.0)
        DrawText(c, "BPM", InspectorWidth - 12.f, 98.f, small, TextSecondary, Align::Right);

    for (const auto &[rect, text] : { std::pair { l.twice, "×2" }, std::pair { l.half, "÷2" }, std::pair { l.reset, "Reset" }, std::pair { l.apply, "Apply" } })
    {
        const bool on { rect == l.reset ? r && (r->tempo > 0.0 || r->downbeat >= 0) : enabled };
        DrawPlate(c, rect, 0xFF4E4E4E, 4.f);
        DrawText(c, text, rect.centerX(), CenterBaseline(value, rect.top(), rect.height()), value, on ? Text : TextTertiary, Align::Center);
    }

    // What Smart Tempo found, and where the downbeat is
    std::string detected { "—" }, downbeat { "—" };

    if (found)
        detected = found->bpm > 0.0 ? Bpm(found->bpm) + (r && r->tempo > 0.0 ? "  (edited)" : "") : "No steady beat";

    if (r && enabled)
    {
        char text[48];
        std::snprintf(text, sizeof(text), "%.3f s%s", double(p.regionDownbeat(*r)) / double(p.state().sampleRate), r->downbeat >= 0 ? "  (set)" : "");
        downbeat = text;
    }

    DrawText(c, "Detected", 12.f, 158.f, label, TextSecondary);
    DrawText(c, detected, InspectorWidth - 12.f, 158.f, value, found ? Text : TextTertiary, Align::Right);
    DrawText(c, "Downbeat", 12.f, 178.f, label, TextSecondary);
    DrawText(c, downbeat, InspectorWidth - 12.f, 178.f, value, enabled ? Text : TextTertiary, Align::Right);
    DrawText(c, "Flex & Follow", 12.f, 198.f, label, TextSecondary);
    DrawText(c, r ? FlexFollowNames[size_t(r->follow)] : "—", InspectorWidth - 12.f, 198.f, value, r ? Text : TextTertiary, Align::Right);

    /* The file: its waveform, the region's part lighter, the beats over it */
    const float left { InspectorWidth + 1.f };
    c.save();
    c.clipRect(SkRect::MakeLTRB(left, 0.f, s.width(), s.height()));
    FillRect(c, SkRect::MakeLTRB(left, 0.f, s.width(), RulerHeight), RulerLower);
    FillRect(c, SkRect::MakeLTRB(left, RulerHeight - 1.f, s.width(), RulerHeight), Divider);

    if (!r)
    {
        const SkFont hint { Font(13.f) };
        DrawText(c, "Select an audio region to see its tempo.", (left + s.width()) * 0.5f, (RulerHeight + s.height()) * 0.5f, hint, TextTertiary, Align::Center);
        c.restore();
        return;
    }

    const SkColor base { ColorsRegion[(r->color >= 0 ? r->color : track ? track->color : 0) % ColorCount] };
    const float top { RulerHeight }, bottom { s.height() };
    const double fileX0 { frameToX(0.0) }, fileX1 { frameToX(double(r->source->frames)) };
    const double regionX0 { frameToX(double(r->offset)) }, regionX1 { frameToX(double(std::min(r->offset + r->length, r->source->frames))) };
    FillRect(c, SkRect::MakeLTRB(float(fileX0), top, float(fileX1), bottom), Mix(base, Workspace, 0.18f));
    FillRect(c, SkRect::MakeLTRB(float(regionX0), top, float(regionX1), bottom), Mix(base, Workspace, 0.42f));

    const int64_t visibleFrom { std::max<int64_t>(0, int64_t(xToFrame(left))) };
    const int64_t visibleTo { std::min<int64_t>(r->source->frames, int64_t(xToFrame(s.width())) + 1) };

    if (visibleTo > visibleFrom)
        m_waves.draw(c, r->source, fileX0, false, visibleFrom, visibleTo, top + 6.f, bottom - 6.f, Pale(base), m_framesPerPx);

    m_waves.trim();

    double first {}, beat {};

    if (beats(*r, first, beat))
    {
        const int sig { std::max(1, p.state().sigNum) };
        const int64_t k0 { int64_t(std::floor((xToFrame(left) - first) / beat)) - 1 };
        const int64_t k1 { int64_t(std::ceil((xToFrame(s.width()) - first) / beat)) + 1 };
        const double beatPx { beat / m_framesPerPx };
        const SkFont barFont { Font(11.f, Weight::Medium) };

        for (int64_t k = k0; k <= k1; k++)
        {
            const double frame { first + double(k) * beat };

            if (frame < 0.0 || frame > double(r->source->frames))
                continue;

            const bool down { ((k % sig) + sig) % sig == 0 };

            // Every beat while there's room; zoomed out, only the downbeats
            if (!down && beatPx < 6.0)
                continue;

            const float x { float(std::round(frameToX(frame))) + 0.5f };
            SkPaint line;
            // Zoomed far out, the bars' lines fainter (the waveform stays readable)
            const U8CPU downAlpha { k == 0 ? 0xFFu : beatPx * double(sig) < 24.0 ? 0x60u : 0xC0u };
            line.setColor(down ? SkColorSetA(DownbeatColor, downAlpha) : SkColorSetA(BeatColor, 0x90));
            line.setStrokeWidth(k == 0 ? 2.f : 1.f);
            c.drawLine(x, down ? top : top + 10.f, x, bottom, line);

            // The ruler: bar numbers over the downbeats, ticks over the beats
            if (down)
            {
                const int64_t bar { k >= 0 ? k / sig + 1 : -((-k + sig - 1) / sig) + 1 };
                FillRect(c, SkRect::MakeXYWH(x - 0.5f, RulerHeight - 14.f, 1.f, 14.f), DownbeatColor);

                if (beatPx * double(sig) > 22.0 || bar % 4 == 1)
                    DrawText(c, std::to_string(bar), x + 4.f, 16.f, barFont, k == 0 ? Text : RulerText);
            }
            else
                FillRect(c, SkRect::MakeXYWH(x - 0.5f, RulerHeight - 6.f, 1.f, 6.f), BeatColor);

            // The downbeat's handle (Set Downbeat): a flag on bar 1's line
            if (k == 0)
            {
                SkPathBuilder flag;
                flag.moveTo(x - 6.f, RulerHeight - 20.f);
                flag.lineTo(x + 6.f, RulerHeight - 20.f);
                flag.lineTo(x + 6.f, RulerHeight - 10.f);
                flag.lineTo(x, RulerHeight - 4.f);
                flag.lineTo(x - 6.f, RulerHeight - 10.f);
                flag.close();
                SkPaint fill;
                fill.setAntiAlias(true);
                fill.setColor(m_drag == Part::Downbeat ? Pale(DownbeatColor) : DownbeatColor);
                c.drawPath(flag.detach(), fill);
            }
        }
    }
    else
    {
        const SkFont hint { Font(12.f) };
        DrawText(c, analysing ? "Analyzing the tempo…" : "No steady beat found: set the tempo by hand (×2, ÷2, or in the Region inspector)",
                 left + 12.f, 25.f, hint, TextSecondary);
    }

    // The playhead, where the region plays its file
    if (m_playheadFrame >= 0)
    {
        const float x { float(std::round(frameToX(double(m_playheadFrame)))) };
        FillRect(c, SkRect::MakeXYWH(x, 0.f, 1.f, s.height()), Playhead);
    }

    c.restore();
}

bool SmartTempoEditor::beatAt(const SkPoint &pt, int64_t &index) const noexcept
{
    const Region *r { region() };
    double first {}, beat {};

    if (!r || pt.x() <= InspectorWidth || !beats(*r, first, beat))
        return false;

    const double frame { xToFrame(double(pt.x())) };
    const int64_t k { std::llround((frame - first) / beat) };
    const double x { frameToX(first + double(k) * beat) };
    const int sig { std::max(1, session.project.state().sigNum) };
    const bool down { ((k % sig) + sig) % sig == 0 };

    // Zoomed out, only the downbeats show (and can be grabbed)
    if (std::abs(x - double(pt.x())) > double(BeatGrab) || (!down && beat / m_framesPerPx < 6.0))
        return false;

    index = k;
    return true;
}

void SmartTempoEditor::setTempo(double bpm) noexcept
{
    if (const Region *r { region() }; r && bpm > 0.0)
        session.project.setRegionTempo({ r->id }, bpm);
}

void SmartTempoEditor::applyToProject() noexcept
{
    if (const Region *r { region() }; r && !session.project.applyRegionTempo(r->id) && session.alert)
        session.alert("The region has no tempo.", "Smart Tempo didn’t find a steady beat in its audio. Set its tempo with ×2 and ÷2, or in the Region inspector.");
}

void SmartTempoEditor::showMenu(const CZPointerButtonEvent &e) noexcept
{
    const Region *r { region() };

    if (!r || !session.showMenu)
        return;

    Project &p { session.project };
    const uint64_t id { r->id };
    const double tempo { p.regionTempo(*r) };
    double first {}, beat {};
    const bool has { beats(*r, first, beat) };

    // Set Downbeat: on the beat under the pointer, or where it is
    double at { std::clamp(xToFrame(double(pointerPos().x())), 0.0, double(r->source->frames - 1)) };
    int64_t k {};

    if (has && beatAt(pointerPos(), k))
        at = first + double(k) * beat;

    std::vector<MenuItem> items;
    items.push_back({ "Set Downbeat Here", [&p, id, at]{ p.setRegionDownbeat(id, int64_t(std::llround(at))); }, has && pointerPos().x() > InspectorWidth });
    items.push_back({});
    items.push_back({ "Double Tempo (×2)", [this, tempo]{ setTempo(tempo * 2.0); }, tempo > 0.0 });
    items.push_back({ "Halve Tempo (÷2)", [this, tempo]{ setTempo(tempo * 0.5); }, tempo > 0.0 });
    items.push_back({ "Reset to Detected Tempo", [&p, id]{ p.resetRegionTempo(id); }, r->tempo > 0.0 || r->downbeat >= 0 });
    items.push_back({});
    items.push_back({ "Apply Region Tempo to Project Tempo", [this]{ applyToProject(); }, tempo > 0.0 });
    session.menuBelow = SkIRect::MakeEmpty();
    session.showMenu(items, &e);
}

void SmartTempoEditor::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);
    session.focus = Session::Focus::PianoRoll;

    if (!e.pressed)
    {
        if (e.button == BTN_LEFT && m_drag != Part::None)
        {
            m_drag = Part::None;
            grabPointer(false);
            redraw();
        }

        return;
    }

    session.onEndEditing.notify();

    if (e.button == BTN_RIGHT)
    {
        showMenu(e);
        return;
    }

    if (e.button != BTN_LEFT)
        return;

    const Region *r { region() };

    if (!r)
        return;

    const SkPoint pt { pointerPos() };
    const Layout l { layoutFor() };
    const double tempo { session.project.regionTempo(*r) };

    if (l.twice.contains(pt.x(), pt.y()))
        setTempo(tempo * 2.0);
    else if (l.half.contains(pt.x(), pt.y()))
        setTempo(tempo * 0.5);
    else if (l.reset.contains(pt.x(), pt.y()))
        session.project.resetRegionTempo(r->id);
    else if (l.apply.contains(pt.x(), pt.y()))
        applyToProject();
    else if (int64_t k {}; beatAt(pt, k))
    {
        // The downbeat's line (or its flag) moves the bars; another beat, the tempo
        double first {}, beat {};
        beats(*r, first, beat);
        m_drag = k == 0 ? Part::Downbeat : Part::Beat;
        m_dragBeat = k;
        m_dragDownbeat = first;
        m_dragPushed = false;
        grabPointer(true);
        redraw();
    }
}

void SmartTempoEditor::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKCanvas::pointerMoveEvent(e);
    const Region *r { region() };

    if (m_drag == Part::None || !r)
        return;

    Project &p { session.project };
    const double frame { std::clamp(xToFrame(double(pointerPos().x())), 0.0, double(r->source->frames - 1)) };

    if (m_drag == Part::Downbeat)
        p.setRegionDownbeat(r->id, int64_t(std::llround(frame)), !std::exchange(m_dragPushed, true));
    else
    {
        // Beat k where the pointer is, the downbeat where it was
        const double span { (frame - m_dragDownbeat) / double(m_dragBeat) };

        if (span > 1.0)
        {
            // The downbeat set where it is, so the tempo found later can't move it
            if (!m_dragPushed)
            {
                p.pushUndo("Region Tempo");
                m_dragPushed = true;

                if (r->downbeat < 0)
                    p.setRegionDownbeat(r->id, int64_t(std::llround(m_dragDownbeat)), false);
            }

            const double bpm { double(p.state().sampleRate) * 60.0 / span };
            p.setRegionTempo({ r->id }, std::round(bpm * 100.0) / 100.0, false);
        }
    }
}

}
