#include <UI/DrummerEditor.h>
#include <UI/QuickHelp.h>
#include <UI/Theme.h>
#include <Model/Presets.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkPath.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>

using namespace CZ;
using namespace LV::Theme;

namespace LV
{

static constexpr SkColor PanelBg { 0xFF2E2E2E }, Well { 0xFF242424 }, WellLine { 0xFF3A3A3A }, Track_ { 0xFF1E1E1E };
static constexpr float Pad { 14.f };

// The kit as Logic lists it, top to bottom
static constexpr KitPiece PieceOrder[] { KitPiece::Cymbals, KitPiece::HiHat, KitPiece::Ride, KitPiece::KickSnare, KitPiece::Toms };

DrummerEditor::DrummerEditor(Session &s, AKNode *parent) noexcept : AKCanvas(parent), session(s)
{
    layout().setFlex(1.f);
    layout().setMinHeight(0.f);

    s.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Selection | Project::Regions | Project::Structure))
            updateRegion();

        if (changes & (Project::Selection | Project::Regions | Project::Structure | Project::Notes))
            redraw();
    });

    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        int index { 0 };

        switch (partAt(pointerPos(), index))
        {
        case Part::Drummer:    return { "Drummer", "Click to choose another drummer for the track: its Drummer regions take their default preset." };
        case Part::Preset:     return { "Preset", "The region's preset: click to load another, or to save its settings as one of yours." };
        case Part::Regenerate: return { "Regenerate", "Plays another take of the same settings." };
        case Part::Convert:    return { "Convert to MIDI Region", "Keeps the notes it plays now, as a normal MIDI region to edit in the Piano Roll." };
        case Part::Pad:        return { "XY Pad", "Drag the puck: left is simpler, right more complex; up louder, down softer." };
        case Part::PieceOn:    return { "Kit Piece", "Turns the piece on or off: off, the drummer doesn't play it." };
        case Part::PiecePattern: return { "Pattern", "Which pattern the piece plays: to the right, busier." };
        case Part::Fills:      return { "Fills", "How many fills the drummer plays, and how long. Drag up or down." };
        case Part::Swing:      return { "Swing", "How much the 8ths (or 16ths) shuffle. Drag up or down." };
        case Part::FillsLock:
        case Part::SwingLock:  return { "Lock", "Locked, choosing a preset or another drummer doesn't change it." };
        case Part::Swing8:
        case Part::Swing16:    return { "Swing Note", "Which notes swing: 8ths or 16ths." };
        case Part::Feel:       return { "Feel", "Pull: behind the beat, laid back. Push: ahead of it, urgent." };
        case Part::Ghost:      return { "Ghost Notes", "How loud the soft snare notes between the hits are." };
        case Part::HiHat:      return { "Hi-Hat", "How open the hi-hat plays: closed to open." };
        case Part::HalfTime:   return { "Half-time", "Plays the groove at half the tempo: the snare on 3." };
        default: break;
        }

        return { "Drummer Editor", "How the drummer plays the selected Drummer region (yellow). Its notes are generated again whenever it changes." };
    });
}

const Region *DrummerEditor::region() const noexcept
{
    return m_regionId ? session.project.findRegion(m_regionId) : nullptr;
}

void DrummerEditor::updateRegion() noexcept
{
    for (const Track &t : session.project.tracks())
        for (const Region &r : t.regions)
            if (r.selected && r.drummer)
            {
                if (m_regionId != r.id)
                {
                    m_regionId = r.id;
                    redraw();
                }

                return;
            }

    // The one shown last, if it's still a Drummer region
    if (const Region *r { region() }; !r || !r->drummer)
        m_regionId = 0;
}

