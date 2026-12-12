#include <Model/Project.h>
#include <UI/Widgets/Controls.h>
#include <CZ/AK/AKApp.h>
#include <Audio/Engine.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/skia/core/SkPath.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkRRect.h>
#include <CZ/skia/effects/SkGradientShader.h>
#include <algorithm>
#include <cmath>

using namespace CZ;

namespace LV
{

using namespace Theme;

float MeterPosition(float db) noexcept
{
    // Logic's meter scale: even steps down to -24 dB, tighter below
    static constexpr float Db[] { 0.f, -24.f, -30.f, -50.f, -60.f };
    static constexpr float Pos[] { 1.f, 0.463f, 0.372f, 0.074f, 0.f };

    if (db >= 0.f)
        return 1.f;

    for (int i = 1; i < 5; i++)
        if (db >= Db[i])
            return Pos[i] + (Pos[i - 1] - Pos[i]) * (db - Db[i]) / (Db[i - 1] - Db[i]);

    return 0.f;
}

/* -------------------------------------------- Button ------------------------------------------- */

Button::Button(const std::string &label, AKNode *parent) noexcept : Canvas(parent), m_label(label)
{
    layout().setFlexShrink(0.f);
}

Button::Button(Icon icon, AKNode *parent) noexcept : Canvas(parent), m_icon(icon)
{
    layout().setFlexShrink(0.f);
}

void Button::setLabel(const std::string &label) noexcept
{
    if (m_label == label)
        return;

    m_label = label;
    redraw();
}

void Button::setOn(bool on) noexcept
{
    if (m_on == on)
        return;

    m_on = on;
    redraw();
}

void Button::setEnabled(bool enabled) noexcept
{
    if (m_enabled == enabled)
        return;

    m_enabled = enabled;
    redraw();
}

void Button::setColors(SkColor off, SkColor on) noexcept
{
    if (m_off == off && m_onColor == on)
        return;

    m_off = off;
    m_onColor = on;
    redraw();
}

void Button::setGlyphColors(SkColor off, SkColor on) noexcept
{
    if (m_glyphOff == off && m_glyphOn == on)
        return;

    m_glyphOff = off;
    m_glyphOn = on;
    redraw();
}

static void DrawIcon(SkCanvas &c, Button::Icon icon, float cx, float cy, SkColor color)
{
    SkPaint fill;
    fill.setAntiAlias(true);
    fill.setColor(color);
    SkPaint stroke { fill };
    stroke.setStyle(SkPaint::kStroke_Style);
    stroke.setStrokeWidth(1.6f);
    stroke.setStrokeCap(SkPaint::kRound_Cap);
    stroke.setStrokeJoin(SkPaint::kRound_Join);

    const auto triangle = [&](float x, float w, float h, bool right){
        SkPathBuilder p;
        if (right) { p.moveTo(x, cy - h); p.lineTo(x + w, cy); p.lineTo(x, cy + h); }
        else { p.moveTo(x + w, cy - h); p.lineTo(x, cy); p.lineTo(x + w, cy + h); }
        p.close();
        c.drawPath(p.detach(), fill);
    };

    switch (icon)
    {
    case Button::Icon::Play:
        triangle(cx - 5.f, 12.f, 7.f, true);
        break;
    case Button::Icon::Stop:
        c.drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(cx - 6.f, cy - 6.f, 12.f, 12.f), 1.5f, 1.5f), fill);
        break;
    case Button::Icon::Rewind:
        triangle(cx - 9.f, 9.f, 6.f, false);
        triangle(cx, 9.f, 6.f, false);
        break;
    case Button::Icon::Forward:
        triangle(cx - 9.f, 9.f, 6.f, true);
        triangle(cx, 9.f, 6.f, true);
        break;
    case Button::Icon::ToStart:
        c.drawRect(SkRect::MakeXYWH(cx - 7.f, cy - 6.f, 2.5f, 12.f), fill);
        triangle(cx - 3.5f, 10.f, 6.f, false);
        break;
    case Button::Icon::Cycle:
    {
        // Two arrows chasing each other around a rounded rectangle
        SkPathBuilder p;
        p.moveTo(cx - 7.f, cy + 0.5f); p.lineTo(cx - 7.f, cy - 1.5f);
        p.quadTo(cx - 7.f, cy - 4.5f, cx - 4.f, cy - 4.5f); p.lineTo(cx + 5.f, cy - 4.5f);
        p.moveTo(cx + 7.f, cy - 0.5f); p.lineTo(cx + 7.f, cy + 1.5f);
        p.quadTo(cx + 7.f, cy + 4.5f, cx + 4.f, cy + 4.5f); p.lineTo(cx - 5.f, cy + 4.5f);
        c.drawPath(p.detach(), stroke);
        SkPathBuilder a;
        a.moveTo(cx + 4.f, cy - 7.5f); a.lineTo(cx + 7.5f, cy - 4.5f); a.lineTo(cx + 4.f, cy - 1.5f); a.close();
        a.moveTo(cx - 4.f, cy + 7.5f); a.lineTo(cx - 7.5f, cy + 4.5f); a.lineTo(cx - 4.f, cy + 1.5f); a.close();
        c.drawPath(a.detach(), fill);
        break;
    }
    case Button::Icon::Mixer:
    {
        // Three faders at different heights
        static constexpr float Caps[] { -2.5f, 3.f, -0.5f };

        for (int i = 0; i < 3; i++)
        {
            const float x { cx + float(i - 1) * 6.f };
            c.drawLine(x, cy - 7.f, x, cy + 7.f, stroke);
            c.drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(x - 2.5f, cy + Caps[i] - 2.f, 5.f, 4.f), 1.f, 1.f), fill);
        }

        break;
    }
    case Button::Icon::Editors:
    {
        // Scissors, as Logic's Editors button: two blades crossing, two rings below
        c.drawLine(cx - 4.5f, cy - 7.f, cx + 2.2f, cy + 2.f, stroke);
        c.drawLine(cx + 4.5f, cy - 7.f, cx - 2.2f, cy + 2.f, stroke);
        SkPaint ring { stroke };
        ring.setStyle(SkPaint::kStroke_Style);
        c.drawCircle(cx - 3.6f, cy + 4.6f, 2.4f, ring);
        c.drawCircle(cx + 3.6f, cy + 4.6f, 2.4f, ring);
        break;
    }
    case Button::Icon::Record:
        c.drawCircle(cx, cy, 6.f, fill);
        break;
    case Button::Icon::Metronome:
    {
        // Logic's: a pyramid with its pendulum tilted
        SkPathBuilder body;
        body.moveTo(cx - 3.f, cy - 7.f); body.lineTo(cx + 3.f, cy - 7.f);
        body.lineTo(cx + 6.5f, cy + 7.f); body.lineTo(cx - 6.5f, cy + 7.f); body.close();
        SkPaint thin { stroke };
        thin.setStrokeWidth(1.4f);
        c.drawPath(body.detach(), thin);
        c.drawLine(cx - 4.f, cy + 3.5f, cx + 4.f, cy + 3.5f, thin);
        c.drawLine(cx, cy + 3.5f, cx + 5.5f, cy - 6.f, thin);
        break;
    }
    case Button::Icon::CountIn:
    {
        // 1234, the 1 brighter (Logic's count-in button)
        const SkFont font { Font(10.f, Theme::Weight::Semibold) };
        const float y { CenterBaseline(font, cy - 8.f, 16.f) };
        DrawText(c, "1", cx - 10.f, y, font, color);
        DrawText(c, "234", cx - 4.5f, y, font, Mix(0xFF000000, color, 0.4f));
        break;
    }
    case Button::Icon::Plus:
        c.drawLine(cx - 5.f, cy, cx + 5.f, cy, stroke);
        c.drawLine(cx, cy - 5.f, cx, cy + 5.f, stroke);
        break;
    case Button::Icon::Tracks:
        for (int i = -1; i <= 1; i++)
            c.drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(cx - 7.f + float(i + 1) * 2.f, cy + float(i) * 5.f - 1.5f, 10.f, 3.f), 1.f, 1.f), fill);
        break;
    case Button::Icon::Automation:
    {
        // Logic's Show/Hide Automation: a line rising through two points
        SkPaint thin { stroke };
        thin.setStrokeWidth(1.5f);
        const SkPoint a { cx - 4.f, cy + 3.5f }, b { cx + 4.f, cy - 3.5f };
        c.drawLine(cx - 10.f, a.y(), a.x() - 2.6f, a.y(), thin);
        c.drawLine(a.x() + 2.f, a.y() - 1.75f, b.x() - 2.f, b.y() + 1.75f, thin);
        c.drawLine(b.x() + 2.6f, b.y(), cx + 10.f, b.y(), thin);
        c.drawCircle(a.x(), a.y(), 2.6f, thin);
        c.drawCircle(b.x(), b.y(), 2.6f, thin);
        break;
    }
    case Button::Icon::Magnet:
    {
        SkPathBuilder p;
        p.moveTo(cx - 5.f, cy - 6.f); p.lineTo(cx - 5.f, cy + 1.f);
        p.arcTo(SkRect::MakeXYWH(cx - 5.f, cy - 4.f, 10.f, 10.f), 180.f, -180.f, false);
        p.lineTo(cx + 5.f, cy - 6.f);
        SkPaint thick { stroke };
        thick.setStrokeWidth(3.2f);
        thick.setStrokeCap(SkPaint::kButt_Cap);
        c.drawPath(p.detach(), thick);
        break;
    }
    case Button::Icon::Library:
    {
        // A window with a browser column on its left (Logic's Library)
        const SkRect box { SkRect::MakeXYWH(cx - 8.f, cy - 6.5f, 16.f, 13.f) };
        SkPaint thin { stroke };
        thin.setStrokeWidth(1.4f);
        c.drawRRect(SkRRect::MakeRectXY(box, 2.5f, 2.5f), thin);
        c.drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(box.left() + 2.f, box.top() + 2.f, 5.f, box.height() - 4.f), 1.f, 1.f), fill);
        break;
    }
    case Button::Icon::Inspector:
    {
        // A window with a panel on its left, and controls on it
        const SkRect box { SkRect::MakeXYWH(cx - 8.f, cy - 6.5f, 16.f, 13.f) };
        SkPaint thin { stroke };
        thin.setStrokeWidth(1.4f);
        c.drawRRect(SkRRect::MakeRectXY(box, 2.5f, 2.5f), thin);
        c.drawLine(box.left() + 6.f, box.top() + 1.f, box.left() + 6.f, box.bottom() - 1.f, thin);
        c.drawCircle(box.left() + 3.f, box.top() + 4.f, 1.2f, fill);
        c.drawCircle(box.left() + 3.f, box.top() + 8.5f, 1.2f, fill);
        break;
    }
    case Button::Icon::QuickHelp:
    {
        SkPaint thin { stroke };
        thin.setStrokeWidth(1.4f);
        c.drawCircle(cx, cy, 7.f, thin);
        const SkFont font { Theme::Font(11.f, Theme::Weight::Semibold) };
        Theme::DrawText(c, "?", cx, Theme::CenterBaseline(font, cy - 7.f, 14.f), font, fill.getColor(), Theme::Align::Center);
        break;
    }
    case Button::Icon::Toolbar:
    {
        // A window with a strip of buttons under its top
        const SkRect box { SkRect::MakeXYWH(cx - 8.f, cy - 6.5f, 16.f, 13.f) };
        SkPaint thin { stroke };
        thin.setStrokeWidth(1.4f);
        c.drawRRect(SkRRect::MakeRectXY(box, 2.5f, 2.5f), thin);
        c.drawRect(SkRect::MakeXYWH(box.left() + 1.f, box.top() + 3.f, box.width() - 2.f, 2.5f), fill);
        break;
    }
    case Button::Icon::Catch:
    {
        // Logic's Catch: the playhead (a line with its head) and an arrow pulling the view along
        SkPaint thin { stroke };
        thin.setStrokeWidth(1.5f);
        c.drawLine(cx - 3.f, cy - 6.f, cx - 3.f, cy + 7.f, thin);
        SkPathBuilder head;
        head.moveTo(cx - 7.f, cy - 7.5f); head.lineTo(cx + 1.f, cy - 7.5f); head.lineTo(cx - 3.f, cy - 3.f); head.close();
        c.drawPath(head.detach(), fill);
        c.drawLine(cx + 0.5f, cy + 2.f, cx + 7.f, cy + 2.f, thin);
        c.drawLine(cx + 4.5f, cy - 0.5f, cx + 7.f, cy + 2.f, thin);
        c.drawLine(cx + 4.5f, cy + 4.5f, cx + 7.f, cy + 2.f, thin);
        break;
    }
    case Button::Icon::Link:
    {
        // A chain: two rounded links crossing
        SkPaint thin { stroke };
        thin.setStrokeWidth(1.5f);
        c.save();
        c.rotate(-45.f, cx, cy);
        c.drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(cx - 8.f, cy - 2.75f, 9.5f, 5.5f), 2.75f, 2.75f), thin);
        c.drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(cx - 1.5f, cy - 2.75f, 9.5f, 5.5f), 2.75f, 2.75f), thin);
        c.restore();
        break;
    }
    case Button::Icon::NotePad:
    {
        // A page with lines, its corner folded
        SkPaint thin { stroke };
        thin.setStrokeWidth(1.4f);
        SkPathBuilder page;
        page.moveTo(cx - 6.f, cy - 7.5f); page.lineTo(cx + 2.5f, cy - 7.5f); page.lineTo(cx + 6.f, cy - 4.f);
        page.lineTo(cx + 6.f, cy + 7.5f); page.lineTo(cx - 6.f, cy + 7.5f); page.close();
        c.drawPath(page.detach(), thin);

        for (int i = 0; i < 3; i++)
            c.drawLine(cx - 3.5f, cy - 2.f + float(i) * 3.f, cx + 3.5f, cy - 2.f + float(i) * 3.f, thin);

        break;
    }
    case Button::Icon::None:
        break;
    }
}

