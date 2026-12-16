#include <UI/RegionInspector.h>
#include <UI/QuickHelp.h>
#include <UI/Theme.h>
#include <UI/Tools.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>

using namespace LV;
using namespace LV::Theme;
using namespace CZ;

static constexpr float TitleHeight { 24.f }, RowHeight { 18.f }, BottomPad { 6.f };

namespace
{

std::string Signed(int64_t v)
{
    return v > 0 ? "+" + std::to_string(v) : std::to_string(v);
}

}

RegionInspector::RegionInspector(Session &session, AKNode *parent) noexcept : AKCanvas(parent), m_session(session)
{
    layout().setFlexShrink(0.f);
    layout().setHeight(TitleHeight);

    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        // (FlexAudio: a tempo found)
        if (changes & (Project::Selection | Project::Regions | Project::Notes | Project::Tempo | Project::Structure | Project::Flex | Project::FlexAudio))
            rebuild();
    });

    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        const int row { rowAt(pointerPos().y()) };

        if (row < 0)
            return { "Region Inspector", "The selected regions' parameters: how they play, without changing what's in them. Click the title to fold it." };

        const Row &r { m_rows[size_t(row)] };
        static const std::vector<std::pair<std::string, std::string>> Texts {
            { "Mute", "Silences the region (the Mute tool, ⌃M)." },
            { "Loop", "Repeats the region until the next one on its track (L)." },
            { "Quantize", "Moves the notes to the grid as they play (their positions stay as they are)." },
            { "Q-Swing", "Moves every second point of the grid: later over 50%, earlier under it. 66% is a triplet feel." },
            { "Q-Strength", "How far notes move to the grid: 100% all the way, 0% not at all." },
            { "Q-Range", "Positive: only notes farther from the grid than this (ticks) move. Negative: only nearer ones." },
            { "Q-Flam", "Spreads the notes of chords: up from the lowest (positive) or down from the highest (negative), in ticks." },
            { "Transpose", "Plays the notes this many semitones higher or lower." },
            { "Velocity", "Added to every note's velocity (1 … 127 at most)." },
            { "Dynamics", "Grows (over 100%) or shrinks the differences between soft and loud notes. Fixed: all at 64." },
            { "Gate Time", "Makes notes shorter or longer. Fix: very short; Legato: each lasts until the next one." },
            { "Delay", "Plays the region later (positive) or earlier, in ticks." },
            { "Tempo", "The tempo of the region's audio, as Smart Tempo found it. Drag to correct it (Shift: finer); double-click to go back to what was found. "
                       "Region › Tempo › Apply Region Tempo to Project Tempo gives it to the project." },
            { "Flex & Follow", "Stretches the region with Flex from its own tempo to the project's, and moves it with tempo changes like MIDI. "
                               "Bars: its downbeats also go on the project's bars; Beats: each of its beats on the project's beats." },
            { "Gain", "Makes the region louder or quieter (the Gain tool)." },
            { "Reverse", "Plays the region backwards." },
            { "Fade In", "Fades the region's start in (the Fade tool)." },
            { "Fade Out", "Fades the region's end out (the Fade tool)." },
            { "Type", "Out: a fade-out. X, EqP and X S crossfade with the region right after it (linear, equal power, S-curve)." },
            { "Curve", "Bends the fade: positive, louder sooner; negative, later." },
            { "Color", "The region's own color, or its track's." },
            { "Position", "Where it starts. Drag up or down to move it by 16ths." },
            { "Length", "How long it is. Drag up or down to change it by 16ths." },
            { "Lock", "Locks the region where it is: it can't be moved." },
            { "Flex", "Plays the region flexed, with its track's Flex mode and its flex markers. Off: as recorded (its markers are kept)." },
            { "Pitch Correction", "Flex Pitch: pulls each note this far to the nearest note of the scale (100: all the way)." },
            { "Scale Quantize", "Flex Pitch: the scale Pitch Correction pulls the notes to (Chromatic: every semitone)." },
            { "Key", "Flex Pitch: the key of the scale." },
        };

        for (const auto &[label, text] : Texts)
            if (r.label == label)
                return { r.label, text };

        return { r.label, "" };
    });

    rebuild();
}