DrummerEditor::Layout DrummerEditor::layoutFor(const SkSize &s) const noexcept
{
    Layout l;
    const float h { std::max(s.height(), 170.f) };
    float x { Pad - m_scrollX };

    // The drummer's card
    l.card = SkRect::MakeXYWH(x, Pad, 230.f, h - 2 * Pad);
    l.drummer = SkRect::MakeXYWH(x + 8.f, Pad + 8.f, 214.f, 48.f);
    l.preset = SkRect::MakeXYWH(x + 58.f, l.card.bottom() - 62.f, 164.f, 20.f);
    l.regenerate = SkRect::MakeXYWH(x + 8.f, l.card.bottom() - 30.f, 90.f, 22.f);
    l.convert = SkRect::MakeXYWH(x + 104.f, l.card.bottom() - 30.f, 118.f, 22.f);
    x = l.card.right() + 16.f;

    // The XY pad: square, as tall as it fits
    const float side { std::clamp(h - 2 * Pad, 120.f, 320.f) };
    l.pad = SkRect::MakeXYWH(x, Pad, side, side);
    x = l.pad.right() + 20.f;

    // The kit
    l.kit = SkRect::MakeXYWH(x, Pad, 250.f, h - 2 * Pad);
    const float rowH { std::min(34.f, (l.kit.height() - 22.f) / 5.f) };

    for (int i = 0; i < 5; i++)
    {
        const float y { l.kit.top() + 22.f + rowH * float(i) };
        l.pieceOn[i] = SkRect::MakeXYWH(x, y + rowH * 0.5f - 9.f, 18.f, 18.f);
        l.pieceSlider[i] = SkRect::MakeXYWH(x + 120.f, y + rowH * 0.5f - 8.f, 126.f, 16.f);
    }

    x = l.kit.right() + 20.f;

    // Fills and Swing
    const float knobsTop { Pad + 22.f }, gap { std::max(76.f, (h - 2 * Pad - 22.f) * 0.5f) };
    l.fills = SkRect::MakeXYWH(x + 10.f, knobsTop, 56.f, 56.f);
    l.fillsLock = SkRect::MakeXYWH(x + 76.f, knobsTop + 20.f, 16.f, 16.f);
    l.swing = SkRect::MakeXYWH(x + 10.f, knobsTop + gap, 56.f, 56.f);
    l.swingLock = SkRect::MakeXYWH(x + 76.f, knobsTop + gap + 20.f, 16.f, 16.f);
    l.swing8 = SkRect::MakeXYWH(x + 104.f, knobsTop + gap + 8.f, 42.f, 18.f);
    l.swing16 = SkRect::MakeXYWH(x + 104.f, knobsTop + gap + 30.f, 42.f, 18.f);
    x += 170.f;

    // Details
    l.details = SkRect::MakeXYWH(x, Pad, 230.f, h - 2 * Pad);
    const float step { std::min(40.f, (l.details.height() - 22.f) / 4.f) };
    l.feel = SkRect::MakeXYWH(x + 90.f, Pad + 22.f + step * 0.5f - 6.f, 136.f, 12.f);
    l.ghost = SkRect::MakeXYWH(x + 90.f, Pad + 22.f + step * 1.5f - 6.f, 136.f, 12.f);
    l.hiHat = SkRect::MakeXYWH(x + 90.f, Pad + 22.f + step * 2.5f - 6.f, 136.f, 12.f);
    l.halfTime = SkRect::MakeXYWH(x, Pad + 22.f + step * 3.5f - 9.f, 120.f, 18.f);
    l.width = x + 230.f + Pad + m_scrollX;
    return l;
}

