#include <UI/FlexInspector.h>
#include <UI/QuickHelp.h>
#include <UI/Theme.h>
#include <UI/TracksArea.h>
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

std::string Fixed(float v, int decimals, const char *unit = "")
{
    char text[32];
    snprintf(text, sizeof(text), "%.*f%s", decimals, double(v), unit);
    return text;
}

}

FlexInspector::FlexInspector(Session &session, AKNode *parent) noexcept : AKCanvas(parent), m_session(session)
{
    layout().setFlexShrink(0.f);
    layout().setHeight(TitleHeight);

    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Selection | Project::Structure | Project::Flex))
            rebuild();
    });

    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        const int row { rowAt(pointerPos().y()) };

        if (row < 0)
            return { "Flex", "How the selected audio track's audio is stretched (Flex Time) or its notes' pitch edited (Flex Pitch). Click the title to fold it." };

        static const std::vector<std::pair<std::string, std::string>> Texts {
            { "Flex Mode", "Off; Flex Pitch, to edit each note's pitch; or how Flex Time stretches audio: Slicing and Rhythmic for drums, Monophonic for "
                           "single voices, Polyphonic for chords and mixes, Speed and Tempophone as effects. Automatic picks one by listening." },
            { "Fill Gaps", "Slicing: what's left between slices pulled apart goes on sounding, fading out (Decay). Off: silence." },
            { "Decay", "How fast what fills the gaps fades away." },
            { "Slice Length", "Slicing: how much of each slice plays (shorter: tighter, gated)." },
            { "Loop Length", "Rhythmic: the end of each slice looped to fill the gap after it." },
            { "Loop Offset", "Rhythmic: the loop moved this much earlier (away from the next attack)." },
            { "Percussive", "Monophonic: the attacks play as they were, only what's between them is stretched." },
            { "Complex", "Polyphonic: weaker transients count too: better for dense, complex material." },
            { "Grain Size", "Tempophone: the length of the grains the audio is cut into (a tape-like, grainy sound)." },
            { "Crossfade", "Tempophone: how much the grains overlap (0: hard cuts)." },
            { "Formant Track", "Flex Pitch: how much the formants stay where they are when notes move (lower: they follow the pitch)." },
            { "Formant Shift", "Flex Pitch: moves every formant up or down (a smaller or bigger voice), in semitones." },
        };

        for (const auto &[label, text] : Texts)
            if (m_rows[size_t(row)].label == label)
                return { label, text };

        return { m_rows[size_t(row)].label, "" };
    });

    rebuild();
}

const Track *FlexInspector::track() const noexcept
{
    const Track *t { m_session.project.selectedTrack() };
    return t && t->kind == Track::Kind::Audio ? t : nullptr;
}

int FlexInspector::rowAt(float y) const noexcept
{
    if (y < TitleHeight || !m_open)
        return -1;

    const int row { int((y - TitleHeight - 3.f) / RowHeight) };
    return row >= 0 && row < int(m_rows.size()) ? row : -1;
}

void FlexInspector::rebuild() noexcept
{
    const Track *t { track() };
    m_rows.clear();
    setVisible(t != nullptr);

    if (!t)
        return;

    const auto check { [this](const char *label, bool FlexParams::*member) {
        m_rows.push_back({ label, true, [member](const FlexParams &x){ return x.*member ? 1.f : 0.f; },
                           [member](FlexParams &x, float v){ x.*member = v >= 0.5f; } });
    } };
    const auto value { [this](const char *label, float FlexParams::*member, float min, float max, float reset, float perPoint, std::function<std::string(float)> text) {
        m_rows.push_back({ label, false, [member](const FlexParams &x){ return x.*member; }, [member](FlexParams &x, float v){ x.*member = v; },
                           std::move(text), min, max, reset, perPoint });
    } };
    const auto ms { [](float v){ return std::to_string(int(std::lround(v * 1000.f))) + " ms"; } };
    const auto percent { [](float v){ return std::to_string(int(std::lround(v * 100.f))) + " %"; } };

    m_rows.push_back({ "Flex Mode" });

    if (t->flexOn || t->flexMode != FlexMode::Off)
        switch (t->flexMode)
        {
        case FlexMode::Slicing:
            check("Fill Gaps", &FlexParams::fillGaps);
            value("Decay", &FlexParams::decay, 0.f, 1.f, 0.10f, 0.005f, [](float v){ return Fixed(v, 2); });
            value("Slice Length", &FlexParams::sliceLength, 0.1f, 1.f, 1.f, 0.005f, percent);
            break;
        case FlexMode::Rhythmic:
            value("Loop Length", &FlexParams::loopLength, 0.01f, 0.5f, 0.10f, 0.002f, ms);
            value("Decay", &FlexParams::loopDecay, 0.f, 1.f, 0.5f, 0.005f, percent);
            value("Loop Offset", &FlexParams::loopOffset, 0.f, 0.1f, 0.f, 0.0005f, ms);
            break;
        case FlexMode::Monophonic:
            check("Percussive", &FlexParams::percussive);
            break;
        case FlexMode::Polyphonic:
            check("Complex", &FlexParams::complex);
            break;
        case FlexMode::Tempophone:
            value("Grain Size", &FlexParams::grainSize, 0.01f, 0.25f, 0.05f, 0.001f, ms);
            value("Crossfade", &FlexParams::crossfade, 0.f, 1.f, 0.5f, 0.005f, [](float v){ return Fixed(v, 2); });
            break;
        case FlexMode::Pitch:
            value("Formant Track", &FlexParams::formantTrack, 0.f, 1.f, 1.f, 0.005f, [](float v){ return Fixed(v, 2); });
            value("Formant Shift", &FlexParams::formantShift, -12.f, 12.f, 0.f, 0.05f, [](float v){ return Fixed(v, 1); });
            break;
        default:
            break;
        }

    const float height { TitleHeight + (m_open ? float(m_rows.size()) * RowHeight + BottomPad : 0.f) };

    if (layout().height().value != height)
        layout().setHeight(height);

    redraw();
}