void Button::draw(SkCanvas &c, const SkSize &s)
{
    SkColor bg { m_on ? m_onColor : m_off };

    // Transparent buttons (the control bar's) show a plate only when hovered
    if (m_enabled && !m_on && SkColorGetA(bg) == 0)
        bg = m_pressed ? PlateActive : m_hover ? PlateHover : bg;
    else if (m_enabled && m_pressed)
        bg = Mix(0xFF000000, bg, 0.18f);
    else if (m_enabled && m_hover)
        bg = Mix(0xFFFFFFFF, bg, 0.10f);

    // A raised plate in its color (the shadow takes the bottom point)
    if (SkColorGetA(bg) != 0)
        DrawPlate(c, SkRect::MakeWH(s.width(), s.height() - 1.f), bg, m_radius, m_joinLeft, m_joinRight);

    const SkColor glyph { !m_enabled ? GlyphDisabled : m_on ? m_glyphOn : m_glyphOff };

    if (m_icon != Icon::None)
        DrawIcon(c, m_icon, s.width() * 0.5f, s.height() * 0.5f, glyph);
    else
    {
        const SkFont font { Font(m_fontSize, m_weight) };
        DrawText(c, m_label, s.width() * 0.5f, CenterBaseline(font, 0.f, s.height()), font, glyph, Align::Center);
    }
}