float RegionInspector::wantedHeight() const noexcept
{
    return TitleHeight + (m_open && m_count > 0 ? float(m_rows.size()) * RowHeight + BottomPad : 0.f);
}

std::vector<uint64_t> RegionInspector::ids() const
{
    return m_session.project.selectedRegionIds();
}

const Region *RegionInspector::first() const
{
    const auto list { ids() };
    return list.empty() ? nullptr : const_cast<Project&>(m_session.project).findRegion(list.front());
}

int RegionInspector::rowAt(float y) const noexcept
{
    if (y < TitleHeight || !m_open)
        return -1;

    const int row { int((y - TitleHeight) / RowHeight) };
    return row >= 0 && row < int(m_rows.size()) ? row : -1;
}

/* --------------------------------------------- Rows -------------------------------------------- */

void RegionInspector::rebuild() noexcept
{
    const Region *r { first() };
    m_count = int(ids().size());
    m_midi = r && r->midi;
    m_rows.clear();
    const Project &project { m_session.project };
    const double rate { double(project.sampleRate()) };

    if (r)
    {
        using K = Row::Kind;
        const auto check { [this](const char *label, auto member) {
            m_rows.push_back({ K::Check, label, [member](const Region &x){ return int64_t(x.*member ? 1 : 0); },
                               [member](Region &x, int64_t v){ x.*member = v != 0; }, {}, 0, 1, 0 });
        } };
        const auto number { [this](const char *label, auto get, auto set, auto text, int64_t min, int64_t max, int64_t reset, double perPoint) {
            m_rows.push_back({ K::Number, label, get, set, text, min, max, reset, perPoint });
        } };
        const auto menu { [this](const char *label, auto get, auto set, std::vector<std::string> items) {
            Row row { K::Menu, label, get, set, {}, 0, int64_t(items.size()) - 1, 0 };
            row.items = std::move(items);
            m_rows.push_back(std::move(row));
        } };

        check("Mute", &Region::muted);
        check("Loop", &Region::loop);

        // Audio on a track with Flex: Logic's Flex checkbox, and its Quantize (the transients move to the grid)
        Track *track {};
        const_cast<Project&>(project).findRegion(r->id, &track);
        const bool flexed { !m_midi && track && Project::Flexed(*track, *r) };

        if (!m_midi && track && track->flexActive() && r->source && !r->takeFolder())
            check("Flex", &Region::flex);

        if (flexed)
        {
            std::vector<std::string> grids;

            for (const auto &g : QuantizeGrids)
                grids.emplace_back(g.name);

            menu("Quantize", [](const Region &x){ return int64_t(x.quantize); }, [](Region &x, int64_t v){ x.quantize = int(v); }, grids);
            number("Q-Swing", [](const Region &x){ return int64_t(x.qSwing); }, [](Region &x, int64_t v){ x.qSwing = int(v); },
                   [](const Region &x){ return std::to_string(x.qSwing) + " %"; }, 0, 100, 50, 0.5);

            // Flex Pitch: Pitch Correction and Scale Quantize
            if (track->flexMode == FlexMode::Pitch)
            {
                std::vector<std::string> scales, keys;

                for (const Scale &sc : Scales())
                    scales.emplace_back(sc.name);

                for (const char *k : { "C", "C♯", "D", "D♯", "E", "F", "F♯", "G", "G♯", "A", "A♯", "B" })
                    keys.emplace_back(k);

                number("Pitch Correction", [](const Region &x){ return int64_t(x.pitchCorrection); }, [](Region &x, int64_t v){ x.pitchCorrection = int(v); },
                       [](const Region &x){ return std::to_string(x.pitchCorrection); }, 0, 100, 0, 0.5);
                menu("Scale Quantize", [](const Region &x){ return int64_t(x.scaleQuantize); }, [](Region &x, int64_t v){ x.scaleQuantize = int(v); }, scales);
                menu("Key", [](const Region &x){ return int64_t(x.scaleRoot); }, [](Region &x, int64_t v){ x.scaleRoot = int(v); }, keys);
            }
        }

        if (m_midi)
        {
            std::vector<std::string> grids;

            for (const auto &g : QuantizeGrids)
                grids.emplace_back(g.name);

            menu("Quantize", [](const Region &x){ return int64_t(x.quantize); }, [](Region &x, int64_t v){ x.quantize = int(v); }, grids);
            number("Q-Swing", [](const Region &x){ return int64_t(x.qSwing); }, [](Region &x, int64_t v){ x.qSwing = int(v); },
                   [](const Region &x){ return std::to_string(x.qSwing) + " %"; }, 0, 100, 50, 0.5);
            number("Transpose", [](const Region &x){ return int64_t(x.transpose); }, [](Region &x, int64_t v){ x.transpose = int(v); },
                   [](const Region &x){ return Signed(x.transpose); }, -96, 96, 0, 0.25);
            number("Velocity", [](const Region &x){ return int64_t(x.velocity); }, [](Region &x, int64_t v){ x.velocity = int(v); },
                   [](const Region &x){ return Signed(x.velocity); }, -99, 99, 0, 0.5);
        }
        else
        {
            number("Gain", [](const Region &x){ return int64_t(std::llround(x.gainDb * 10.f)); }, [](Region &x, int64_t v){ x.gainDb = float(v) / 10.f; },
                   [](const Region &x){ char t[24]; snprintf(t, sizeof(t), "%+.1f dB", double(x.gainDb)); return std::string(t); }, -960, 240, 0, 1.0);
            check("Reverse", &Region::reverse);
            number("Fade In", [rate](const Region &x){ return int64_t(std::llround(double(x.fadeIn) * 1000.0 / rate)); },
                   [rate](Region &x, int64_t v){ x.fadeIn = std::min(x.length, int64_t(std::llround(double(v) * rate / 1000.0))); },
                   [rate](const Region &x){ return std::to_string(int64_t(std::llround(double(x.fadeIn) * 1000.0 / rate))) + " ms"; }, 0, 600000, 0, 5.0);
            number("Curve", [](const Region &x){ return int64_t(x.fadeInCurve); }, [](Region &x, int64_t v){ x.fadeInCurve = int(v); },
                   [](const Region &x){ return Signed(x.fadeInCurve); }, -99, 99, 0, 1.0);
            number("Fade Out", [rate](const Region &x){ return int64_t(std::llround(double(x.fadeOut) * 1000.0 / rate)); },
                   [rate](Region &x, int64_t v){ x.fadeOut = std::min(x.length, int64_t(std::llround(double(v) * rate / 1000.0))); },
                   [rate](const Region &x){ return std::to_string(int64_t(std::llround(double(x.fadeOut) * 1000.0 / rate))) + " ms"; }, 0, 600000, 0, 5.0);
            menu("Type", [](const Region &x){ return int64_t(x.fadeOutType); }, [](Region &x, int64_t v){ x.fadeOutType = FadeType(v); },
                 { "Out", "X", "EqP", "X S" });
            number("Curve", [](const Region &x){ return int64_t(x.fadeOutCurve); }, [](Region &x, int64_t v){ x.fadeOutCurve = int(v); },
                   [](const Region &x){ return Signed(x.fadeOutCurve); }, -99, 99, 0, 1.0);
        }

        // Smart Tempo: its audio's tempo, and Flex & Follow
        if (!m_midi && r->source && !r->takeFolder())
        {
            Project &p { const_cast<Project&>(project) };
            number("Tempo", [&p](const Region &x){ return int64_t(std::llround(p.regionTempo(x) * 100.0)); }, [](Region &, int64_t){},
                   [&p](const Region &x) -> std::string {
                       const double bpm { p.regionTempo(x) };

                       if (bpm <= 0.0)
                           return x.source && !p.flexCache().tempo(x.source, p.state().sigNum) ? "…" : "—";

                       char t[24];
                       snprintf(t, sizeof(t), "%.2f", bpm);
                       return std::string(t);
                   }, 2000, 40000, 0, 5.0);
            m_rows.back().apply = [&p](const std::vector<uint64_t> &regions, int64_t v, bool undo){ p.setRegionTempo(regions, double(v) / 100.0, undo); };

            if (track && track->flexActive())
            {
                std::vector<std::string> follows;

                for (const char *name : FlexFollowNames)
                    follows.emplace_back(name);

                menu("Flex & Follow", [](const Region &x){ return int64_t(x.follow); }, [](Region &, int64_t){}, follows);
                m_rows.back().apply = [&p](const std::vector<uint64_t> &regions, int64_t v, bool){ p.setFlexFollow(regions, FlexFollow(v)); };
            }
        }

        m_rows.push_back({ K::More, "More" });

        if (m_more)
        {
            if (flexed)
            {
                number("Q-Strength", [](const Region &x){ return int64_t(x.qStrength); }, [](Region &x, int64_t v){ x.qStrength = int(v); },
                       [](const Region &x){ return std::to_string(x.qStrength) + " %"; }, 0, 100, 100, 0.5);
                number("Q-Range", [](const Region &x){ return x.qRange; }, [](Region &x, int64_t v){ x.qRange = v; },
                       [](const Region &x){ return Signed(x.qRange); }, -Ppq * 4, Ppq * 4, 0, 2.0);
            }

            if (m_midi)
            {
                number("Q-Strength", [](const Region &x){ return int64_t(x.qStrength); }, [](Region &x, int64_t v){ x.qStrength = int(v); },
                       [](const Region &x){ return std::to_string(x.qStrength) + " %"; }, 0, 100, 100, 0.5);
                number("Q-Range", [](const Region &x){ return x.qRange; }, [](Region &x, int64_t v){ x.qRange = v; },
                       [](const Region &x){ return Signed(x.qRange); }, -Ppq * 4, Ppq * 4, 0, 2.0);
                number("Q-Flam", [](const Region &x){ return x.qFlam; }, [](Region &x, int64_t v){ x.qFlam = v; },
                       [](const Region &x){ return Signed(x.qFlam); }, -Ppq * 4, Ppq * 4, 0, 2.0);

                std::vector<std::string> dynamics, gates;

                for (const char *name : DynamicsNames)
                    dynamics.emplace_back(name);

                for (const char *name : GateNames)
                    gates.emplace_back(name);

                menu("Dynamics", [](const Region &x){ return int64_t(x.dynamics); }, [](Region &x, int64_t v){ x.dynamics = int(v); }, dynamics);
                menu("Gate Time", [](const Region &x){ return int64_t(x.gate); }, [](Region &x, int64_t v){ x.gate = int(v); }, gates);
            }

            number("Delay", [](const Region &x){ return x.delay; }, [](Region &x, int64_t v){ x.delay = v; },
                   [](const Region &x){ return x.delay == 0 ? std::string("0") : Signed(x.delay) + " ticks"; }, -Ppq * 16, Ppq * 16, 0, 4.0);
        }

        m_rows.push_back({ K::Swatch, "Color", [](const Region &x){ return int64_t(x.color); }, [](Region &x, int64_t v){ x.color = int(v); } });

        // Position and length, by 16ths (in bars and beats: where the time map puts them)
        constexpr int64_t Sixteenth { Ppq / 4 };
        const Project *pp { &project };

        number("Position", [pp](const Region &x){ return pp->framesToTicks(x.position) / Sixteenth; },
               [pp](Region &x, int64_t v){ if (!x.locked) x.position = std::max<int64_t>(0, pp->ticksToFrames(std::max<int64_t>(0, v) * Sixteenth)); },
               [pp](const Region &x){ return pp->positionText(pp->tickAt(double(x.position))); }, 0, INT32_MAX, 0, 0.25);
        number("Length", [pp](const Region &x){ return std::max<int64_t>(1, (pp->ticksBetween(x.position, x.end()) + Sixteenth / 2) / Sixteenth); },
               [pp](Region &x, int64_t v){
                   const int64_t length { std::max<int64_t>(1, pp->ticksToFrames(pp->framesToTicks(x.position) + std::max<int64_t>(1, v) * Sixteenth) - x.position) };
                   x.length = x.midi || !x.source ? length : std::min(length, x.source->frames - x.offset); },
               [pp](const Region &x){ return pp->lengthText(pp->ticksBetween(x.position, x.end()), pp->framesToTicks(x.position)); }, 1, INT32_MAX, 1, 0.25);
        check("Lock", &Region::locked);
    }

    const float height { wantedHeight() };

    if (layout().height().value != height)
    {
        layout().setHeight(height);

        if (onHeightChanged)
            onHeightChanged();
    }

    redraw();
}