void FlexInspector::draw(SkCanvas &c, const SkSize &s)
{
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), PanelBackground);
    setOpaque();
    FillRect(c, SkRect::MakeWH(s.width(), TitleHeight), PanelHeader);
    FillRect(c, SkRect::MakeXYWH(0.f, s.height() - 1.f, s.width(), 1.f), Divider);

    const Track *t { track() };

    if (!t)
        return;

    const SkFont title { Font(12.f) }, label { Font(10.5f) }, value { Font(10.5f, Weight::Medium) };
    SkPathBuilder tri;

    if (m_open)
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
    tp.setColor(TextSecondary);
    c.drawPath(tri.detach(), tp);
    DrawText(c, "Flex", 22.f, CenterBaseline(title, 0.f, TitleHeight), title, Text);

    if (!m_open)
        return;

    const float labelRight { std::floor(s.width() * 0.44f) }, valueX { labelRight + 8.f };

    for (size_t i = 0; i < m_rows.size(); i++)
    {
        const Row &row { m_rows[i] };
        const float top { TitleHeight + 3.f + float(i) * RowHeight };
        const float base { CenterBaseline(label, top, RowHeight) };
        DrawText(c, row.label + ":", labelRight, base, label, TextSecondary, Align::Right);

        if (i == 0)
        {
            // The mode's menu (Off while the Track Flex button is off)
            const std::string shown { !t->flexOn || t->flexMode == FlexMode::Off ? "Off" : FlexModeNames[size_t(t->flexMode)] };
            const float w { DrawText(c, shown, valueX, base, value, Text) };
            const float ax { valueX + w + 7.f }, ay { top + RowHeight * 0.5f };
            SkPathBuilder up, down;
            up.moveTo(ax - 2.5f, ay - 1.f);
            up.lineTo(ax + 2.5f, ay - 1.f);
            up.lineTo(ax, ay - 4.f);
            down.moveTo(ax - 2.5f, ay + 1.f);
            down.lineTo(ax + 2.5f, ay + 1.f);
            down.lineTo(ax, ay + 4.f);
            c.drawPath(up.detach(), tp);
            c.drawPath(down.detach(), tp);
            continue;
        }

        const float v { row.get(t->flexParams) };

        if (row.check)
        {
            const SkRect box { SkRect::MakeXYWH(valueX, top + 3.5f, 11.f, 11.f) };
            FillRRect(c, box, 2.5f, v >= 0.5f ? Accent : 0xFF5A5A5A);

            if (v >= 0.5f)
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

            continue;
        }

        DrawText(c, row.text(v), valueX, base, value, m_dragRow == int(i) ? 0xFF8FC2FF : Text);
    }
}

void FlexInspector::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);
    Project &project { m_session.project };
    const Track *t { track() };

    if (e.button != BTN_LEFT || !t)
        return;

    const SkPoint p { pointerPos() };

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
                FlexParams params { t->flexParams };
                m_rows[size_t(row)].set(params, m_rows[size_t(row)].reset);
                project.setFlexParams(t->id, params);
            }

            redraw();
        }

        return;
    }

    m_session.onEndEditing.notify();

    if (p.y() < TitleHeight)
    {
        m_open = !m_open;
        rebuild();
        return;
    }

    const int index { rowAt(p.y()) };

    if (index < 0)
        return;

    if (index == 0)
    {
        const SkIRect wr { worldRect() };
        const float top { TitleHeight + 3.f };
        m_session.menuBelow = SkIRect::MakeXYWH(wr.x() + int(std::floor(float(wr.width()) * 0.44f) + 8.f), wr.y() + int(top), 80, int(RowHeight));
        ShowFlexModeMenu(m_session, { t->id }, t->flexOn ? t->flexMode : FlexMode::Off, &e);
        return;
    }

    const Row &row { m_rows[size_t(index)] };

    if (row.check)
    {
        FlexParams params { t->flexParams };
        row.set(params, row.get(params) >= 0.5f ? 0.f : 1.f);
        project.setFlexParams(t->id, params);
        return;
    }

    m_dragRow = index;
    m_dragY = p.y();
    m_dragFrom = row.get(t->flexParams);
    m_dragged = false;
    grabPointer(true);
    redraw();
}

void FlexInspector::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKCanvas::pointerMoveEvent(e);
    const Track *t { track() };

    if (m_dragRow < 0 || size_t(m_dragRow) >= m_rows.size() || !t)
        return;

    Project &project { m_session.project };
    const float dy { m_dragY - pointerPos().y() };

    if (!m_dragged && std::abs(dy) < 2.f)
        return;

    if (!m_dragged)
    {
        project.pushUndo("Flex Parameters");
        m_dragged = true;
    }

    // Up: more. Shift: finer
    const Row &row { m_rows[size_t(m_dragRow)] };
    FlexParams params { t->flexParams };
    row.set(params, std::clamp(m_dragFrom + dy * row.perPoint * (Shift() ? 0.25f : 1.f), row.min, row.max));
    project.setFlexParams(t->id, params, false);
}