DrummerEditor::Part DrummerEditor::partAt(const SkPoint &p, int &index) const noexcept
{
    if (!region())
        return Part::None;

    const Layout l { layoutFor(size()) };
    const auto in = [&p](const SkRect &r, float grow = 0.f){ return r.makeOutset(grow, grow).contains(p.x(), p.y()); };

    if (in(l.drummer)) return Part::Drummer;
    if (in(l.preset)) return Part::Preset;
    if (in(l.regenerate)) return Part::Regenerate;
    if (in(l.convert)) return Part::Convert;
    if (in(l.pad)) return Part::Pad;

    for (int i = 0; i < 5; i++)
    {
        index = i;

        if (in(SkRect::MakeLTRB(l.pieceOn[i].left(), l.pieceOn[i].top(), l.pieceSlider[i].left() - 6.f, l.pieceOn[i].bottom())))
            return Part::PieceOn;

        if (in(l.pieceSlider[i], 3.f))
            return Part::PiecePattern;
    }

    if (in(l.fills)) return Part::Fills;
    if (in(l.fillsLock, 3.f)) return Part::FillsLock;
    if (in(l.swing)) return Part::Swing;
    if (in(l.swingLock, 3.f)) return Part::SwingLock;
    if (in(l.swing8)) return Part::Swing8;
    if (in(l.swing16)) return Part::Swing16;
    if (in(l.feel, 6.f)) return Part::Feel;
    if (in(l.ghost, 6.f)) return Part::Ghost;
    if (in(l.hiHat, 6.f)) return Part::HiHat;
    if (in(l.halfTime)) return Part::HalfTime;
    return Part::None;
}

/* ---------------------------------------------- Draw ------------------------------------------- */

static void DrawLock(SkCanvas &c, const SkRect &r, bool locked)
{
    const SkColor color { locked ? DrummerRegion : TextTertiary };
    const SkRect body { SkRect::MakeLTRB(r.left() + 2.f, r.top() + r.height() * 0.45f, r.right() - 2.f, r.bottom() - 1.f) };
    FillRRect(c, body, 2.f, color);
    SkPaint shackle;
    shackle.setAntiAlias(true);
    shackle.setStyle(SkPaint::kStroke_Style);
    shackle.setStrokeWidth(1.6f);
    shackle.setColor(color);
    const float w { body.width() * 0.62f }, cx { locked ? body.centerX() : body.centerX() + w * 0.35f };
    SkPathBuilder path;
    path.moveTo(cx - w * 0.5f, body.top());
    path.lineTo(cx - w * 0.5f, r.top() + w * 0.5f + 1.f);
    path.arcTo(SkRect::MakeLTRB(cx - w * 0.5f, r.top() + 1.f, cx + w * 0.5f, r.top() + 1.f + w), 180.f, 180.f, false);
    path.lineTo(cx + w * 0.5f, locked ? body.top() : body.top() - 2.f);
    c.drawPath(path.detach(), shackle);
}

static void DrawKnob(SkCanvas &c, const SkRect &r, float value, bool enabled)
{
    // A dark knob with an arc of how far it's turned (Logic's are yellow, for Drummer)
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(0xFF3C3C3C);
    c.drawOval(r.makeInset(6.f, 6.f), p);
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeWidth(3.f);
    p.setStrokeCap(SkPaint::kRound_Cap);
    p.setColor(Track_);
    c.drawArc(r.makeInset(2.f, 2.f), 135.f, 270.f, false, p);
    p.setColor(enabled ? DrummerRegion : 0xFF6A6A6A);

    if (value > 0.001f)
        c.drawArc(r.makeInset(2.f, 2.f), 135.f, 270.f * value, false, p);

    const float a { (135.f + 270.f * value) * float(M_PI) / 180.f }, rad { r.width() * 0.5f - 10.f };
    p.setStrokeWidth(2.f);
    p.setColor(Text);
    c.drawLine(r.centerX() + std::cos(a) * rad * 0.35f, r.centerY() + std::sin(a) * rad * 0.35f,
               r.centerX() + std::cos(a) * rad, r.centerY() + std::sin(a) * rad, p);
}