/* --------------------------------------------- Draw -------------------------------------------- */

void RegionInspector::draw(SkCanvas &c, const SkSize &s)
{
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), PanelBackground);
    setOpaque();
    FillRect(c, SkRect::MakeWH(s.width(), TitleHeight), PanelHeader);
    FillRect(c, SkRect::MakeXYWH(0.f, s.height() - 1.f, s.width(), 1.f), Divider);

    const Region *r { first() };
    const SkFont title { Font(12.f) }, label { Font(10.5f) }, value { Font(10.5f, Weight::Medium) };

    // The disclosure triangle and the title
    SkPathBuilder tri;

    if (m_open && r)
    {
        tri.moveTo(10.f, 9.f);
        tri.lineTo(17.f, 9.f);
        tri.lineTo(13.5f, 14.f);
    }
    else
    {
        tri.moveTo(11.f, 8.f);
        tri.lineTo(16.f, 11.5f);
        tri.lineTo(11.f, 15.f);
    }

    tri.close();
    SkPaint tp;
    tp.setAntiAlias(true);
    tp.setColor(r ? TextSecondary : 0xFF6A6A6A);
    c.drawPath(tri.detach(), tp);

    const std::string text { !r ? "Region" : m_count > 1 ? std::to_string(m_count) + " regions selected" : "Region: " + r->name };
    DrawText(c, Elide(text, title, s.width() - 30.f), 22.f, CenterBaseline(title, 0.f, TitleHeight), title, r ? Text : 0xFF7A7A7A);

    if (!r || !m_open)
        return;

    const float labelRight { std::floor(s.width() * 0.44f) }, valueX { labelRight + 8.f };
    const auto all { ids() };
    Project &project { m_session.project };

    for (size_t i = 0; i < m_rows.size(); i++)
    {
        const Row &row { m_rows[i] };
        const float top { TitleHeight + 3.f + float(i) * RowHeight };
        const float base { CenterBaseline(label, top, RowHeight) };

        if (row.kind == Row::Kind::More)
        {
            SkPathBuilder more;

            if (m_more)
            {
                more.moveTo(labelRight - 32.f, top + 7.f);
                more.lineTo(labelRight - 26.f, top + 7.f);
                more.lineTo(labelRight - 29.f, top + 11.5f);
            }
            else
            {
                more.moveTo(labelRight - 31.f, top + 6.f);
                more.lineTo(labelRight - 26.5f, top + 9.f);
                more.lineTo(labelRight - 31.f, top + 12.f);
            }

            more.close();
            c.drawPath(more.detach(), tp);
            DrawText(c, "More", labelRight, base, label, TextSecondary, Align::Right);
            continue;
        }

        DrawText(c, row.label + ":", labelRight, base, label, TextSecondary, Align::Right);

        // Different in the selected regions: an asterisk
        bool differs { false };
        const int64_t mine { row.get ? row.get(*r) : 0 };

        for (const uint64_t id : all)
            if (const Region *o { project.findRegion(id) }; o && row.get && row.get(*o) != mine)
                differs = true;

        switch (row.kind)
        {
        case Row::Kind::Check:
        {
            const SkRect box { SkRect::MakeXYWH(valueX, top + 3.5f, 11.f, 11.f) };
            FillRRect(c, box, 2.5f, mine ? Accent : 0xFF5A5A5A);

            if (mine)
            {
                SkPathBuilder mark;
                mark.moveTo(box.left() + 2.5f, box.centerY());
                mark.lineTo(box.left() + 4.8f, box.bottom() - 2.8f);
                mark.lineTo(box.right() - 2.3f, box.top() + 2.6f);
                SkPaint mp;
                mp.setAntiAlias(true);
                mp.setStyle(SkPaint::kStroke_Style);
                mp.setStrokeWidth(1.6f);
                mp.setStrokeCap(SkPaint::kRound_Cap);
                mp.setColor(SK_ColorWHITE);
                c.drawPath(mark.detach(), mp);
            }

            if (differs)
                DrawText(c, "*", box.right() + 4.f, base, value, Text);

            break;
        }
        case Row::Kind::Swatch:
        {
            Track *t {};
            project.findRegion(r->id, &t);
            const int color { r->color >= 0 ? r->color : t ? t->color : 0 };
            const SkRect box { SkRect::MakeXYWH(valueX, top + 3.f, 22.f, 12.f) };
            FillRRect(c, box, 2.5f, ColorsRegion[color % ColorCount]);
            DrawText(c, r->color < 0 ? "Track's" : "Own", box.right() + 6.f, base, label, TextSecondary);
            break;
        }
        case Row::Kind::Menu:
        case Row::Kind::Number:
        {
            const std::string shown { row.kind == Row::Kind::Menu ? row.items[size_t(std::clamp<int64_t>(mine, 0, int64_t(row.items.size()) - 1))] : row.text(*r) };
            const SkColor color { m_dragRow == int(i) ? 0xFF8FC2FF : Text };
            const float w { DrawText(c, Elide(shown + (differs ? " *" : ""), value, s.width() - valueX - 14.f), valueX, base, value, color) };

            // A menu: up and down arrows after it
            if (row.kind == Row::Kind::Menu)
            {
                const float ax { valueX + w + 7.f }, ay { top + RowHeight * 0.5f };
                SkPathBuilder up, down;
                up.moveTo(ax - 2.5f, ay - 1.f);
                up.lineTo(ax + 2.5f, ay - 1.f);
                up.lineTo(ax, ay - 4.f);
                down.moveTo(ax - 2.5f, ay + 1.f);
                down.lineTo(ax + 2.5f, ay + 1.f);
                down.lineTo(ax, ay + 4.f);
                SkPaint ap;
                ap.setAntiAlias(true);
                ap.setColor(TextSecondary);
                c.drawPath(up.detach(), ap);
                c.drawPath(down.detach(), ap);
            }

            break;
        }
        case Row::Kind::More:
            break;
        }
    }
}