void Button::pointerEnterEvent(const CZPointerEnterEvent &e)
{
    Canvas::pointerEnterEvent(e);
    m_hover = true;
    redraw();
}

void Button::pointerLeaveEvent(const CZPointerLeaveEvent &e)
{
    Canvas::pointerLeaveEvent(e);
    m_hover = m_pressed = false;
    redraw();
}

void Button::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT || !m_enabled)
        return;

    const bool wasPressed { m_pressed };
    m_pressed = e.pressed;
    redraw();

    if (!e.pressed && wasPressed)
        onClick.notify();
}

/* --------------------------------------------- Knob -------------------------------------------- */

Knob::Knob(float diameter, AKNode *parent) noexcept : Canvas(parent)
{
    layout().setWidth(diameter);
    layout().setHeight(diameter);
    layout().setFlexShrink(0.f);
}

void Knob::setValue(float value) noexcept
{
    value = std::clamp(value, -1.f, 1.f);

    if (m_value == value)
        return;

    m_value = value;
    redraw();
}

void Knob::draw(SkCanvas &c, const SkSize &s)
{
    const float d { std::min(s.width(), s.height()) };
    const float ring { std::max(2.5f, d * 0.105f) };
    const float cx { s.width() * 0.5f }, cy { s.height() * 0.5f };
    const SkRect arc { SkRect::MakeLTRB(cx - d * 0.5f + ring * 0.5f, cy - d * 0.5f + ring * 0.5f, cx + d * 0.5f - ring * 0.5f, cy + d * 0.5f - ring * 0.5f) };

    SkPaint p;
    p.setAntiAlias(true);
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeWidth(ring);
    p.setColor(PanRing);
    c.drawArc(arc, 135.f, 270.f, false, p);

    // From the top to the value. Centered: a small tick, so it's seen at a glance
    p.setColor(PanArc);

    if (std::abs(m_value) < 0.005f)
        c.drawArc(arc, 268.f, 4.f, false, p);
    else
        c.drawArc(arc, 270.f, m_value * 135.f, false, p);

    SkPaint cap;
    cap.setAntiAlias(true);
    const float capR { d * 0.5f - ring - 1.f };
    const SkPoint pts[2] { { cx, cy - capR }, { cx, cy + capR } };
    const SkColor colors[2] { Mix(0xFFFFFFFF, PanCap, 0.12f), Mix(0xFF000000, PanCap, 0.08f) };
    cap.setShader(SkGradientShader::MakeLinear(pts, colors, nullptr, 2, SkTileMode::kClamp));
    c.drawCircle(cx, cy, capR, cap);

    // The pointer line, turning with the value
    const float a { (270.f + m_value * 135.f) * float(M_PI) / 180.f };
    SkPaint tick;
    tick.setAntiAlias(true);
    tick.setColor(0xFF2A2A2A);
    tick.setStrokeWidth(std::max(1.2f, d * 0.045f));
    tick.setStrokeCap(SkPaint::kRound_Cap);
    c.drawLine(cx + std::cos(a) * capR * 0.45f, cy + std::sin(a) * capR * 0.45f, cx + std::cos(a) * capR * 0.86f, cy + std::sin(a) * capR * 0.86f, tick);
}