// A thin slider, filled from @p from (0: its left, 0.5: its middle) to @p value
static void DrawSlider(SkCanvas &c, const SkRect &r, float value, float from = 0.f)
{
    const SkRect groove { SkRect::MakeXYWH(r.left(), r.centerY() - 2.f, r.width(), 4.f) };
    FillRRect(c, groove, 2.f, Track_);
    const float vx { r.left() + r.width() * std::clamp(value, 0.f, 1.f) }, fx { r.left() + r.width() * from };
    FillRRect(c, SkRect::MakeLTRB(std::min(vx, fx), groove.top(), std::max(vx, fx), groove.bottom()), 2.f, DrummerRegion);
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(0xFFE8E8E8);
    c.drawCircle(vx, r.centerY(), 6.f, p);
}

static std::string Initials(const std::string &name)
{
    std::string out;

    for (size_t i = 0; i < name.size() && out.size() < 2; i++)
        if (i == 0 || name[i - 1] == ' ')
            out += char(std::toupper((unsigned char)name[i]));

    return out;
}

void DrummerEditor::draw(SkCanvas &c, const SkSize &s)
{
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), PanelBg);
    setOpaque();
    const SkFont body { Font(11.5f) }, small { Font(10.5f) }, caption { Font(10.f, Weight::Semibold) }, title { Font(15.f, Weight::Semibold) };
    Track *track { nullptr };
    const Region *r { m_regionId ? session.project.findRegion(m_regionId, &track) : nullptr };

    if (!r || !track)
    {
        DrawText(c, "Select a Drummer region (yellow) to see how the drummer plays it.", s.width() * 0.5f, s.height() * 0.45f, body, TextTertiary, Align::Center);
        DrawText(c, "Library › Drummer makes a track a Drummer track (Track › New Drummer Track).", s.width() * 0.5f, s.height() * 0.45f + 18.f, small, TextTertiary, Align::Center);
        return;
    }

    const DrummerParams &p { r->drummerParams };
    const DrummerInfo &d { session.project.drummerOf(*track) };
    const Layout l { layoutFor(s) };
    m_scrollX = std::clamp(m_scrollX, 0.f, std::max(0.f, l.width - s.width()));

    /* The drummer's card */
    FillRRect(c, l.card, 8.f, Well);
    SkPaint avatar;
    avatar.setAntiAlias(true);
    avatar.setColor(DrummerRegion);
    c.drawCircle(l.drummer.left() + 22.f, l.drummer.centerY(), 21.f, avatar);
    DrawText(c, Initials(d.name), l.drummer.left() + 22.f, CenterBaseline(Font(14.f, Weight::Bold), l.drummer.top(), l.drummer.height()),
             Font(14.f, Weight::Bold), DrummerInk, Align::Center);
    const float nameWidth { DrawText(c, d.name, l.drummer.left() + 52.f, l.drummer.top() + 21.f, title, Text) };
    DrawText(c, "⌄", l.drummer.left() + 58.f + nameWidth, l.drummer.top() + 18.f, body, TextSecondary);
    DrawText(c, d.genre + (d.brushes ? " · Brushes" : ""), l.drummer.left() + 52.f, l.drummer.top() + 38.f, small, TextTertiary);

    // Their style, as many lines as fit above the preset
    {
        float y { l.drummer.bottom() + 18.f };
        std::string line, word;
        std::vector<std::string> lines;
        const float maxWidth { l.card.width() - 20.f };

        for (size_t i = 0; i <= d.description.size(); i++)
        {
            if (i < d.description.size() && d.description[i] != ' ')
            {
                word += d.description[i];
                continue;
            }

            const std::string next { line.empty() ? word : line + " " + word };

            if (TextWidth(next, small) > maxWidth && !line.empty())
            {
                lines.push_back(line);
                line = word;
            }
            else
                line = next;

            word.clear();
        }

        if (!line.empty())
            lines.push_back(line);

        for (const std::string &text : lines)
        {
            if (y > l.preset.top() - 10.f)
                break;

            DrawText(c, text, l.card.left() + 10.f, y, small, TextSecondary);
            y += 15.f;
        }
    }

    DrawText(c, "Preset", l.card.left() + 10.f, CenterBaseline(body, l.preset.top(), l.preset.height()), body, TextSecondary);
    DrawPopup(c, l.preset, p.preset.empty() ? "Edited" : p.preset);
    DrawPlate(c, l.regenerate, PaneBarButton, 4.f);
    DrawText(c, "Regenerate", l.regenerate.centerX(), CenterBaseline(body, l.regenerate.top(), l.regenerate.height()), body, Text, Align::Center);
    DrawPlate(c, l.convert, PaneBarButton, 4.f);
    DrawText(c, "Convert to MIDI", l.convert.centerX(), CenterBaseline(body, l.convert.top(), l.convert.height()), body, Text, Align::Center);

    /* The XY pad */
    FillRRect(c, l.pad, 8.f, Well);

    for (int i = 1; i < 4; i++)
    {
        FillRect(c, SkRect::MakeXYWH(l.pad.left() + l.pad.width() * float(i) / 4.f, l.pad.top() + 6.f, 1.f, l.pad.height() - 12.f), WellLine);
        FillRect(c, SkRect::MakeXYWH(l.pad.left() + 6.f, l.pad.top() + l.pad.height() * float(i) / 4.f, l.pad.width() - 12.f, 1.f), WellLine);
    }

    DrawText(c, "Loud", l.pad.centerX(), l.pad.top() + 16.f, small, TextTertiary, Align::Center);
    DrawText(c, "Soft", l.pad.centerX(), l.pad.bottom() - 8.f, small, TextTertiary, Align::Center);
    DrawText(c, "Simple", l.pad.left() + 8.f, l.pad.centerY() - 5.f, small, TextTertiary);
    DrawText(c, "Complex", l.pad.right() - 8.f, l.pad.centerY() - 5.f, small, TextTertiary, Align::Right);
    const float px { l.pad.left() + 10.f + (l.pad.width() - 20.f) * p.complexity }, py { l.pad.bottom() - 10.f - (l.pad.height() - 20.f) * p.loudness };
    SkPaint puck;
    puck.setAntiAlias(true);
    puck.setColor(SkColorSetA(DrummerRegion, 0x40));
    c.drawCircle(px, py, 16.f, puck);
    puck.setColor(DrummerRegion);
    c.drawCircle(px, py, 9.f, puck);

    /* The kit */
    DrawText(c, "KIT", l.kit.left(), l.kit.top() + 10.f, caption, TextTertiary);

    for (int i = 0; i < 5; i++)
    {
        const int piece { int(PieceOrder[i]) };
        const bool on { p.pieceOn[piece] };
        SkPaint dot;
        dot.setAntiAlias(true);
        dot.setColor(on ? DrummerRegion : 0xFF4A4A4A);
        c.drawCircle(l.pieceOn[i].centerX(), l.pieceOn[i].centerY(), 8.f, dot);
        DrawText(c, KitPieceName(PieceOrder[i]), l.pieceOn[i].right() + 8.f, CenterBaseline(body, l.pieceOn[i].top(), l.pieceOn[i].height()), body, on ? Text : TextTertiary);

        // The slider: a notch per pattern
        const SkRect &sr { l.pieceSlider[i] };
        const int patterns { KitPiecePatterns(PieceOrder[i]) };
        FillRRect(c, SkRect::MakeXYWH(sr.left(), sr.centerY() - 2.f, sr.width(), 4.f), 2.f, Track_);

        for (int n = 0; n < patterns; n++)
        {
            const float nx { sr.left() + sr.width() * float(n) / float(std::max(1, patterns - 1)) };
            FillRect(c, SkRect::MakeXYWH(nx - 0.5f, sr.centerY() - 6.f, 1.f, 12.f), 0xFF555555);
        }

        const float tx { sr.left() + sr.width() * float(std::clamp(p.pattern[piece], 0, patterns - 1)) / float(std::max(1, patterns - 1)) };
        FillRRect(c, SkRect::MakeXYWH(tx - 5.f, sr.centerY() - 7.f, 10.f, 14.f), 3.f, on ? DrummerRegion : 0xFF6A6A6A);
    }

    /* Fills and Swing */
    DrawText(c, "FILLS", l.fills.left() - 10.f, l.kit.top() + 10.f, caption, TextTertiary);
    DrawKnob(c, l.fills, p.fills, true);
    DrawLock(c, l.fillsLock, p.fillsLocked);
    DrawText(c, "SWING", l.swing.left() - 10.f, l.swing.top() - 8.f, caption, TextTertiary);
    DrawKnob(c, l.swing, p.swing, true);
    DrawLock(c, l.swingLock, p.swingLocked);
    DrawPlate(c, l.swing8, !p.swing16 ? Accent : PaneBarButton, 4.f);
    DrawText(c, "8th", l.swing8.centerX(), CenterBaseline(small, l.swing8.top(), l.swing8.height()), small, Text, Align::Center);
    DrawPlate(c, l.swing16, p.swing16 ? Accent : PaneBarButton, 4.f);
    DrawText(c, "16th", l.swing16.centerX(), CenterBaseline(small, l.swing16.top(), l.swing16.height()), small, Text, Align::Center);

    /* Details */
    DrawText(c, "DETAILS", l.details.left(), l.details.top() + 10.f, caption, TextTertiary);
    DrawText(c, "Feel", l.details.left(), CenterBaseline(body, l.feel.top(), l.feel.height()), body, TextSecondary);
    DrawText(c, "Pull", l.feel.left(), l.feel.top() - 3.f, Font(9.f), TextTertiary);
    DrawText(c, "Push", l.feel.right(), l.feel.top() - 3.f, Font(9.f), TextTertiary, Align::Right);
    DrawSlider(c, l.feel, p.feel * 0.5f + 0.5f, 0.5f);
    DrawText(c, "Ghost Notes", l.details.left(), CenterBaseline(body, l.ghost.top(), l.ghost.height()), body, TextSecondary);
    DrawSlider(c, l.ghost, p.ghostNotes);
    DrawText(c, "Hi-Hat", l.details.left(), CenterBaseline(body, l.hiHat.top(), l.hiHat.height()), body, TextSecondary);
    DrawText(c, "Closed", l.hiHat.left(), l.hiHat.top() - 3.f, Font(9.f), TextTertiary);
    DrawText(c, "Open", l.hiHat.right(), l.hiHat.top() - 3.f, Font(9.f), TextTertiary, Align::Right);
    DrawSlider(c, l.hiHat, p.hiHatOpen);
    DrawCheckbox(c, l.halfTime, p.halfTime, "Half-time");
}