/* -------------------------------------------- Input -------------------------------------------- */

void RegionInspector::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);
    Project &project { m_session.project };
    const SkPoint p { pointerPos() };

    if (e.button != BTN_LEFT)
        return;

    if (!e.pressed)
    {
        if (m_dragRow >= 0)
        {
            const int row { m_dragRow };
            m_dragRow = -1;
            grabPointer(false);

            // A double click without a drag: back to where it starts
            if (!m_dragged && doubleClick() && size_t(row) < m_rows.size())
            {
                const Row &r { m_rows[size_t(row)] };

                if (r.apply)
                    r.apply(ids(), r.reset, true);
                else
                    project.editRegions(ids(), [&r](Track &, Region &x){ r.set(x, r.reset); });
            }

            redraw();
        }

        return;
    }

    m_session.onEndEditing.notify();

    // The title folds it
    if (p.y() < TitleHeight)
    {
        if (first())
        {
            m_open = !m_open;
            rebuild();
        }

        return;
    }

    const int index { rowAt(p.y()) };
    const Region *r { first() };

    if (index < 0 || !r)
        return;

    const Row &row { m_rows[size_t(index)] };

    switch (row.kind)
    {
    case Row::Kind::More:
        m_more = !m_more;
        rebuild();
        return;

    case Row::Kind::Check:
    {
        const int64_t v { row.get(*r) ? 0 : 1 };
        const auto set { row.set };
        project.editRegions(ids(), [set, v](Track &, Region &x){ set(x, v); });
        return;
    }

    case Row::Kind::Menu:
    {
        std::vector<MenuItem> items;
        const int64_t current { row.get(*r) };
        const auto set { row.set };

        for (size_t k = 0; k < row.items.size(); k++)
        {
            MenuItem item { row.items[k], [this, set, k, apply = row.apply]{
                if (apply)
                    apply(ids(), int64_t(k), true);
                else
                    m_session.project.editRegions(ids(), [set, k](Track &, Region &x){ set(x, int64_t(k)); }); } };
            item.checked = int64_t(k) == current;
            items.push_back(std::move(item));
        }

        const SkIRect wr { worldRect() };
        const float top { TitleHeight + 3.f + float(index) * RowHeight };
        m_session.menuBelow = SkIRect::MakeXYWH(wr.x() + int(std::floor(float(wr.width()) * 0.44f) + 8.f), wr.y() + int(top), 60, int(RowHeight));

        if (m_session.showMenu)
            m_session.showMenu(items, &e);

        return;
    }

    case Row::Kind::Swatch:
    {
        std::vector<MenuItem> items;
        items.push_back({ "Track Color", [this]{ m_session.project.editRegions(ids(), [](Track &, Region &x){ x.color = -1; }); }, true, r->color < 0 });
        items.push_back({});

        for (int k = 0; k < ColorCount; k++)
        {
            MenuItem item { "Color " + std::to_string(k + 1), [this, k]{
                m_session.project.editRegions(ids(), [k](Track &, Region &x){ x.color = k; }); } };
            item.checked = r->color == k;
            item.icon = SwatchImage(ColorsRegion[k]);
            items.push_back(std::move(item));
        }

        if (m_session.showMenu)
            m_session.showMenu(items, &e);

        return;
    }

    case Row::Kind::Number:
        // Dragged up and down (when it moves)
        m_dragRow = index;
        m_dragY = p.y();
        m_dragged = false;
        m_origins.clear();

        for (const uint64_t id : ids())
            if (const Region *x { project.findRegion(id) })
                m_origins.emplace_back(id, row.get(*x));

        grabPointer(true);
        redraw();
        return;
    }
}

void RegionInspector::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKCanvas::pointerMoveEvent(e);

    if (m_dragRow < 0 || size_t(m_dragRow) >= m_rows.size())
        return;

    Project &project { m_session.project };
    const SkPoint p { pointerPos() };
    const float dy { m_dragY - p.y() };

    if (!m_dragged && std::abs(dy) < 2.f)
        return;

    if (!m_dragged)
    {
        project.pushUndo();
        m_dragged = true;
    }

    // Up: more. Shift: finer. Option-Shift: all of them to the same value (else each by as much)
    const Row row { m_rows[size_t(m_dragRow)] };
    const double scale { Shift() && !Alt() ? 0.25 : 1.0 };
    const int64_t delta { int64_t(std::lround(double(dy) * row.perPoint * scale)) };
    const bool absolute { Shift() && Alt() };
    const int64_t firstOrigin { m_origins.empty() ? 0 : m_origins.front().second };

    for (const auto &[id, origin] : m_origins)
    {
        const int64_t v { std::clamp((absolute ? firstOrigin : origin) + delta, row.min, row.max) };
        if (row.apply)
            row.apply({ id }, v, false);
        else
            project.editRegions({ id }, [&row, v](Track &, Region &x){ row.set(x, v); }, false);
    }
}