void Knob::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    if (e.pressed)
    {
        if (doubleClick() || Alt())
        {
            setValue(0.f);
            onChanged.notify(0.f);
            return;
        }

        m_dragging = true;
        m_dragValue = m_value;
        m_dragY = pointerPos().y();
        grabPointer(true);
        onTouch.notify(true);
    }
    else if (m_dragging)
    {
        m_dragging = false;
        grabPointer(false);
        onTouch.notify(false);
    }
}

void Knob::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    Canvas::pointerMoveEvent(e);

    if (!m_dragging)
        return;

    // The whole range in 150 points (750 with Shift)
    const float y { pointerPos().y() };
    m_dragValue = std::clamp(m_dragValue + (m_dragY - y) / (Shift() ? 375.f : 75.f), -1.f, 1.f);
    m_dragY = y;

    // Sticks to the center
    const float value { std::abs(m_dragValue) < 0.04f ? 0.f : m_dragValue };

    if (value == m_value)
        return;

    setValue(value);
    onChanged.notify(m_value);
}

/* -------------------------------------------- Fader -------------------------------------------- */

Fader::Fader(AKNode *parent) noexcept : Canvas(parent)
{
    layout().setWidth(Width);
    layout().setFlexShrink(0.f);
}

void Fader::setValue(float pos) noexcept
{
    pos = std::clamp(pos, 0.f, 1.f);

    if (m_value == pos)
        return;

    m_value = pos;
    redraw();
}

float Fader::YForValue(float pos, float height) noexcept
{
    const float top { CapHeight * 0.5f }, bottom { height - CapHeight * 0.5f };
    return bottom - pos * (bottom - top);
}