/* --------------------------------------------- Input ------------------------------------------- */

void DrummerEditor::edit(const std::function<void(DrummerParams &)> &change, bool undo) noexcept
{
    const Region *r { region() };

    if (!r)
        return;

    DrummerParams params { r->drummerParams };
    change(params);

    if (params == r->drummerParams)
        return;

    session.project.setDrummerParams(m_regionId, params, undo);
    redraw();
}

void DrummerEditor::dragTo(const SkPoint &pt) noexcept
{
    const Layout l { layoutFor(size()) };
    const auto along = [&pt](const SkRect &r){ return std::clamp((pt.x() - r.left()) / std::max(1.f, r.width()), 0.f, 1.f); };
    const int index { m_dragIndex };
    const float knob { std::clamp(m_dragValue + (m_dragStart.y() - pt.y()) / 150.f, 0.f, 1.f) };

    edit([&](DrummerParams &p){
        switch (m_drag)
        {
        case Part::Pad:
            p.complexity = std::clamp((pt.x() - l.pad.left() - 10.f) / (l.pad.width() - 20.f), 0.f, 1.f);
            p.loudness = std::clamp((l.pad.bottom() - 10.f - pt.y()) / (l.pad.height() - 20.f), 0.f, 1.f);
            break;
        case Part::PiecePattern:
        {
            const KitPiece piece { PieceOrder[index] };
            const int patterns { KitPiecePatterns(piece) };
            p.pattern[int(piece)] = std::clamp(int(std::lround(along(l.pieceSlider[index]) * float(patterns - 1))), 0, patterns - 1);
            p.pieceOn[int(piece)] = true;
            break;
        }
        case Part::Fills:  p.fills = knob; break;
        case Part::Swing:  p.swing = knob; break;
        case Part::Feel:   p.feel = along(l.feel) * 2.f - 1.f; break;
        case Part::Ghost:  p.ghostNotes = along(l.ghost); break;
        case Part::HiHat:  p.hiHatOpen = along(l.hiHat); break;
        default: return;
        }

        p.preset.clear();
    }, false);
}