void Fader::draw(SkCanvas &c, const SkSize &s)
{
    const float cx { s.width() - CapWidth * 0.5f - 1.f };

    // Tick marks at the usual gains, a longer and brighter one at 0 dB
    static constexpr float Marks[] { 6.f, 3.f, 0.f, -3.f, -6.f, -10.f, -15.f, -20.f, -30.f, -40.f, -60.f };

    for (const float db : Marks)
    {
        const float y { std::round(YForValue(DbToFader(db), s.height())) };
        const bool unity { db == 0.f };
        FillRect(c, SkRect::MakeXYWH(unity ? 0.f : 3.f, y, unity ? 8.f : 5.f, 1.f), unity ? Text : FaderTick);
    }

    FillRect(c, SkRect::MakeXYWH(0.f, std::round(YForValue(0.f, s.height())), 8.f, 1.f), FaderTick);

    // Groove
    FillRRect(c, SkRect::MakeXYWH(cx - 1.5f, CapHeight * 0.5f - 4.f, 3.f, s.height() - CapHeight + 8.f), 1.5f, Well);

    // Cap: brushed silver, a dark line across its middle, a soft shadow below
    const float y { YForValue(m_value, s.height()) };
    const SkRect cap { SkRect::MakeXYWH(cx - CapWidth * 0.5f, y - CapHeight * 0.5f, CapWidth, CapHeight) };
    FillRRect(c, cap.makeOffset(0.f, 2.f).makeOutset(0.5f, 0.5f), 3.f, 0x50000000);

    SkPaint p;
    p.setAntiAlias(true);
    const SkPoint pts[2] { { 0.f, cap.top() }, { 0.f, cap.bottom() } };
    const SkColor colors[] { 0xFFCBCFD1, 0xFFA5A7A7, 0xFF7B7C7C, 0xFFA0A1A1, 0xFFA5A7A7, 0xFFCED2D3, 0xFF8D8E8E };
    const SkScalar stops[] { 0.f, 0.12f, 0.30f, 0.48f, 0.54f, 0.90f, 1.f };
    p.setShader(SkGradientShader::MakeLinear(pts, colors, stops, 7, SkTileMode::kClamp));
    c.drawRRect(SkRRect::MakeRectXY(cap, 2.f, 2.f), p);

    // Grip lines and the center line
    for (int i = -3; i <= 3; i++)
        if (i != 0)
            FillRect(c, SkRect::MakeXYWH(cap.left() + 1.f, y + float(i) * 4.f, CapWidth - 2.f, 0.5f), 0x30000000);

    FillRect(c, SkRect::MakeXYWH(cap.left(), y - 1.f, CapWidth, 2.f), 0xFF414141);
}

void Fader::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    if (e.pressed)
    {
        if (doubleClick() || Alt())
        {
            onReset.notify();
            return;
        }

        m_dragging = true;
        m_dragValue = m_value;
        m_dragY = pointerPos().y();
        grabPointer(true);
        onTouch.notify(true);
    }
    else if (m_dragging)
    {
        m_dragging = false;
        grabPointer(false);
        onTouch.notify(false);
    }
}

void Fader::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    Canvas::pointerMoveEvent(e);

    if (!m_dragging)
        return;

    const float travel { std::max(1.f, size().height() - CapHeight) };
    const float y { pointerPos().y() };
    m_dragValue = std::clamp(m_dragValue + (m_dragY - y) / travel * (Shift() ? 0.2f : 1.f), 0.f, 1.f);
    m_dragY = y;

    if (m_dragValue == m_value)
        return;

    setValue(m_dragValue);
    onChanged.notify(m_value);
}

/* -------------------------------------------- Meter -------------------------------------------- */

Meter::Meter(AKNode *parent) noexcept : Canvas(parent)
{
    layout().setWidth(ScaleWidth + BarsWidth);
    layout().setFlexShrink(0.f);
    const SkRegion empty;
    setInputRegion(&empty);
}

Meter::Bars::Bars(Meter &meter) noexcept : Canvas(&meter), m_meter(meter)
{
    layout().setPositionType(YGPositionTypeAbsolute);
    layout().setPosition(YGEdgeRight, 0.f);
    layout().setPosition(YGEdgeTop, 0.f);
    layout().setWidth(BarsWidth);
    layout().setHeightPercent(100.f);
    const SkRegion empty;
    setInputRegion(&empty);
}

void Meter::setLevels(float left, float right, float holdLeft, float holdRight) noexcept
{
    // Only when something visible changes: most meters sit still most of the time
    const auto same = [](float a, float b){ return std::abs(MeterPosition(a) - MeterPosition(b)) < 0.002f; };

    if (same(m_db[0], left) && same(m_db[1], right) && same(m_hold[0], holdLeft) && same(m_hold[1], holdRight))
        return;

    m_db[0] = left;
    m_db[1] = right;
    m_hold[0] = holdLeft;
    m_hold[1] = holdRight;
    m_bars.redraw();
}

void Meter::draw(SkCanvas &c, const SkSize &s)
{
    // The same travel as the fader beside it
    const float top { Fader::CapHeight * 0.5f - 4.f }, bottom { s.height() - Fader::CapHeight * 0.5f + 4.f };
    const float h { bottom - top };
    const float x { s.width() - BarsWidth };

    static constexpr int Labels[] { 0, 3, 6, 9, 12, 15, 18, 21, 24, 30, 35, 40, 45, 50, 60 };
    const SkFont font { Font(7.5f) };
    float lastY { -100.f };

    for (const int db : Labels)
    {
        const float y { bottom - MeterPosition(float(-db)) * h };

        // Short meters: only the labels that fit
        if (y - lastY < 9.f)
            continue;

        lastY = y;
        DrawText(c, std::to_string(db), x - 6.f, std::min(y + 5.f, bottom), font, ScaleText, Align::Right);
        FillRect(c, SkRect::MakeXYWH(x - 4.f, std::min(std::round(y), bottom - 1.f), 3.f, 1.f), 0xFF7A7A7A);
    }
}

void Meter::Bars::draw(SkCanvas &c, const SkSize &s)
{
    const float top { Fader::CapHeight * 0.5f - 4.f }, bottom { s.height() - Fader::CapHeight * 0.5f + 4.f };
    const float h { bottom - top };
    const float x { 0.f };
    const float *db { m_meter.m_db }, *hold { m_meter.m_hold };
    const float barW { (BarsWidth - 1.f) * 0.5f };

    for (int ch = 0; ch < 2; ch++)
    {
        const float bx { x + float(ch) * (barW + 1.f) };
        FillRect(c, SkRect::MakeXYWH(bx, top, barW, h), Well);
        const float level { MeterPosition(db[ch]) };

        if (level > 0.f)
        {
            // Green, turning yellow over the last 12 dB
            SkPaint p;
            const SkPoint pts[2] { { 0.f, bottom }, { 0.f, top } };
            const SkColor colors[] { MeterGreen, MeterGreen, MeterYellow };
            const SkScalar stops[] { 0.f, MeterPosition(-12.f), 1.f };
            p.setShader(SkGradientShader::MakeLinear(pts, colors, stops, 3, SkTileMode::kClamp));
            c.drawRect(SkRect::MakeLTRB(bx, bottom - level * h, bx + barW, bottom), p);
        }

        // The held peak: red once it reached full scale
        if (hold[ch] > -59.f)
        {
            const float y { std::max(top, bottom - MeterPosition(hold[ch]) * h) };
            FillRect(c, SkRect::MakeXYWH(bx, y, barW, 1.5f), hold[ch] >= 0.f ? ClipRed : hold[ch] > -12.f ? MeterYellow : MeterGreen);
        }
    }
}

/* ----------------------------------------- VolumeSlider ---------------------------------------- */

VolumeSlider::VolumeSlider(AKNode *parent) noexcept : Canvas(parent)
{
    layout().setHeight(18.f);
    layout().setMinWidth(40.f);
}

void VolumeSlider::setValue(float pos) noexcept
{
    pos = std::clamp(pos, 0.f, 1.f);

    if (m_value == pos)
        return;

    m_value = pos;
    redraw();
}

void VolumeSlider::setLevels(float left, float right) noexcept
{
    const auto same = [](float a, float b){ return std::abs(MeterPosition(a) - MeterPosition(b)) < 0.004f; };

    if (same(m_db[0], left) && same(m_db[1], right))
        return;

    m_db[0] = left;
    m_db[1] = right;
    redraw();
}

void VolumeSlider::draw(SkCanvas &c, const SkSize &s)
{
    const float h { s.height() }, knob { h - 3.f };
    FillRRect(c, SkRect::MakeWH(s.width(), h), h * 0.5f, SliderPill);

    // The level inside: two thin bars
    const float inset { h * 0.5f }, range { s.width() - inset * 2.f };

    for (int ch = 0; ch < 2; ch++)
    {
        const float level { MeterPosition(m_db[ch]) };

        if (level <= 0.f)
            continue;

        SkPaint p;
        const SkPoint pts[2] { { inset, 0.f }, { inset + range, 0.f } };
        const SkColor colors[] { MeterGreen, MeterGreen, MeterYellow };
        const SkScalar stops[] { 0.f, 0.7f, 1.f };
        p.setShader(SkGradientShader::MakeLinear(pts, colors, stops, 3, SkTileMode::kClamp));
        c.drawRect(SkRect::MakeXYWH(inset, h * 0.5f - 3.f + float(ch) * 3.5f, range * level, 2.5f), p);
    }

    const float cx { inset + m_value * range };
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(0x40000000);
    c.drawCircle(cx, h * 0.5f + 0.5f, knob * 0.5f + 0.5f, p);
    p.setColor(SliderKnob);
    p.setAlphaf(0.94f);
    c.drawCircle(cx, h * 0.5f, knob * 0.5f, p);
}

void VolumeSlider::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    if (e.pressed)
    {
        if (doubleClick() || Alt())
        {
            onReset.notify();
            return;
        }

        m_dragging = true;
        m_dragValue = m_value;
        m_dragX = pointerPos().x();
        grabPointer(true);
        onTouch.notify(true);
    }
    else if (m_dragging)
    {
        m_dragging = false;
        grabPointer(false);
        onTouch.notify(false);
    }
}

void VolumeSlider::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    Canvas::pointerMoveEvent(e);

    if (!m_dragging)
        return;

    const float range { std::max(1.f, size().width() - size().height()) };
    const float x { pointerPos().x() };
    m_dragValue = std::clamp(m_dragValue + (x - m_dragX) / range * (Shift() ? 0.2f : 1.f), 0.f, 1.f);
    m_dragX = x;

    if (m_dragValue == m_value)
        return;

    setValue(m_dragValue);
    onChanged.notify(m_value);
}

/* ------------------------------------------ TrackIcon ------------------------------------------ */

TrackIcon::TrackIcon(AKNode *parent) noexcept : Canvas(parent)
{
    layout().setFlexShrink(0.f);
    const SkRegion empty;
    setInputRegion(&empty);
}

void TrackIcon::setColor(SkColor color) noexcept
{
    if (m_color == color)
        return;

    m_color = color;
    redraw();
}

void TrackIcon::setKind(Kind kind) noexcept
{
    if (m_kind == kind)
        return;

    m_kind = kind;
    redraw();
}