void DrummerEditor::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    if (!e.pressed)
    {
        if (m_drag != Part::None)
        {
            m_drag = Part::None;
            grabPointer(false);
        }

        return;
    }

    int index { 0 };
    const SkPoint pt { pointerPos() };
    const Part part { partAt(pt, index) };
    const Region *r { region() };

    if (!r)
        return;

    switch (part)
    {
    case Part::Drummer: showDrummerMenu(e); return;
    case Part::Preset: showPresetMenu(e); return;
    case Part::Regenerate:
        edit([](DrummerParams &p){ p.seed = p.seed * 1664525u + 1013904223u; if (!p.seed) p.seed = 1; });
        return;
    case Part::Convert:
        session.project.convertDrummerToMidi(m_regionId);
        return;
    case Part::PieceOn:
        edit([index](DrummerParams &p){ p.pieceOn[int(PieceOrder[index])] = !p.pieceOn[int(PieceOrder[index])]; p.preset.clear(); });
        return;
    case Part::FillsLock: edit([](DrummerParams &p){ p.fillsLocked = !p.fillsLocked; }); return;
    case Part::SwingLock: edit([](DrummerParams &p){ p.swingLocked = !p.swingLocked; }); return;
    case Part::Swing8: edit([](DrummerParams &p){ p.swing16 = false; p.preset.clear(); }); return;
    case Part::Swing16: edit([](DrummerParams &p){ p.swing16 = true; p.preset.clear(); }); return;
    case Part::HalfTime: edit([](DrummerParams &p){ p.halfTime = !p.halfTime; p.preset.clear(); }); return;
    case Part::Pad: case Part::PiecePattern: case Part::Fills: case Part::Swing: case Part::Feel: case Part::Ghost: case Part::HiHat:
        // A drag: one undo step for all of it
        session.project.pushUndo();
        m_drag = part;
        m_dragIndex = index;
        m_dragStart = pt;
        m_dragValue = part == Part::Fills ? r->drummerParams.fills : part == Part::Swing ? r->drummerParams.swing : 0.f;
        grabPointer(true);

        // Knobs turn as the pointer goes up or down; the rest jump to where it's pressed
        if (part != Part::Fills && part != Part::Swing)
            dragTo(pt);
        return;
    default: return;
    }
}

void DrummerEditor::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKCanvas::pointerMoveEvent(e);

    if (m_drag != Part::None)
        dragTo(pointerPos());
}

void DrummerEditor::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    AKCanvas::pointerScrollEvent(e);
    const float speed { e.source == CZPointerScrollEvent::Wheel || e.source == CZPointerScrollEvent::WheelLegacy ? 4.f : 1.5f };
    const float d { (e.hasX ? e.axes.x() : 0.f) + (e.hasY ? e.axes.y() : 0.f) };
    m_scrollX = std::max(0.f, m_scrollX + d * speed);
    redraw();
}

void DrummerEditor::showDrummerMenu(const CZPointerButtonEvent &e) noexcept
{
    Track *track { nullptr };

    if (!session.project.findRegion(m_regionId, &track) || !track || !session.showMenu)
        return;

    const uint64_t trackId { track->id };
    const std::string current { session.project.drummerOf(*track).id };
    std::vector<MenuItem> items;

    for (const std::string &genre : DrummerGenres())
    {
        MenuItem group { genre };

        for (const DrummerInfo &d : Drummers())
            if (d.genre == genre)
            {
                const std::string id { d.id };
                MenuItem item { d.name + (d.brushes ? " (Brushes)" : ""), [this, trackId, id]{ session.project.setTrackDrummer(trackId, id); } };
                item.checked = id == current;
                group.submenu.push_back(std::move(item));
            }

        items.push_back(std::move(group));
    }

    const SkIRect wr { worldRect() };
    const Layout l { layoutFor(size()) };
    session.menuBelow = SkIRect::MakeXYWH(wr.x() + int(l.drummer.left()), wr.y() + int(l.drummer.top()), int(l.drummer.width()), int(l.drummer.height()));
    session.showMenu(items, &e);
}