TrackIcon::Kind TrackIcon::KindOf(const Track &t) noexcept
{
    if (t.folder())
        return Kind::Stack; // A summing stack's main track too (an aux: its views know it)

    if (!t.instrumentTrack())
        return Kind::Audio;

    return t.instrument.type == Instrument::Type::Drums ? Kind::Drums : Kind::Keyboard;
}

void TrackIcon::draw(SkCanvas &c, const SkSize &s)
{
    // A dark tile with a picture in the track's color
    FillRRect(c, SkRect::MakeWH(s.width(), s.height()), std::min(5.f, s.height() * 0.2f), 0xFF2B3440);
    const SkColor light { Mix(0xFFFFFFFF, m_color, 0.25f) };
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(light);

    if (m_kind == Kind::Keyboard)
    {
        // Two octaves' worth of keys: white ones in the light color, black ones dark over them
        const SkRect keys { SkRect::MakeLTRB(s.width() * 0.14f, s.height() * 0.24f, s.width() * 0.86f, s.height() * 0.76f) };
        constexpr int White { 9 };
        const float w { keys.width() / float(White) };

        for (int i = 0; i < White; i++)
            c.drawRect(SkRect::MakeXYWH(keys.left() + float(i) * w + 0.5f, keys.top(), w - 1.f, keys.height()), p);

        static constexpr bool BlackAfter[] { true, true, false, true, true, true, false, true };
        SkPaint dark;
        dark.setAntiAlias(true);
        dark.setColor(0xFF2B3440);

        for (int i = 0; i < White - 1; i++)
            if (BlackAfter[i % 7])
                c.drawRect(SkRect::MakeXYWH(keys.left() + float(i + 1) * w - w * 0.32f, keys.top(), w * 0.64f, keys.height() * 0.58f), dark);

        return;
    }

    if (m_kind == Kind::Stack)
    {
        // Three layers, one over the other
        const float w { std::min(s.width() * 0.56f, s.height() * 1.1f) }, h { w * 0.22f }, cx { s.width() * 0.5f };
        SkPaint edge;
        edge.setAntiAlias(true);
        edge.setColor(0xFF2B3440);
        edge.setStyle(SkPaint::kStroke_Style);
        edge.setStrokeWidth(1.2f);

        for (int i = 2; i >= 0; i--)
        {
            const float top { s.height() * 0.24f + float(i) * h * 0.9f };
            const SkRect layer { SkRect::MakeLTRB(cx - w * 0.5f, top, cx + w * 0.5f, top + h * 1.4f) };
            p.setColor(Mix(0xFFFFFFFF, m_color, 0.25f + 0.2f * float(i)));
            c.drawRRect(SkRRect::MakeRectXY(layer, 2.f, 2.f), p);
            c.drawRRect(SkRRect::MakeRectXY(layer, 2.f, 2.f), edge);
        }

        return;
    }

    if (m_kind == Kind::Drums)
    {
        // A snare drum seen from the side: the top head, the shell, two sticks
        const float cx { s.width() * 0.5f }, rw { std::min(s.width() * 0.3f, s.height() * 0.62f) }, rh { rw * 0.32f };
        const float top { s.height() * 0.42f }, bottom { s.height() * 0.78f };
        c.drawRect(SkRect::MakeLTRB(cx - rw, top, cx + rw, bottom), p);
        c.drawOval(SkRect::MakeLTRB(cx - rw, bottom - rh, cx + rw, bottom + rh), p);
        SkPaint head { p };
        head.setColor(Mix(0xFFFFFFFF, m_color, 0.6f));
        c.drawOval(SkRect::MakeLTRB(cx - rw, top - rh, cx + rw, top + rh), head);
        SkPaint stick { p };
        stick.setStyle(SkPaint::kStroke_Style);
        stick.setStrokeWidth(std::max(1.2f, s.height() * 0.05f));
        stick.setStrokeCap(SkPaint::kRound_Cap);
        c.drawLine(cx - rw * 0.9f, s.height() * 0.12f, cx - rw * 0.1f, top - rh * 0.2f, stick);
        c.drawLine(cx + rw * 0.9f, s.height() * 0.12f, cx + rw * 0.1f, top - rh * 0.2f, stick);
        return;
    }

    static constexpr float Bars[] { 0.18f, 0.34f, 0.26f, 0.62f, 0.44f, 0.86f, 0.52f, 0.70f, 0.30f, 0.40f, 0.20f, 0.12f };
    constexpr int Count { int(std::size(Bars)) };
    const float pitch { (s.width() - 10.f) / float(Count) };
    p.setStrokeWidth(std::max(1.2f, pitch * 0.5f));
    p.setStrokeCap(SkPaint::kRound_Cap);

    for (int i = 0; i < Count; i++)
    {
        const float x { 5.f + pitch * (float(i) + 0.5f) }, half { Bars[i] * (s.height() - 10.f) * 0.5f };
        c.drawLine(x, s.height() * 0.5f - half, x, s.height() * 0.5f + half, p);
    }
}

/* ------------------------------------------- EdgeGrip ------------------------------------------ */

EdgeGrip::EdgeGrip(Axis axis, AKNode *parent) noexcept : Canvas(parent), m_axis(axis)
{
    layout().setPositionType(YGPositionTypeAbsolute);
    setCursor(axis == Horizontal ? CZCursorShape::ResizeColumn : CZCursorShape::ResizeRow);
}

float EdgeGrip::axisPos() const noexcept
{
    const SkPoint p { AKApp::Get()->pointer().pos() };
    return m_axis == Horizontal ? p.x() : p.y();
}

void EdgeGrip::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    if (e.pressed && doubleClick())
    {
        m_dragging = false;

        if (onReset)
            onReset();
        return;
    }

    m_dragging = e.pressed;
    grabPointer(e.pressed);

    if (e.pressed)
    {
        m_start = axisPos();

        if (onBegin)
            onBegin();
    }
}

void EdgeGrip::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    Canvas::pointerMoveEvent(e);

    if (m_dragging && onDrag)
        onDrag(axisPos() - m_start);
}


/* ---------------------------------------- ReorderOverlay --------------------------------------- */

ReorderOverlay::ReorderOverlay(AKNode *parent) noexcept : Canvas(parent)
{
    static const SkRegion NoInput;
    layout().setPositionType(YGPositionTypeAbsolute);
    layout().setPosition(YGEdgeLeft, 0.f);
    layout().setPosition(YGEdgeTop, 0.f);
    layout().setWidthPercent(100.f);
    layout().setHeightPercent(100.f);
    setInputRegion(&NoInput);
    setVisible(false);
}

void ReorderOverlay::show(const Look &look) noexcept
{
    m_look = look;
    setVisible(true);
    redraw();
}

void ReorderOverlay::hide() noexcept
{
    setVisible(false);
}

void ReorderOverlay::draw(SkCanvas &c, const SkSize &)
{
    using namespace Theme;
    const Look &l { m_look };

    if (!l.left.isEmpty())
        FillRect(c, l.left, 0x66000000);

    for (const SkRect &r : l.alsoLeft)
        FillRect(c, r, 0x66000000);

    if (!l.ghost.isEmpty())
    {
        // Several: copies behind it, a little lower and to the right
        for (int k = std::min(l.count, 3) - 1; k >= 1; k--)
        {
            const SkRect back { l.ghost.makeOffset(float(k) * 4.f, float(k) * 4.f) };
            FillRRect(c, back, 4.f, 0xD03C3C3C);
        }

        // A translucent copy, lifted (a shadow under it)
        FillRRect(c, l.ghost.makeOffset(0.f, 3.f), 4.f, 0x40000000);
        FillRRect(c, l.ghost, 4.f, 0xF0484848);

        SkPaint edge;
        edge.setAntiAlias(true);
        edge.setStyle(SkPaint::kStroke_Style);
        edge.setStrokeWidth(1.f);
        edge.setColor(0x60FFFFFF);
        c.drawRRect(SkRRect::MakeRectXY(l.ghost.makeInset(0.5f, 0.5f), 4.f, 4.f), edge);

        const SkFont font { Font(12.f, Weight::Medium) }, small { Font(11.f) };

        if (l.vertical)
        {
            FillRect(c, SkRect::MakeXYWH(l.ghost.left() + 1.f, l.ghost.top() + 1.f, l.ghost.width() - 2.f, 4.f), l.color);
            const SkRect label { SkRect::MakeLTRB(l.ghost.left() + 4.f, l.ghost.bottom() - 26.f, l.ghost.right() - 4.f, l.ghost.bottom() - 4.f) };
            FillRRect(c, label, 3.f, l.color);
            DrawText(c, Elide(l.name, small, label.width() - 6.f), label.centerX(), CenterBaseline(small, label.top(), label.height()), small, 0xFF101010, Align::Center);
        }
        else
        {
            FillRect(c, SkRect::MakeXYWH(l.ghost.left() + 1.f, l.ghost.top() + 1.f, 4.f, l.ghost.height() - 2.f), l.color);
            const float y { CenterBaseline(font, l.ghost.top(), std::min(l.ghost.height(), 34.f)) };
            DrawText(c, l.number, l.ghost.left() + 16.f, y, small, TextSecondary, Align::Center);

            // Several: how many, in a badge at its right
            float right { l.ghost.width() - 44.f };

            if (l.count > 1)
            {
                const std::string badge { std::to_string(l.count) + " tracks" };
                const float w { TextWidth(badge, small) + 12.f };
                const SkRect b { SkRect::MakeXYWH(l.ghost.right() - w - 8.f, y - 12.f, w, 16.f) };
                FillRRect(c, b, 8.f, 0xFF2F6FD6);
                DrawText(c, badge, b.centerX(), CenterBaseline(small, b.top(), b.height()), small, 0xFFFFFFFF, Align::Center);
                right -= w + 8.f;
            }

            DrawText(c, Elide(l.name, font, right), l.ghost.left() + 34.f, y, font, Text);
        }
    }

    if (!l.line.isEmpty())
    {
        // Logic's: a white line, a dot at its start
        FillRect(c, l.line, 0xFFF2F2F2);
        SkPaint dot;
        dot.setAntiAlias(true);
        dot.setColor(0xFFF2F2F2);

        if (l.vertical)
            c.drawCircle(l.line.centerX(), l.line.top() + 3.f, 3.5f, dot);
        else
            c.drawCircle(l.line.left() + 3.f, l.line.centerY(), 3.5f, dot);
    }
}

}