void DrummerEditor::showPresetMenu(const CZPointerButtonEvent &e) noexcept
{
    Track *track { nullptr };
    const Region *r { session.project.findRegion(m_regionId, &track) };

    if (!r || !track || !session.showMenu)
        return;

    const DrummerInfo &d { session.project.drummerOf(*track) };
    const std::string drummerId { d.id }, current { r->drummerParams.preset };
    const uint64_t regionId { m_regionId };
    std::vector<MenuItem> items;

    // A preset keeps the region's own take, and what's locked
    const auto load = [this, regionId](DrummerParams params) {
        const Region *now { session.project.findRegion(regionId) };

        if (!now)
            return;

        params.seed = now->drummerParams.seed;

        if (now->drummerParams.fillsLocked)
        {
            params.fills = now->drummerParams.fills;
            params.fillsLocked = true;
        }

        if (now->drummerParams.swingLocked)
        {
            params.swing = now->drummerParams.swing;
            params.swing16 = now->drummerParams.swing16;
            params.swingLocked = true;
        }

        session.project.setDrummerParams(regionId, params);
    };

    for (const auto &[name, params] : d.presets)
    {
        MenuItem item { name, [load, params]{ load(params); } };
        item.checked = name == current;
        items.push_back(std::move(item));
    }

    const auto user { Presets::DrummerPresets(drummerId) };

    if (!user.empty())
        items.push_back({});

    for (const auto &preset : user)
    {
        const std::filesystem::path path { preset.path };
        MenuItem item { preset.name, [this, load, path]{
            DrummerParams params;
            std::string error;

            if (Presets::ReadDrummerPreset(path, params, error))
                load(params);
            else if (session.alert)
                session.alert("The preset couldn’t be loaded.", error);
        } };
        item.checked = preset.name == current;
        items.push_back(std::move(item));
    }

    items.push_back({});
    items.push_back({ "Save Preset…", [this, regionId, drummerId, current]{
        if (!session.askName)
            return;

        session.askName("Save Drummer Preset", current.empty() ? "My Preset" : current, [this, regionId, drummerId](const std::string &typed){
            std::string name { typed };

            while (!name.empty() && (std::isspace((unsigned char)name.front()) || name.front() == '#'))
                name.erase(name.begin());

            while (!name.empty() && std::isspace((unsigned char)name.back()))
                name.pop_back();

            const Region *now { session.project.findRegion(regionId) };

            if (name.empty() || !now)
                return;

            DrummerParams params { now->drummerParams };
            params.preset = name;
            std::string error;

            if (!Presets::SaveDrummerPreset(drummerId, name, params, error))
            {
                if (session.alert)
                    session.alert("The preset couldn’t be saved.", error);
                return;
            }

            session.project.setDrummerParams(regionId, params);
        });
    } });

    const SkIRect wr { worldRect() };
    const Layout l { layoutFor(size()) };
    session.menuBelow = SkIRect::MakeXYWH(wr.x() + int(l.preset.left()), wr.y() + int(l.preset.top()), int(l.preset.width()), int(l.preset.height()));
    session.showMenu(items, &e);
}

}
