#include <CZ/Marco/Roles/MHelpTag.h>
#include <UI/PianoRoll.h>
#include <UI/QuickHelp.h>
#include <CZ/AK/AKApp.h>
#include <CZ/AK/AKTheme.h>
#include <CZ/Core/Events/CZLayoutEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <CZ/skia/core/SkRRect.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>

using namespace CZ;

namespace LV
{

using namespace Theme;

static const SkRegion NoInput;

/* The Piano Roll's colors (measured from Logic's, dark appearance) */
static constexpr SkColor RowWhite      { 0xFF2A2A2A };
static constexpr SkColor RowBlack      { 0xFF1D1D1D };
static constexpr SkColor RowOctaveLine { 0xFF141414 };
static constexpr SkColor RowLine       { 0xFF1A1A1A };
static constexpr SkColor LineBar       { 0xFF4A4A4A };
static constexpr SkColor LineBeat      { 0xFF343434 };
static constexpr SkColor LineDiv       { 0xFF2C2C2C };
static constexpr SkColor OutsideShade  { 0x58000000 }; // Over what's outside the regions shown
static constexpr SkColor KeyWhite      { 0xFFE6E6E6 };
static constexpr SkColor KeyWhiteLine  { 0xFF9C9C9C };
static constexpr SkColor KeyBlack      { 0xFF1B1B1B };
static constexpr SkColor KeyLabel      { 0xFF707070 };
static constexpr SkColor KeyPlaying    { 0xFF3C8CE7 };
static constexpr SkColor InspectorBg   { 0xFF2E2E2E };
static constexpr SkColor SliderTrack   { 0xFF1C1C1C };
static constexpr SkColor SliderBlue    { 0xFF2F7BEA };
static constexpr SkColor SliderKnobTop { 0xFFE9E9E9 };

SkColor VelocityColor(int velocity) noexcept
{
    struct Stop { int at; SkColor color; };
    static constexpr Stop Stops[] {
        {   1, 0xFF6B47C9 }, // Violet
        {  32, 0xFF3D6FD0 }, // Blue
        {  50, 0xFF33A4B8 }, // Cyan
        {  64, 0xFF3BB487 }, // Teal green
        {  80, 0xFF6DB23C }, // Green
        {  96, 0xFFB4AA3A }, // Yellow
        { 112, 0xFFC4683F }, // Orange
        { 127, 0xFFE93A2F }, // Red
    };

    velocity = std::clamp(velocity, 1, 127);

    for (size_t i = 1; i < std::size(Stops); i++)
        if (velocity <= Stops[i].at)
        {
            const float t { float(velocity - Stops[i - 1].at) / float(Stops[i].at - Stops[i - 1].at) };
            return Mix(Stops[i].color, Stops[i - 1].color, t);
        }

    return Stops[std::size(Stops) - 1].color;
}

static std::string QuantizeName(int64_t ticks)
{
    struct Value { int64_t ticks; const char *name; };
    static const Value Values[] {
        { 0, "Off" }, { Ppq * 4, "1/1 Note" }, { Ppq * 2, "1/2 Note" }, { Ppq, "1/4 Note" }, { Ppq / 2, "1/8 Note" },
        { Ppq / 4, "1/16 Note" }, { Ppq / 8, "1/32 Note" }, { Ppq * 2 / 3, "1/4 Triplet" }, { Ppq / 3, "1/8 Triplet" },
        { Ppq / 6, "1/16 Triplet" } };

    for (const Value &v : Values)
        if (v.ticks == ticks)
            return v.name;

    return std::to_string(ticks) + " Ticks";
}

/// A slider of the inspector: a dark groove, blue up to the value, a light round knob.
static void DrawSlider(SkCanvas &c, const SkRect &rect, float value, bool enabled)
{
    const float cy { rect.centerY() }, r { 7.f };
    const float left { rect.left() + r }, right { rect.right() - r };
    const float x { left + (right - left) * std::clamp(value, 0.f, 1.f) };
    FillRRect(c, SkRect::MakeLTRB(rect.left(), cy - 2.f, rect.right(), cy + 2.f), 2.f, SliderTrack);

    if (enabled)
        FillRRect(c, SkRect::MakeLTRB(rect.left(), cy - 2.f, x, cy + 2.f), 2.f, SliderBlue);

    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(0x60000000);
    c.drawCircle(x, cy + 0.8f, r + 0.5f, p);
    p.setColor(enabled ? SliderKnobTop : 0xFF8A8A8A);
    c.drawCircle(x, cy, r, p);
}

/* ---------------------------------------- NoteInspector ---------------------------------------- */

NoteInspector::NoteInspector(PianoRoll &roll, AKNode *parent) noexcept : Canvas(parent), m_roll(roll)
{
    layout().setWidth(Width);
    layout().setFlexShrink(0.f);

    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        switch (partAt(pointerPos()))
        {
        case Part::Quantize:
            return { "Time Quantize", "Choose a note value to move the selected notes (all of them if none is selected) to the closest ones. Off leaves them where they are." };
        case Part::QButton:
            return { "Quantize", "Quantizes the selected notes (all of them if none is selected) again, to the Time Quantize value. (Q)" };
        case Part::Strength:
            return { "Strength", "How far quantizing moves the notes towards the grid: 100% all the way, less keeps some of their feel." };
        case Part::Swing:
            return { "Swing", "Delays every second note value when quantizing: 50% is straight, more swings." };
        case Part::Velocity:
            return { "Velocity", "How hard the selected notes are played. Drag to change them (their differences are kept)." };
        case Part::None:
            break;
        }

        return { "Piano Roll Inspector", "The region shown and the settings to quantize its notes." };
    });
}

NoteInspector::Layout NoteInspector::layoutFor(float w) const noexcept
{
    Layout l;
    l.quantize = SkRect::MakeXYWH(10.f, 84.f, w - 20.f - 34.f, 22.f);
    l.qButton = SkRect::MakeXYWH(w - 10.f - 28.f, 84.f, 28.f, 22.f);
    l.strengthLabel = 134.f;
    l.strength = SkRect::MakeXYWH(10.f, 142.f, w - 20.f, 16.f);
    l.swingLabel = 182.f;
    l.swing = SkRect::MakeXYWH(10.f, 190.f, w - 20.f, 16.f);
    l.velocityLabel = 246.f;
    l.velocity = SkRect::MakeXYWH(10.f, 254.f, w - 20.f, 16.f);
    return l;
}

NoteInspector::Part NoteInspector::partAt(const SkPoint &p) const noexcept
{
    const Layout l { layoutFor(size().width()) };

    if (l.quantize.contains(p.x(), p.y()))
        return Part::Quantize;

    if (l.qButton.contains(p.x(), p.y()))
        return Part::QButton;

    for (const auto &[rect, part] : { std::pair { l.strength, Part::Strength }, std::pair { l.swing, Part::Swing }, std::pair { l.velocity, Part::Velocity } })
        if (rect.makeOutset(0.f, 4.f).contains(p.x(), p.y()))
            return part;

    return Part::None;
}

void NoteInspector::draw(SkCanvas &c, const SkSize &s)
{
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), InspectorBg);
    setOpaque();
    const Layout l { layoutFor(s.width()) };
    const SkFont title { Font(12.5f, Weight::Semibold) }, small { Font(11.f) }, label { Font(11.5f) }, value { Font(11.5f, Weight::Medium) };

    // The region and its track
    std::string name { "No Region Selected" }, on;
    Project &p { m_roll.session.project };

    if (const Track *t { m_roll.track() })
    {
        on = "on Track " + t->name;

        if (!m_roll.regions().empty())
        {
            const Region *r { p.findRegion(m_roll.regions().front()) };
            name = m_roll.regions().size() > 1 ? std::to_string(m_roll.regions().size()) + " Regions" : r ? r->name : name;
        }
    }

    DrawText(c, Elide(name, title, s.width() - 24.f), 12.f, 22.f, title, Text);

    if (!on.empty())
        DrawText(c, Elide(on, small, s.width() - 24.f), 12.f, 39.f, small, TextSecondary);

    FillRect(c, SkRect::MakeXYWH(0.f, 52.f, s.width(), 1.f), Divider);

    // Time Quantize: its popup and the Q button
    DrawText(c, "Time Quantize", 12.f, 74.f, label, TextSecondary);
    DrawPlate(c, l.quantize, 0xFF4E4E4E, 4.f);
    DrawText(c, QuantizeName(m_roll.quantize), l.quantize.left() + 8.f, CenterBaseline(value, l.quantize.top(), l.quantize.height()), value, Text);

    {
        // ⌃⌄ at its right
        SkPaint pen;
        pen.setAntiAlias(true);
        pen.setStyle(SkPaint::kStroke_Style);
        pen.setStrokeWidth(1.3f);
        pen.setStrokeCap(SkPaint::kRound_Cap);
        pen.setStrokeJoin(SkPaint::kRound_Join);
        pen.setColor(TextSecondary);
        const float cx { l.quantize.right() - 11.f }, cy { l.quantize.centerY() };
        c.drawLine(cx - 3.f, cy - 2.f, cx, cy - 5.f, pen);
        c.drawLine(cx, cy - 5.f, cx + 3.f, cy - 2.f, pen);
        c.drawLine(cx - 3.f, cy + 2.f, cx, cy + 5.f, pen);
        c.drawLine(cx, cy + 5.f, cx + 3.f, cy + 2.f, pen);
    }

    DrawPlate(c, l.qButton, 0xFF4E4E4E, 4.f);
    DrawText(c, "Q", l.qButton.centerX(), CenterBaseline(value, l.qButton.top(), l.qButton.height()), value, Text, Align::Center);

    // Strength and Swing
    DrawText(c, "Strength", 12.f, l.strengthLabel, label, TextSecondary);
    DrawText(c, std::to_string(m_roll.strength), s.width() - 12.f, l.strengthLabel, value, Text, Align::Right);
    DrawSlider(c, l.strength, float(m_roll.strength) / 100.f, true);
    DrawText(c, "Swing", 12.f, l.swingLabel, label, TextSecondary);
    DrawText(c, std::to_string(m_roll.swing), s.width() - 12.f, l.swingLabel, value, Text, Align::Right);
    DrawSlider(c, l.swing, float(m_roll.swing) / 100.f, true);

    FillRect(c, SkRect::MakeXYWH(0.f, 222.f, s.width(), 1.f), Divider);

    // Velocity of the selected notes
    const int velocity { m_roll.selectedVelocity() };
    DrawText(c, "Velocity", 12.f, l.velocityLabel, label, velocity < 0 ? TextTertiary : TextSecondary);
    DrawText(c, velocity < 0 ? "—" : std::to_string(velocity), s.width() - 12.f, l.velocityLabel, value, velocity < 0 ? TextTertiary : Text, Align::Right);
    DrawSlider(c, l.velocity, velocity < 0 ? 0.f : float(velocity - 1) / 126.f, velocity >= 0);
}

void NoteInspector::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);
    m_roll.session.focus = Session::Focus::PianoRoll;

    if (e.button != BTN_LEFT)
        return;

    if (!e.pressed)
    {
        if (m_dragging == Part::Velocity)
            m_roll.session.project.commitNotes();

        m_dragging = Part::None;
        grabPointer(false);
        return;
    }

    m_roll.session.onEndEditing.notify();
    const Part part { partAt(pointerPos()) };
    const Layout l { layoutFor(size().width()) };

    if (part == Part::Quantize)
    {
        // Choosing a value quantizes to it, like Logic's
        std::vector<MenuItem> items;

        for (const int64_t ticks : std::initializer_list<int64_t> { 0, -1, Ppq * 4, Ppq * 2, Ppq, Ppq / 2, Ppq / 4, Ppq / 8, -1, Ppq * 2 / 3, Ppq / 3, Ppq / 6 })
        {
            if (ticks < 0)
            {
                items.push_back({});
                continue;
            }

            items.push_back({ QuantizeName(ticks), [this, ticks]{
                m_roll.quantize = ticks;

                if (ticks > 0)
                    m_roll.quantizeNotes();

                redraw();
            }, true, ticks == m_roll.quantize });
        }

        m_roll.session.menuBelow = SkIRect::MakeXYWH(worldRect().x() + int(l.quantize.left()), worldRect().y() + int(l.quantize.top()),
                                                      int(l.quantize.width()), int(l.quantize.height()));

        if (m_roll.session.showMenu)
            m_roll.session.showMenu(items, &e);

        return;
    }

    if (part == Part::QButton)
    {
        m_roll.quantizeNotes();
        return;
    }

    if (part == Part::Velocity && m_roll.selectedVelocity() < 0)
        return;

    if (part == Part::Strength || part == Part::Swing || part == Part::Velocity)
    {
        if (part == Part::Velocity)
            m_roll.session.project.pushUndo();

        m_dragging = part;
        grabPointer(true);
        setFromPointer();
    }
}

void NoteInspector::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    Canvas::pointerMoveEvent(e);

    if (m_dragging != Part::None)
        setFromPointer();
}

void NoteInspector::setFromPointer() noexcept
{
    const Layout l { layoutFor(size().width()) };
    const SkRect &rect { m_dragging == Part::Strength ? l.strength : m_dragging == Part::Swing ? l.swing : l.velocity };
    const float t { std::clamp((pointerPos().x() - rect.left() - 7.f) / (rect.width() - 14.f), 0.f, 1.f) };

    if (m_dragging == Part::Strength)
        m_roll.strength = int(std::lround(t * 100.f));
    else if (m_dragging == Part::Swing)
        m_roll.swing = int(std::lround(t * 100.f));
    else if (m_dragging == Part::Velocity)
    {
        // The selected notes move by as much as their average does
        const int now { m_roll.selectedVelocity() };
        const int target { 1 + int(std::lround(t * 126.f)) };

        if (now >= 0 && target != now)
        {
            Project &p { m_roll.session.project };

            for (const uint64_t id : m_roll.regions())
                if (Region *r { p.findRegion(id) })
                    for (Note &n : r->notes)
                        if (n.selected)
                            n.velocity = uint8_t(std::clamp(int(n.velocity) + target - now, 1, 127));

            m_roll.lastVelocity = target;
            p.commitNotes(false);
        }
    }

    redraw();
}

/* ------------------------------------------ PianoKeys ------------------------------------------ */

PianoKeys::PianoKeys(PianoRoll &roll, AKNode *parent) noexcept : Canvas(parent), m_roll(roll)
{
    layout().setFlex(1.f);
    layout().setMinHeight(0.f);

    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        const int key { keyAt(pointerPos()) };
        const std::string name { key >= 0 ? NoteName(key) : "" };
        return { "Keyboard" + (name.empty() ? "" : " (" + name + ")"),
                 "Click a key to play it (further right: louder) and select the notes of its pitch; Shift adds them. C3 is middle C." };
    });
}

static bool HasKeyNames(const PianoRoll &roll) noexcept
{
    const Track *t { roll.track() };
    return t && t->instrument.instance && !t->instrument.instance->keyName(36).empty();
}

int PianoKeys::keyAt(const SkPoint &p) const noexcept
{
    const int pitch { m_roll.yToPitch(p.y()) };

    if (pitch < 0 || pitch > 127)
        return -1;

    // A black key, or (past the black keys' end, or on a white row) the white key there: white
    // keys are wider than a row
    if (HasKeyNames(m_roll) || (BlackKey(pitch) && p.x() < size().width() * 0.6f))
        return pitch;

    const int octave { pitch / 12 };
    const float bottom { m_roll.pitchToY(octave * 12) + m_roll.rowHeight };
    const float white { m_roll.rowHeight * 12.f / 7.f };
    static constexpr int Whites[] { 0, 2, 4, 5, 7, 9, 11 };
    const int k { std::clamp(int((bottom - p.y()) / white), 0, 6) };
    return std::min(127, octave * 12 + Whites[k]);
}

void PianoKeys::draw(SkCanvas &c, const SkSize &s)
{
    const Track *t { m_roll.track() };
    const auto &live { m_roll.session.liveKeys() };
    const bool names { HasKeyNames(m_roll) };
    const int top { std::min(127, m_roll.yToPitch(0)) }, bottom { std::max(0, m_roll.yToPitch(s.height())) };
    const float rh { m_roll.rowHeight };

    if (names)
    {
        // A drum kit: a row per key, with the name of what it plays
        const SkFont font { Font(std::min(10.5f, rh * 0.75f)) };

        for (int pitch = bottom; pitch <= top; pitch++)
        {
            const float y { m_roll.pitchToY(pitch) };
            const std::string name { t->instrument.instance->keyName(pitch) };
            FillRect(c, SkRect::MakeXYWH(0.f, y, s.width(), rh), live.test(size_t(pitch)) ? KeyPlaying : BlackKey(pitch) ? 0xFF3A3A3A : 0xFF444444);
            FillRect(c, SkRect::MakeXYWH(0.f, y + rh - 1.f, s.width(), 1.f), 0xFF2A2A2A);

            if (rh >= 8.f)
                DrawText(c, Elide(name.empty() ? NoteName(pitch) : name, font, s.width() - 10.f), 6.f, CenterBaseline(font, y, rh), font,
                         name.empty() ? TextTertiary : Text);
        }

        return;
    }

    // White keys: seven an octave, as tall as twelve rows together
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), KeyWhite);
    const float white { rh * 12.f / 7.f };
    static constexpr int Whites[] { 0, 2, 4, 5, 7, 9, 11 };
    const SkFont font { Font(std::clamp(rh * 0.68f, 7.5f, 10.f), Weight::Medium) };

    for (int octave = bottom / 12; octave <= top / 12; octave++)
    {
        const float octaveBottom { m_roll.pitchToY(octave * 12) + rh };

        for (int k = 0; k < 7; k++)
        {
            const int pitch { octave * 12 + Whites[k] };

            if (pitch > 127)
                break;

            const SkRect key { SkRect::MakeLTRB(0.f, octaveBottom - float(k + 1) * white, s.width(), octaveBottom - float(k) * white) };

            if (live.test(size_t(pitch)))
                FillRect(c, key, KeyPlaying);

            FillRect(c, SkRect::MakeXYWH(0.f, key.bottom() - 1.f, s.width(), 1.f), KeyWhiteLine);

            if (k == 0 && white >= 9.f)
                DrawText(c, NoteName(pitch), s.width() - 4.f, key.bottom() - std::max(2.f, (white - font.getSize()) * 0.5f) - 1.f, font,
                         live.test(size_t(pitch)) ? Text : KeyLabel, Align::Right);
        }
    }

    // Black keys, over them: a row tall, 60% as wide
    SkPaint black;
    black.setAntiAlias(true);

    for (int pitch = bottom; pitch <= top; pitch++)
    {
        if (!BlackKey(pitch))
            continue;

        const float y { m_roll.pitchToY(pitch) };
        black.setColor(live.test(size_t(pitch)) ? Mix(KeyPlaying, 0xFF000000, 0.7f) : KeyBlack);
        c.drawRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(-3.f, y + 0.5f, s.width() * 0.6f, y + rh - 0.5f), 2.f, 2.f), black);
    }

    FillRect(c, SkRect::MakeXYWH(s.width() - 1.f, 0.f, 1.f, s.height()), 0xFF8A8A8A);
}

void PianoKeys::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);
    m_roll.session.focus = Session::Focus::PianoRoll;

    if (e.button != BTN_LEFT)
        return;

    if (!e.pressed)
    {
        if (m_playing >= 0)
            m_roll.session.playNote(m_playing, 0);

        m_playing = -1;
        grabPointer(false);
        return;
    }

    const SkPoint p { pointerPos() };
    const int key { keyAt(p) };

    if (key < 0)
        return;

    grabPointer(true);
    m_playing = key;
    m_roll.session.playNote(key, std::clamp(int(40.f + 87.f * p.x() / size().width()), 1, 127));

    // The notes of the key get selected (Shift: added)
    Project &project { m_roll.session.project };
    bool any { false };

    for (const uint64_t id : m_roll.regions())
        if (Region *r { project.findRegion(id) })
            for (Note &n : r->notes)
            {
                const bool match { n.pitch == key };
                any |= match;

                if (!Canvas::Shift())
                    n.selected = match;
                else if (match)
                    n.selected = true;
            }

    if (any || !Canvas::Shift())
        project.commitNotes(true);
}

void PianoKeys::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    Canvas::pointerMoveEvent(e);
    const SkPoint p { pointerPos() };
    const int key { keyAt(p) };
    m_roll.setPointerInfo(key, -1.0);

    // Dragging plays the keys passed over
    if (m_playing < 0 || key < 0 || key == m_playing)
        return;

    m_roll.session.playNote(m_playing, 0);
    m_playing = key;
    m_roll.session.playNote(key, std::clamp(int(40.f + 87.f * p.x() / size().width()), 1, 127));
}

/* ------------------------------------------ PianoRuler ----------------------------------------- */

PianoRuler::PianoRuler(PianoRoll &roll, AKNode *parent) noexcept : Canvas(parent), m_roll(roll)
{
    layout().setHeight(Height);
    layout().setFlexShrink(0.f);
    QuickHelp::Set(this, "Ruler", "Bars and beats, and the regions shown in their color. Click or drag to move the playhead.");
}

void PianoRuler::draw(SkCanvas &c, const SkSize &s)
{
    const Project &p { m_roll.session.project };
    const float upper { s.height() - StripHeight };
    FillRect(c, SkRect::MakeWH(s.width(), upper), RulerUpper);
    FillRect(c, SkRect::MakeLTRB(0.f, upper, s.width(), s.height()), RulerLower);
    setOpaque();

    // Bars where the time map puts them (signature changes)
    const TimeMap &map { p.timeMap() };
    const int64_t firstBar { std::max<int64_t>(0, map.barAt(m_roll.xToTick(0.0))) };
    const double pxPerBar { double(map.barTicks(firstBar)) * m_roll.pxPerTick };
    int every { 1 };

    while (pxPerBar * every < 40.0)
        every *= 2;

    const SkFont font { Font(11.f) };

    for (int64_t b = firstBar; ; b++)
    {
        const double barTick { double(map.barTick(b)) };
        const float x { float(std::round(m_roll.tickToX(barTick))) };

        if (x > s.width())
            break;

        if (b % every == 0)
        {
            FillRect(c, SkRect::MakeXYWH(x, 2.f, 1.f, upper - 2.f), 0xFF6E6E6E);
            DrawText(c, std::to_string(b + 1), x + 4.f, 14.f, font, RulerText);
        }

        int num, den;
        map.signatureOf(b, num, den);
        const double beat { double(Ppq * 4 / den) }, pxPerBeat { beat * m_roll.pxPerTick };

        if (every > 1 || pxPerBeat < 8.0)
            continue;

        const int divisions { pxPerBeat / 4.0 >= 8.0 ? 4 : 1 };

        for (int i = 1; i < num * divisions; i++)
        {
            const float tx { float(std::round(m_roll.tickToX(barTick + double(i) * beat / divisions))) };
            const bool onBeat { i % divisions == 0 };
            FillRect(c, SkRect::MakeXYWH(tx, upper - (onBeat ? 7.f : 4.f), 1.f, onBeat ? 7.f : 4.f), onBeat ? RulerTickBeat : RulerTickDiv);
        }
    }

    // The regions shown: a strip each, pale in their color, with the name
    const Track *t { m_roll.track() };

    if (!t)
        return;

    const SkColor color { ColorsRegion[t->color % ColorCount] };
    const SkFont name { Font(10.5f, Weight::Medium) };

    for (const uint64_t id : m_roll.regions())
    {
        const Region *r { m_roll.session.project.findRegion(id) };

        if (!r)
            continue;

        const float x0 { float(std::max(-4.0, m_roll.tickToX(m_roll.regionStartTick(*r)))) };
        const float x1 { float(std::min(double(s.width()) + 4.0, m_roll.tickToX(m_roll.regionEndTick(*r)))) };

        if (x1 <= 0.f || x0 >= s.width())
            continue;

        const SkRect strip { SkRect::MakeLTRB(x0, upper + 1.f, std::max(x1, x0 + 2.f), s.height() - 1.f) };
        FillRRect(c, strip, 3.f, Pale(color));
        c.save();
        c.clipRect(strip);
        DrawText(c, r->name, std::max(x0, 0.f) + 6.f, CenterBaseline(name, strip.top(), strip.height()), name, 0xFF10202E);
        c.restore();
    }
}

void PianoRuler::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    m_dragging = e.pressed;
    grabPointer(e.pressed);

    if (e.pressed)
        locate();
}

void PianoRuler::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    Canvas::pointerMoveEvent(e);

    if (m_dragging)
        locate();
}

void PianoRuler::locate() noexcept
{
    const double tick { std::max(0.0, double(m_roll.snap(m_roll.xToTick(pointerPos().x())))) };
    m_roll.session.locate(m_roll.session.project.ticksToFrames(int64_t(tick)));
}

/* ------------------------------------------- NoteGrid ------------------------------------------ */

NoteGrid::NoteGrid(PianoRoll &roll, AKNode *parent) noexcept : Canvas(parent), m_roll(roll)
{
    layout().setFlex(1.f);
    layout().setMinHeight(0.f);

    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        const Hit hit { hitTest(pointerPos()) };

        switch (hit.part)
        {
        case Part::Body:
            return { "Note", "Click to select it (Shift adds it). Drag to move it in time and pitch, Option-drag to copy it. "
                             "Option-↑/↓ transposes the selected notes, Q quantizes them, Delete removes them." };
        case Part::Left:
            return { "Note Start", "Drag to change where the note starts (its end stays)." };
        case Part::Right:
            return { "Note End", "Drag to make the note longer or shorter." };
        case Part::None:
            break;
        }

        if (m_roll.regions().empty())
            return { "Piano Roll", "Select a MIDI region to edit its notes, or double-click a software instrument track's lane to create one." };

        return { "Piano Roll", "Double-click or ⌃-click to add a note (drag to set its length). Drag to select notes with a rectangle. "
                               "Control-scroll zooms; Option-scroll makes the rows taller." };
    });
}

NoteGrid::Hit NoteGrid::hitTest(const SkPoint &p) const noexcept
{
    Hit hit;
    const int pitch { m_roll.yToPitch(p.y()) };
    const Project &project { m_roll.session.project };

    // The last drawn wins: the regions and their notes backwards
    for (auto id { m_roll.regions().rbegin() }; id != m_roll.regions().rend(); ++id)
    {
        const Region *r { const_cast<Project&>(project).findRegion(*id) };

        if (!r)
            continue;

        for (size_t i = r->notes.size(); i-- > 0; )
        {
            const Note &n { r->notes[i] };

            if (n.pitch != pitch)
                continue;

            const double start { m_roll.noteStart(*r, n) };
            const double x0 { m_roll.tickToX(start) }, x1 { std::max(x0 + 4.0, m_roll.tickToX(start + double(m_roll.noteLength(*r, n)))) };

            if (p.x() < x0 || p.x() >= x1)
                continue;

            const double edge { std::min(6.0, (x1 - x0) / 3.0) };
            hit.regionId = r->id;
            hit.index = i;
            hit.part = x1 - p.x() <= edge ? Part::Right : (p.x() - x0 < edge && x1 - x0 > 12.0) ? Part::Left : Part::Body;
            return hit;
        }
    }

    return hit;
}

void NoteGrid::draw(SkCanvas &c, const SkSize &s)
{
    const Project &p { m_roll.session.project };
    const float rh { m_roll.rowHeight };
    const int top { std::min(127, m_roll.yToPitch(0)) }, bottom { std::max(0, m_roll.yToPitch(s.height())) };
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), RowBlack);
    setOpaque();

    // A row per key: lighter for white keys, a darker line between B and C and between E and F
    for (int pitch = bottom; pitch <= top; pitch++)
    {
        const float y { m_roll.pitchToY(pitch) };
        FillRect(c, SkRect::MakeXYWH(0.f, y, s.width(), rh), BlackKey(pitch) ? RowBlack : RowWhite);

        if (pitch % 12 == 0)
            FillRect(c, SkRect::MakeXYWH(0.f, y + rh - 1.f, s.width(), 1.f), RowOctaveLine);
        else if (pitch % 12 == 5)
            FillRect(c, SkRect::MakeXYWH(0.f, y + rh - 1.f, s.width(), 1.f), RowLine);
    }

    // The grid: bars, beats and divisions, as the zoom lets them fit (bars where the time map puts them)
    {
        const TimeMap &map { p.timeMap() };
        const double step { double(m_roll.gridStep()) };

        for (int64_t b = std::max<int64_t>(0, map.barAt(m_roll.xToTick(0.0))); ; b++)
        {
            const double start { double(map.barTick(b)) }, end { double(map.barTick(b + 1)) };

            if (m_roll.tickToX(start) > s.width())
                break;

            const double beat { double(map.beatTicks(b)) };

            for (double tick = start; tick < end - 0.5; tick += std::max(step, 1.0))
            {
                const float x { float(std::round(m_roll.tickToX(tick))) };

                if (x > s.width())
                    break;

                const bool onBar { tick == start }, onBeat { std::fmod(tick - start + 0.5, beat) < 1.0 };
                FillRect(c, SkRect::MakeXYWH(x, 0.f, 1.f, s.height()), onBar ? LineBar : onBeat ? LineBeat : LineDiv);
            }
        }
    }

    // What's outside the regions shown is darker
    std::vector<std::pair<float, float>> spans;

    for (const uint64_t id : m_roll.regions())
        if (const Region *r { const_cast<Project&>(p).findRegion(id) })
            spans.emplace_back(float(m_roll.tickToX(m_roll.regionStartTick(*r))), float(m_roll.tickToX(m_roll.regionEndTick(*r))));

    std::sort(spans.begin(), spans.end());
    float from { 0.f };

    for (const auto &[x0, x1] : spans)
    {
        if (x0 > from)
            FillRect(c, SkRect::MakeLTRB(from, 0.f, std::min(x0, s.width()), s.height()), OutsideShade);

        from = std::max(from, x1);
    }

    if (from < s.width())
        FillRect(c, SkRect::MakeLTRB(std::max(0.f, from), 0.f, s.width(), s.height()), OutsideShade);

    // The notes, colored by velocity, with a line as long as their velocity inside
    SkPaint fill, border, line;
    fill.setAntiAlias(true);
    border.setAntiAlias(true);
    border.setStyle(SkPaint::kStroke_Style);
    border.setStrokeWidth(1.f);
    line.setAntiAlias(true);
    line.setStrokeWidth(rh >= 10.f ? 1.6f : 1.f);
    line.setStrokeCap(SkPaint::kRound_Cap);
    const bool muted { m_roll.track() && m_roll.track()->mute };
    const bool grooveView { m_roll.grooveView() };

    for (const uint64_t id : m_roll.regions())
    {
        const Region *r { const_cast<Project&>(p).findRegion(id) };

        if (!r)
            continue;

        const double origin { m_roll.originTick(*r) };
        const double shownFrom { m_roll.regionStartTick(*r) }, shownTo { m_roll.regionEndTick(*r) };

        // The groove view: the notes as recorded (the original, kept) outlined where they aren't played
        if (grooveView)
            for (const Note &n : r->notes)
            {
                const double start { m_roll.noteStart(*r, n) };

                if (n.pitch < bottom || n.pitch > top || (std::abs(start - (origin + double(n.start))) < 1.0 && m_roll.noteLength(*r, n) == n.length))
                    continue;

                const double x0 { m_roll.tickToX(origin + double(n.start)) }, x1 { std::max(x0 + 3.0, m_roll.tickToX(origin + double(n.end()))) };

                if (x1 < 0.0 || x0 > s.width())
                    continue;

                const float y { m_roll.pitchToY(n.pitch) };
                SkPaint ghost;
                ghost.setAntiAlias(true);
                ghost.setStyle(SkPaint::kStroke_Style);
                ghost.setStrokeWidth(1.f);
                ghost.setColor(SkColorSetA(VelocityColor(n.velocity), 0x90));
                c.drawRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(float(std::max(x0, -4.0)) + 0.5f, y + 1.5f,
                    float(std::min(x1, double(s.width()) + 4.0)) - 0.5f, y + rh - 1.5f), 2.f, 2.f), ghost);
            }

        for (const Note &n : r->notes)
        {
            if (n.pitch < bottom || n.pitch > top)
                continue;

            const double start { m_roll.noteStart(*r, n) }, end { start + double(m_roll.noteLength(*r, n)) };
            const double x0 { m_roll.tickToX(start) }, x1 { std::max(x0 + 3.0, m_roll.tickToX(end)) };

            if (x1 < 0.0 || x0 > s.width())
                continue;

            // Notes the region doesn't play (before its start, or after its end) are faint
            const bool outside { start < shownFrom - 0.5 || start >= shownTo };
            const float y { m_roll.pitchToY(n.pitch) };
            const SkRect rect { SkRect::MakeLTRB(float(std::max(x0, -4.0)), y + 1.f, float(std::min(x1, double(s.width()) + 4.0)), y + rh - 1.f) };
            const SkColor color { muted ? Mix(0xFF808080, VelocityColor(n.velocity), 0.6f) : VelocityColor(n.velocity) };
            const SkRRect rr { SkRRect::MakeRectXY(rect, 2.f, 2.f) };
            const uint8_t alpha { uint8_t(outside ? 0x60 : 0xFF) };

            fill.setColor(SkColorSetA(n.selected ? Mix(0xFFFFFFFF, color, 0.55f) : color, alpha));
            c.drawRRect(rr, fill);
            border.setColor(SkColorSetA(n.selected ? 0xFF0C0C0C : Mix(0xFF000000, color, 0.45f), alpha));
            c.drawRRect(SkRRect::MakeRectXY(rect.makeInset(0.5f, 0.5f), 1.6f, 1.6f), border);

            if (rect.width() > 8.f && rh >= 6.f)
            {
                const float lx0 { rect.left() + 3.f }, lx1 { lx0 + (rect.width() - 6.f) * float(n.velocity) / 127.f };
                line.setColor(SkColorSetA(n.selected ? Mix(0xFF000000, color, 0.55f) : Mix(0xFFFFFFFF, color, 0.6f), alpha));
                c.drawLine(lx0, rect.centerY(), std::max(lx0 + 1.f, lx1), rect.centerY(), line);
            }
        }
    }

    // The rubber band
    if (m_drag == Drag::Rubber)
    {
        const SkRect band { SkRect::MakeLTRB(std::min(m_press.x(), m_pointer.x()), std::min(m_press.y(), m_pointer.y()),
                                             std::max(m_press.x(), m_pointer.x()), std::max(m_press.y(), m_pointer.y())) };
        FillRect(c, band, 0x24FFFFFF);
        SkPaint edge;
        edge.setStyle(SkPaint::kStroke_Style);
        edge.setColor(0xA0FFFFFF);
        c.drawRect(band.makeInset(0.5f, 0.5f), edge);
    }

    if (m_drag == Drag::Move || m_drag == Drag::Left || m_drag == Drag::Right)
        drawHelpTag(c, s);
}

void NoteGrid::drawHelpTag(SkCanvas &c, const SkSize &s)
{
    // Like Logic's help tag: what the drag does, and where the note is now
    Project &p { m_roll.session.project };
    const Region *r { p.findRegion(m_grabbed.regionId) };

    if (!r || m_grabbed.index >= r->notes.size())
        return;

    const Note &n { r->notes[m_grabbed.index] };
    const double start { m_roll.noteStart(*r, n) };
    std::vector<std::pair<std::string, std::string>> lines;

    if (m_drag == Drag::Move)
    {
        lines.push_back({ m_copy ? "Copy Event" : "Move Event", "" });
        lines.push_back({ "Position", m_roll.formatPosition(start) });
        lines.push_back({ "Pitch", NoteName(n.pitch) });
    }
    else
    {
        lines.push_back({ "Resize Event", "" });
        lines.push_back({ "Position", m_roll.formatPosition(start) });
        lines.push_back({ "Length", m_roll.formatPosition(double(m_roll.noteLength(*r, n)), true) });
    }

    const SkFont label { Font(10.5f) }, value { Font(10.5f, Weight::Semibold) };
    constexpr float Line { 15.f }, Pad { 7.f }, Column { 58.f };
    float width { 0.f };

    for (const auto &[l, v] : lines)
        width = std::max(width, v.empty() ? TextWidth(l, value) : Column + TextWidth(v, value));

    const SkSize box { width + Pad * 2.f, float(lines.size()) * Line + Pad * 2.f - 3.f };
    float x { m_pointer.x() + 16.f }, y { m_pointer.y() + 18.f };

    if (x + box.width() > s.width() - 4.f)
        x = m_pointer.x() - 16.f - box.width();

    if (y + box.height() > s.height() - 4.f)
        y = m_pointer.y() - 12.f - box.height();

    const SkRect rect { SkRect::MakeXYWH(x, y, box.width(), box.height()) };
    FillRRect(c, rect.makeOffset(0.f, 1.f), 5.f, 0x70000000);
    FillRRect(c, rect, 5.f, 0xF2393939);
    float ty { rect.top() + Pad + 9.f };

    for (const auto &[l, v] : lines)
    {
        if (v.empty())
            DrawText(c, l, rect.left() + Pad, ty, value, Text);
        else
        {
            DrawText(c, l, rect.left() + Pad, ty, label, TextSecondary);
            DrawText(c, v, rect.left() + Pad + Column, ty, value, Text);
        }

        ty += Line;
    }
}

void NoteGrid::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);
    Session &session { m_roll.session };
    Project &project { session.project };
    const SkPoint p { pointerPos() };
    m_pointer = p;

    if (!e.pressed)
    {
        if (e.button == BTN_LEFT)
            endDrag();

        return;
    }

    session.focus = Session::Focus::PianoRoll;
    session.onEndEditing.notify();
    const Hit hit { hitTest(p) };

    if (e.button == BTN_RIGHT)
    {
        // Its menu: on a note, it gets selected first
        if (hit.regionId)
            if (Region *r { project.findRegion(hit.regionId) }; r && !r->notes[hit.index].selected)
            {
                for (const uint64_t id : m_roll.regions())
                    if (Region *other { project.findRegion(id) })
                        for (Note &n : other->notes)
                            n.selected = false;

                r->notes[hit.index].selected = true;
                project.commitNotes(true);
            }

        const bool selected { m_roll.hasSelectedNotes() };
        std::vector<MenuItem> items {
            { "Cut", [this]{ m_roll.cutNotes(); }, selected },
            { "Copy", [this]{ m_roll.copyNotes(); }, selected },
            { "Paste", [this]{ m_roll.pasteNotes(); }, m_roll.canPaste() && !m_roll.regions().empty() },
            { "Delete", [this]{ m_roll.deleteSelected(); }, selected },
            { "Select All", [this]{ m_roll.selectAll(); }, !m_roll.regions().empty() },
            {},
            { "Quantize", [this]{ m_roll.quantizeNotes(); }, !m_roll.regions().empty() && m_roll.quantize > 0 },
            { "Reset to Groove Timing", [this]{ m_roll.resetGrooveTiming(); }, m_roll.hasGrooveEdits() },
            { "Transpose +1 Semitone", [this]{ m_roll.transpose(1); }, selected },
            { "Transpose −1 Semitone", [this]{ m_roll.transpose(-1); }, selected },
            { "Transpose +1 Octave", [this]{ m_roll.transpose(12); }, selected },
            { "Transpose −1 Octave", [this]{ m_roll.transpose(-12); }, selected } };

        if (session.showMenu)
            session.showMenu(items, &e);

        return;
    }

    if (e.button != BTN_LEFT)
        return;

    const bool twice { doubleClick() };

    if (!hit.regionId)
    {
        // A double click or a ⌃ click adds a note, then dragging sets its length
        if (twice || Ctrl())
        {
            const double tick { m_roll.xToTick(p.x()) };
            const int pitch { m_roll.yToPitch(p.y()) };
            Region *r { m_roll.regionFor(tick) };

            if (!r || pitch < 0 || pitch > 127)
                return;

            const uint64_t regionId { r->id };
            project.pushUndo();

            for (const uint64_t id : m_roll.regions())
                if (Region *other { project.findRegion(id) })
                    for (Note &n : other->notes)
                        n.selected = false;

            r = project.findRegion(regionId);
            const double step { double(m_roll.gridStep()) };
            const double at { session.snap ? std::floor(tick / step) * step : tick };
            Note n;
            n.start = std::max<int64_t>(0, int64_t(std::llround(at - m_roll.originTick(*r))));
            n.length = m_roll.lastLength;
            n.pitch = uint8_t(pitch);
            n.velocity = uint8_t(m_roll.lastVelocity);
            n.selected = true;

            // Editing where the groove plays: there, where it's clicked (else its own timing is)
            if (m_roll.grooveEdit())
                m_roll.placeNote(*r, n, Note { n }, at, n.length);

            r->notes.push_back(n);
            m_roll.fitRegions();
            project.commitNotes(false, false);

            session.playNote(pitch, n.velocity);
            m_sounding = pitch;
            m_created = true;
            m_grabbed = { regionId, project.findRegion(regionId)->notes.size() - 1, Part::Right };
            m_pressPart = Part::Right;
            m_pressWasSelected = true;
            m_copy = false;
            m_drag = Drag::Pending;
            m_press = p;
            grabPointer(true);
            return;
        }

        // A rubber band, from an empty place (Shift adds to what's selected)
        m_rubberBase.clear();

        for (const uint64_t id : m_roll.regions())
            if (Region *r { project.findRegion(id) })
            {
                std::vector<bool> base;

                for (Note &n : r->notes)
                {
                    if (!Shift())
                        n.selected = false;

                    base.push_back(n.selected);
                }

                m_rubberBase.emplace_back(id, std::move(base));
            }

        project.commitNotes(true);
        m_drag = Drag::Rubber;
        m_press = p;
        grabPointer(true);
        return;
    }

    Region *r { project.findRegion(hit.regionId) };
    Note &note { r->notes[hit.index] };
    m_pressWasSelected = note.selected;

    if (Shift())
        note.selected = !note.selected;
    else if (!note.selected)
    {
        for (const uint64_t id : m_roll.regions())
            if (Region *other { project.findRegion(id) })
                for (Note &n : other->notes)
                    n.selected = false;

        note.selected = true;
    }

    // Like Logic: a note clicked is heard, and new notes get its length and velocity
    m_roll.lastLength = m_roll.noteLength(*r, note);
    m_roll.lastVelocity = note.velocity;
    session.playNote(note.pitch, note.velocity);
    m_sounding = note.pitch;
    project.commitNotes(true);

    m_created = false;
    m_drag = Drag::Pending;
    m_pressPart = hit.part;
    m_press = p;
    m_grabbed = hit;
    m_copy = Alt() && hit.part == Part::Body;
    grabPointer(true);
}

void NoteGrid::beginDrag() noexcept
{
    Project &project { m_roll.session.project };

    // A note just added already has its undo step
    if (!m_created)
        project.pushUndo();

    // Option: copies are left behind, where the notes were
    if (m_copy)
        for (const uint64_t id : m_roll.regions())
            if (Region *r { project.findRegion(id) })
            {
                const size_t count { r->notes.size() };

                for (size_t i = 0; i < count; i++)
                    if (r->notes[i].selected)
                    {
                        Note copy { r->notes[i] };
                        copy.selected = false;
                        r->notes.push_back(copy);
                    }
            }

    m_origins.clear();

    for (const uint64_t id : m_roll.regions())
        if (Region *r { project.findRegion(id) })
            for (size_t i = 0; i < r->notes.size(); i++)
                if (const Note &n { r->notes[i] }; n.selected)
                    m_origins.push_back({ id, i, int64_t(std::llround(m_roll.noteStart(*r, n))), m_roll.noteLength(*r, n), n.pitch, n });

    m_drag = m_pressPart == Part::Left ? Drag::Left : m_pressPart == Part::Right ? Drag::Right : Drag::Move;
}

void NoteGrid::updateDrag() noexcept
{
    Session &session { m_roll.session };
    Project &project { session.project };
    const SkPoint p { m_pointer };

    if (m_drag == Drag::Rubber)
    {
        const double t0 { m_roll.xToTick(std::min(m_press.x(), p.x())) }, t1 { m_roll.xToTick(std::max(m_press.x(), p.x())) };
        const int pitchTop { m_roll.yToPitch(std::min(m_press.y(), p.y())) }, pitchBottom { m_roll.yToPitch(std::max(m_press.y(), p.y())) };

        for (auto &[id, base] : m_rubberBase)
            if (Region *r { project.findRegion(id) })
            {
                for (size_t i = 0; i < r->notes.size() && i < base.size(); i++)
                {
                    Note &n { r->notes[i] };
                    const double start { m_roll.noteStart(*r, n) }, end { start + double(m_roll.noteLength(*r, n)) };
                    const bool inside { n.pitch >= pitchBottom && n.pitch <= pitchTop && end > t0 && start < t1 };
                    n.selected = base[i] || inside;
                }
            }

        project.commitNotes(true);
        return;
    }

    const auto grabbed { std::find_if(m_origins.begin(), m_origins.end(), [this](const Origin &o){
        return o.regionId == m_grabbed.regionId && o.index == m_grabbed.index; }) };

    if (grabbed == m_origins.end())
        return;

    const double dTick { double(p.x() - m_press.x()) / m_roll.pxPerTick };
    const bool snapping { session.snap && !Canvas::Ctrl() };
    const int64_t minLength { snapping ? std::max<int64_t>(10, m_roll.gridStep()) : 10 };

    if (m_drag == Drag::Move)
    {
        // The grabbed note snaps; the others keep their distance to it
        int64_t shift { m_roll.snap(double(grabbed->start) + dTick) - grabbed->start };
        int dp { m_roll.yToPitch(p.y()) - m_roll.yToPitch(m_press.y()) };

        for (const Origin &o : m_origins)
        {
            if (const Region *r { project.findRegion(o.regionId) })
                shift = std::max(shift, int64_t(std::ceil(m_roll.originTick(*r))) - o.start); // Not before the content's start

            dp = std::clamp(dp, -o.pitch, 127 - o.pitch);
        }

        for (const Origin &o : m_origins)
            if (Region *r { project.findRegion(o.regionId) }; r && o.index < r->notes.size())
            {
                Note &n { r->notes[o.index] };
                m_roll.placeNote(*r, n, o.note, double(o.start + shift), o.length);
                n.pitch = uint8_t(o.pitch + dp);
            }

        // The grabbed note is heard at its new pitch
        if (const Region *r { project.findRegion(m_grabbed.regionId) }; r && m_grabbed.index < r->notes.size())
        {
            const Note &n { r->notes[m_grabbed.index] };

            if (n.pitch != m_sounding)
            {
                if (m_sounding >= 0)
                    session.playNote(m_sounding, 0);

                m_sounding = n.pitch;
                session.playNote(n.pitch, n.velocity);
            }
        }
    }
    else if (m_drag == Drag::Right)
    {
        const int64_t end { grabbed->start + grabbed->length };
        const int64_t delta { m_roll.snap(double(end) + dTick) - end };

        for (const Origin &o : m_origins)
            if (Region *r { project.findRegion(o.regionId) }; r && o.index < r->notes.size())
                m_roll.placeNote(*r, r->notes[o.index], o.note, double(o.start), std::max(minLength, o.length + delta));
    }
    else if (m_drag == Drag::Left)
    {
        const int64_t delta { m_roll.snap(double(grabbed->start) + dTick) - grabbed->start };

        for (const Origin &o : m_origins)
            if (Region *r { project.findRegion(o.regionId) }; r && o.index < r->notes.size())
            {
                const double origin { m_roll.originTick(*r) };
                const int64_t end { o.start + o.length };
                const int64_t start { std::clamp(o.start + delta, int64_t(std::ceil(origin)), end - minLength) };
                m_roll.placeNote(*r, r->notes[o.index], o.note, double(start), end - start);
            }
    }

    project.commitNotes(false, false);
}

void NoteGrid::endDrag() noexcept
{
    Session &session { m_roll.session };
    Project &project { session.project };
    const Drag drag { m_drag };
    m_drag = Drag::None;
    grabPointer(false);

    if (m_sounding >= 0)
        session.playNote(m_sounding, 0);

    m_sounding = -1;

    if (drag == Drag::Pending && !m_created)
    {
        // A plain click on one of several selected notes leaves only that one selected
        if (m_pressWasSelected && !Shift())
        {
            for (const uint64_t id : m_roll.regions())
                if (Region *r { project.findRegion(id) })
                    for (size_t i = 0; i < r->notes.size(); i++)
                        r->notes[i].selected = id == m_grabbed.regionId && i == m_grabbed.index;

            project.commitNotes(true);
        }
    }
    else if (drag == Drag::Move || drag == Drag::Left || drag == Drag::Right || m_created)
    {
        if (const Region *r { project.findRegion(m_grabbed.regionId) }; r && m_grabbed.index < r->notes.size())
            m_roll.lastLength = m_roll.noteLength(*r, r->notes[m_grabbed.index]);

        m_roll.fitRegions();
        project.commitNotes(false);
    }
    else if (drag == Drag::Rubber)
        m_rubberBase.clear();

    m_created = false;
    m_origins.clear();
    redraw();
}

void NoteGrid::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    Canvas::pointerMoveEvent(e);
    const SkPoint p { pointerPos() };
    m_pointer = p;
    m_roll.setPointerInfo(m_roll.yToPitch(p.y()), m_roll.xToTick(p.x()));

    if (m_drag == Drag::None)
    {
        const Hit hit { hitTest(p) };
        setCursor(hit.part == Part::Left || hit.part == Part::Right ? CZCursorShape::ResizeColumn : CZCursorShape::Default);
        return;
    }

    if (m_drag == Drag::Pending)
    {
        if (std::abs(p.x() - m_press.x()) < 3.f && std::abs(p.y() - m_press.y()) < 3.f)
            return;

        beginDrag();
    }

    updateDrag();
    redraw();
}

void NoteGrid::pointerLeaveEvent(const CZPointerLeaveEvent &e)
{
    Canvas::pointerLeaveEvent(e);

    if (m_drag == Drag::None)
    {
        setCursor(CZCursorShape::Default);
        m_roll.setPointerInfo(-1, -1.0);
    }
}

/* ------------------------------------------- PianoRoll ----------------------------------------- */

PianoRoll::PianoRoll(Session &s, AKNode *parent) noexcept :
    AKContainer(YGFlexDirectionColumn, true, parent),
    session(s)
{
    layout().setFlexShrink(0.f);
    layout().setHeight(340.f);

    m_line.layout().setHeight(1.f);
    m_line.layout().setFlexShrink(0.f);

    m_bar.layout().setFlexDirection(YGFlexDirectionRow);
    m_bar.layout().setAlignItems(YGAlignCenter);
    m_bar.layout().setHeight(PaneBarHeight);
    m_bar.layout().setFlexShrink(0.f);
    m_bar.layout().setPadding(YGEdgeHorizontal, 10.f);
    m_barLeft.layout().setFlex(1.f);
    m_barLeft.layout().setAlignItems(YGAlignCenter);
    m_barLeft.layout().setGap(YGGutterColumn, 6.f);

    // Link and Catch, as at the left of Logic's Piano Roll bar
    for (Button *b : { &m_linkButton, &m_catch, &m_flex })
    {
        b->layout().setWidth(30.f);
        b->layout().setHeight(20.f);
        b->setColors(PaneBarButton, Accent);
    }

    m_linkButton.setColors(PaneBarButton, 0xFFC8A632); // Yellow: Content Link, like Logic's
    m_linkButton.setOn(m_link);
    m_linkButton.onClick.subscribe(this, [this]{ setLink(!m_link); });
    m_catch.setOn(session.catchEditor);
    m_catch.onClick.subscribe(this, [this]{ session.setCatch(true, !session.catchEditor); });
    session.onCatchChanged.subscribe(this, [this]{
        m_catch.setOn(session.catchEditor);
        m_caughtAt = -1;
        updatePlayhead();
    });
    QuickHelp::Set(&m_linkButton, "Link", "When on (yellow), the Piano Roll shows the MIDI regions selected in the Tracks area. Off, it keeps showing its regions whatever is selected.");
    CZ::MHelpTag::Set(&m_linkButton, "Link", "");
    // Flex (shown with a track matching the groove track): edits change where the groove plays the notes
    m_flex.onClick.subscribe(this, [this]{ session.project.setFlexView(!session.project.flexView()); });
    QuickHelp::Set(&m_flex, "Flex", "Shown when the track matches the groove track: its notes are shown where they play, the groove's "
                   "(outlined: where they were played, kept as they are). On, moving or resizing a note changes where the groove plays it and "
                   "the original stays. Off, it moves the original, and the groove places it again. (⌃F)");
    CZ::MHelpTag::Set(&m_flex, "Flex", "⌃F");
    QuickHelp::Set(&m_catch, "Catch", "When on, the Piano Roll follows the playhead: the page turns when it reaches the right end. Scrolling by hand while playing turns it off. (`)");
    CZ::MHelpTag::Set(&m_catch, "Catch Playhead Position", "`");
    m_barRight.layout().setFlex(1.f);
    m_barRight.layout().setJustifyContent(YGJustifyFlexEnd);
    m_barRight.setInputRegion(&NoInput);
    m_tabs.layout().setGap(YGGutterColumn, 4.f);

    for (Button *b : { &m_tab, &m_tempoTab, &m_drummerTab })
    {
        b->layout().setWidth(100.f);
        b->layout().setHeight(20.f);
        b->setColors(PaneBarButton, Accent);
        b->setFont(11.5f, Weight::Medium);
    }

    m_tab.setOn(true);
    m_smartTempo.setVisible(false);
    m_drummer.setVisible(false);
    m_drummerTab.setVisible(false);
    m_info.setFontSize(11.5f);
    m_info.setTextColor(CZAdaptiveColor(TextSecondary));
    m_info.setInputRegion(&NoInput);
    m_barLine.layout().setHeight(1.f);
    m_barLine.layout().setFlexShrink(0.f);

    m_body.layout().setFlex(1.f);
    m_body.layout().setMinHeight(0.f);
    m_inspectorLine.layout().setWidth(1.f);
    m_inspectorLine.layout().setFlexShrink(0.f);
    m_keysColumn.layout().setWidth(PianoKeys::Width);
    m_keysColumn.layout().setFlexShrink(0.f);
    m_keysCorner.layout().setHeight(PianoRuler::Height);
    m_keysCorner.layout().setFlexShrink(0.f);
    m_keysLine.layout().setWidth(1.f);
    m_keysLine.layout().setFlexShrink(0.f);
    m_right.layout().setFlex(1.f);
    m_right.layout().setMinWidth(0.f);

    m_playhead.setInputRegion(&NoInput);
    m_playhead.layout().setPositionType(YGPositionTypeAbsolute);
    m_playhead.layout().setPosition(YGEdgeTop, 0.f);
    m_playhead.layout().setWidth(1.f);
    m_playhead.layout().setHeightPercent(100.f);

    QuickHelp::Set(&m_tab, "Piano Roll", "Shows the notes of the selected MIDI regions on a grid of keys over time. (E shows or hides it)");
    CZ::MHelpTag::Set(&m_tab, "Piano Roll", "E");
    m_tab.onClick.subscribe(this, [this]{ setTab(Tab::PianoRoll); });
    QuickHelp::Set(&m_tempoTab, "Smart Tempo", "Shows the beats Smart Tempo found in the selected audio region, to correct its tempo and downbeat.");
    m_tempoTab.onClick.subscribe(this, [this]{ setTab(Tab::SmartTempo); });
    QuickHelp::Set(&m_drummerTab, "Drummer Editor", "Shows how the drummer plays the selected Drummer region: the XY pad, the kit, fills, swing and details.");
    m_drummerTab.onClick.subscribe(this, [this]{ setTab(Tab::Drummer); });

    session.project.onChanged.subscribe(this, [this](uint32_t changes){
        // The groove the notes follow (its track's regions, its hits found)
        m_grooveDirty = true;

        if (changes & (Project::Selection | Project::Regions | Project::Structure | Project::Notes | Project::Plugins))
            updateRegions();

        // The tab of what was selected: audio regions only, Smart Tempo; a MIDI region, the Piano Roll
        // The Drummer tab is there while a Drummer region is selected (or shown)
        if (changes & (Project::Selection | Project::Regions | Project::Structure))
        {
            m_drummer.updateRegion();
            const bool drummer { m_drummer.region() != nullptr };
            m_drummerTab.setVisible(drummer);

            if (!drummer && m_tabShown == Tab::Drummer)
                setTab(Tab::PianoRoll);
        }

        if ((changes & Project::Selection) && m_link)
        {
            bool audio { false }, midi { false }, drummer { false };

            for (const Track &t : session.project.tracks())
                for (const Region &r : t.regions)
                    if (r.selected)
                        (r.drummer ? drummer : r.midi ? midi : audio) = true;

            if (drummer)
                setTab(Tab::Drummer);
            else if (midi)
                setTab(Tab::PianoRoll);
            else if (audio)
                setTab(Tab::SmartTempo);
        }

        if (changes & (Project::Selection | Project::Regions | Project::Structure | Project::Notes | Project::Tempo | Project::MixerCh |
                       Project::Plugins | Project::Flex | Project::FlexAudio))
        {
            updateFlexButton();
            redrawAll();
        }
    });

    session.onTick.subscribe(this, [this]{ updatePlayhead(); });
    session.onLiveKeysChanged.subscribe(this, [this]{ m_keys.redraw(); });

    updateRegions();
    updateBar();
    updateFlexButton();
}

void PianoRoll::setLink(bool link) noexcept
{
    if (m_link == link)
        return;

    m_link = link;
    m_linkButton.setOn(link);
    updateRegions();
    redrawAll();
}

const Track *PianoRoll::track() const noexcept
{
    const Track *t { session.project.track(m_link ? session.project.selectedTrackId() : m_trackId) };
    return t && t->instrumentTrack() ? t : nullptr;
}

double PianoRoll::originTick(const Region &r) const noexcept
{
    return double(session.project.contentOrigin(r));
}

double PianoRoll::regionStartTick(const Region &r) const noexcept
{
    return session.project.tickAt(double(r.position));
}

double PianoRoll::regionEndTick(const Region &r) const noexcept
{
    return session.project.tickAt(double(r.end()));
}

bool PianoRoll::grooveView() const noexcept
{
    const Track *t { track() };
    return t && session.project.matchesGroove(*t) && !groove().empty();
}

bool PianoRoll::grooveEdit() const noexcept
{
    return grooveView() && session.project.state().flexView;
}

const Project::Groove &PianoRoll::groove() const noexcept
{
    if (m_grooveDirty)
    {
        const Track *t { track() };
        m_groove = t && session.project.matchesGroove(*t) ? session.project.groove() : Project::Groove {};
        m_grooveDirty = false;
    }

    return m_groove;
}

double PianoRoll::noteStart(const Region &r, const Note &n) const noexcept
{
    const Track *t { track() };
    return originTick(r) + double(t ? session.project.grooveTime(*t, r, n, groove()).start : n.start);
}

int64_t PianoRoll::noteLength(const Region &r, const Note &n) const noexcept
{
    const Track *t { track() };
    return t ? session.project.grooveTime(*t, r, n, groove()).length : n.length;
}

void PianoRoll::placeNote(const Region &r, Note &n, const Note &pressed, double start, int64_t length) noexcept
{
    const Track *t { track() };
    const Project::NoteTime time { int64_t(std::llround(start - originTick(r))), length };

    if (t)
        session.project.placeNote(*t, r, n, pressed, time, groove(), grooveEdit());
    else
    {
        n.start = std::max<int64_t>(0, time.start);
        n.length = std::max<int64_t>(1, length);
    }
}

bool PianoRoll::hasGrooveEdits() const noexcept
{
    if (!grooveView())
        return false;

    const bool selectedOnly { hasSelectedNotes() };

    for (const uint64_t id : m_regions)
        if (const Region *r { const_cast<Project&>(session.project).findRegion(id) })
            for (const Note &n : r->notes)
                if ((!selectedOnly || n.selected) && (n.grooveShift || n.grooveExtend))
                    return true;

    return false;
}

void PianoRoll::resetGrooveTiming() noexcept
{
    if (!hasGrooveEdits())
        return;

    Project &p { session.project };
    const bool selectedOnly { hasSelectedNotes() };
    p.pushUndo();

    for (const uint64_t id : m_regions)
        if (Region *r { p.findRegion(id) })
            for (Note &n : r->notes)
                if (!selectedOnly || n.selected)
                    n.grooveShift = n.grooveExtend = 0;

    p.commitNotes();
}

int64_t PianoRoll::gridStep() const noexcept
{
    const auto &st { session.project.state() };
    const int64_t beat { Ppq * 4 / std::max(1, st.sigDen) };
    const double pxPerBeat { double(beat) * pxPerTick };

    if (pxPerBeat / 8.0 >= 18.0)
        return beat / 8;

    if (pxPerBeat / 4.0 >= 12.0)
        return beat / 4;

    if (pxPerBeat / 2.0 >= 12.0)
        return beat / 2;

    if (pxPerBeat >= 10.0)
        return beat;

    return beat * st.sigNum;
}

int64_t PianoRoll::snap(double tick, bool floor) const noexcept
{
    if (!session.snap || Canvas::Ctrl())
        return int64_t(floor ? std::floor(tick) : std::llround(tick));

    // From the start of the bar it's in (bars where the time map puts them)
    const TimeMap &map { session.project.timeMap() };
    const int64_t bar { map.barAt(tick) };
    const double start { double(map.barTick(bar)) }, end { double(map.barTick(bar + 1)) };
    const double step { double(gridStep()) };

    if (step >= end - start)
        return int64_t(floor || tick - start < end - tick ? start : end);

    const double at { start + (floor ? std::floor((tick - start) / step) : std::round((tick - start) / step)) * step };
    return int64_t(std::llround(std::min(at, end)));
}

void PianoRoll::setScroll(double x, double y) noexcept
{
    const double height { double(m_grid.size().height()) };
    scrollX = std::max(0.0, x);
    scrollY = std::clamp(y, 0.0, std::max(0.0, 128.0 * rowHeight - height));
    redrawAll();
    m_playheadX = -1e9;
    updatePlayhead();
}

void PianoRoll::setZoom(double px, double anchorX) noexcept
{
    const double tick { xToTick(anchorX) };
    pxPerTick = std::clamp(px, 4.0 / double(Ppq), 1600.0 / double(Ppq));
    setScroll(tick * pxPerTick - anchorX, scrollY);
}

void PianoRoll::reveal() noexcept
{
    const float height { m_grid.size().height() };

    if (height <= 0.f)
    {
        m_revealPending = true;
        return;
    }

    m_revealPending = false;
    double startTick { -1.0 };
    int lo { 128 }, hi { -1 };

    for (const uint64_t id : m_regions)
        if (const Region *r { session.project.findRegion(id) })
        {
            startTick = startTick < 0.0 ? regionStartTick(*r) : std::min(startTick, regionStartTick(*r));
            for (const Note &n : r->notes)
                if (noteStart(*r, n) >= regionStartTick(*r) - 0.5)
                {
                    lo = std::min(lo, int(n.pitch));
                    hi = std::max(hi, int(n.pitch));
                }
        }

    const double middle { hi >= 0 ? (lo + hi) * 0.5 : 60.0 };
    const double x { startTick >= 0.0 ? startTick * pxPerTick - 24.0 : scrollX };
    setScroll(x, (127.0 - middle + 0.5) * rowHeight - height * 0.5);
}

Region *PianoRoll::regionFor(double tick) noexcept
{
    Region *best {};

    for (const uint64_t id : m_regions)
        if (Region *r { session.project.findRegion(id) })
        {
            if (tick >= regionStartTick(*r) && tick < regionEndTick(*r))
                return r;

            if (regionStartTick(*r) <= tick && (!best || r->position > best->position))
                best = r;
        }

    return best;
}

void PianoRoll::fitRegions() noexcept
{
    Project &p { session.project };
    for (const uint64_t id : m_regions)
        if (Region *r { p.findRegion(id) })
        {
            int64_t last { 0 };

            for (const Note &n : r->notes)
                last = std::max(last, p.contentFrame(*r, int64_t(std::llround(noteStart(*r, n) - originTick(*r))) + noteLength(*r, n)) - r->offset);

            // Up to the end of the bar where its last note ends
            if (last > r->length)
            {
                const int64_t lastBar { p.barAtFrame(r->position + last - 1) };
                const int64_t end { p.barFrame(lastBar + 1) };
                r->length = std::max(r->length, end - r->position);
                r->loop = false;
                r->loopSpan = 0;
                p.changed(Project::Regions);
            }
        }
}

void PianoRoll::updateRegions() noexcept
{
    Project &p { session.project };
    std::vector<uint64_t> ids;

    // Not linked: the regions shown stay (those still there)
    if (!m_link)
    {
        const Track *t { track() };

        for (const uint64_t id : m_regions)
            if (t && std::ranges::any_of(t->regions, [id](const Region &r){ return r.id == id && r.midi && !r.drummer; }))
                ids.push_back(id);

        const bool changed { ids != m_regions };
        m_regions = std::move(ids);
        applyKeysWidth();

        if (changed)
            m_inspector.redraw();

        return;
    }

    m_trackId = p.selectedTrackId();

    if (const Track *t { track() })
    {
        // The track's selected MIDI regions, or all of them if none is selected
        // Drummer regions aren't edited here (their notes are generated: Convert to MIDI first)
        for (const Region &r : t->regions)
            if (r.midi && !r.drummer && r.selected)
                ids.push_back(r.id);

        if (ids.empty())
            for (const Region &r : t->regions)
                if (r.midi && !r.drummer)
                    ids.push_back(r.id);
    }

    const bool changed { ids != m_regions };
    m_regions = std::move(ids);
    applyKeysWidth();

    if (changed)
    {
        // Shown again where they are (not while editing them: what's dragged stays under the pointer)
        if (!m_regions.empty())
            reveal();

        m_inspector.redraw();
    }

    (void)p;
}

void PianoRoll::applyKeysWidth() noexcept
{
    const float width { HasKeyNames(*this) ? PianoKeys::NamesWidth : PianoKeys::Width };

    if (m_keysColumn.layout().width().value != width)
        m_keysColumn.layout().setWidth(width);
}

bool PianoRoll::hasSelectedNotes() const noexcept
{
    for (const uint64_t id : m_regions)
        if (const Region *r { const_cast<Project&>(session.project).findRegion(id) })
            for (const Note &n : r->notes)
                if (n.selected)
                    return true;

    return false;
}

int PianoRoll::selectedVelocity() const noexcept
{
    int sum { 0 }, count { 0 };

    for (const uint64_t id : m_regions)
        if (const Region *r { const_cast<Project&>(session.project).findRegion(id) })
            for (const Note &n : r->notes)
                if (n.selected)
                {
                    sum += n.velocity;
                    count++;
                }

    return count ? int(std::lround(double(sum) / count)) : -1;
}

void PianoRoll::selectAll() noexcept
{
    for (const uint64_t id : m_regions)
        if (Region *r { session.project.findRegion(id) })
            for (Note &n : r->notes)
                n.selected = true;

    session.project.commitNotes(true);
}

void PianoRoll::deleteSelected() noexcept
{
    if (!hasSelectedNotes())
        return;

    Project &p { session.project };
    p.pushUndo();

    for (const uint64_t id : m_regions)
        if (Region *r { p.findRegion(id) })
            std::erase_if(r->notes, [](const Note &n){ return n.selected; });

    p.commitNotes();
}

void PianoRoll::transpose(int semitones) noexcept
{
    if (!hasSelectedNotes())
        return;

    Project &p { session.project };
    int lo { 127 }, hi { 0 };

    for (const uint64_t id : m_regions)
        if (const Region *r { p.findRegion(id) })
            for (const Note &n : r->notes)
                if (n.selected)
                {
                    lo = std::min(lo, int(n.pitch));
                    hi = std::max(hi, int(n.pitch));
                }

    // All of them move by as much, inside the keyboard
    semitones = std::clamp(semitones, -lo, 127 - hi);

    if (semitones == 0)
        return;

    p.pushUndo();

    for (const uint64_t id : m_regions)
        if (Region *r { p.findRegion(id) })
            for (Note &n : r->notes)
                if (n.selected)
                    n.pitch = uint8_t(int(n.pitch) + semitones);

    p.commitNotes();
}

void PianoRoll::quantizeNotes() noexcept
{
    if (quantize <= 0 || m_regions.empty())
        return;

    Project &p { session.project };
    const bool selectedOnly { hasSelectedNotes() };
    p.pushUndo();
    const double q { double(quantize) };

    for (const uint64_t id : m_regions)
        if (Region *r { p.findRegion(id) })
        {
            const double origin { originTick(*r) };

            for (Note &n : r->notes)
            {
                if (selectedOnly && !n.selected)
                    continue;

                // To the closest note value; every second one later with swing; as far as Strength says
                const double at { noteStart(*r, n) };
                const double index { std::round(at / q) };
                double target { index * q };

                if (std::fmod(std::abs(index), 2.0) == 1.0)
                    target += (double(swing) - 50.0) / 100.0 * q;

                const double moved { std::max(origin, at + (target - at) * double(strength) / 100.0) };
                placeNote(*r, n, Note { n }, moved, noteLength(*r, n));
            }
        }

    p.commitNotes();
}

void PianoRoll::copyNotes() noexcept
{
    m_clipboard.clear();
    int64_t first { INT64_MAX };

    for (const uint64_t id : m_regions)
        if (const Region *r { session.project.findRegion(id) })
            for (const Note &n : r->notes)
                if (n.selected)
                {
                    // As shown: where it plays
                    const int64_t at { int64_t(std::llround(noteStart(*r, n))) };
                    first = std::min(first, at);
                    Note copy { n };
                    copy.length = noteLength(*r, n);
                    copy.grooveShift = copy.grooveExtend = 0;
                    m_clipboard.emplace_back(at, copy);
                }

    for (auto &[at, n] : m_clipboard)
        at -= first;
}

void PianoRoll::cutNotes() noexcept
{
    copyNotes();
    deleteSelected();
}

void PianoRoll::pasteNotes() noexcept
{
    if (m_clipboard.empty() || m_regions.empty())
        return;

    // At the playhead, in the region there (or the last one before it, or the first one)
    Project &p { session.project };
    const double tick { p.tickAt(double(session.playhead())) };
    Region *r { regionFor(tick) };

    if (!r)
        r = p.findRegion(m_regions.front());

    if (!r)
        return;

    const uint64_t regionId { r->id };
    p.pushUndo();

    for (const uint64_t id : m_regions)
        if (Region *other { p.findRegion(id) })
            for (Note &n : other->notes)
                n.selected = false;

    r = p.findRegion(regionId);
    const double origin { originTick(*r) };
    const double at { std::max(tick, regionStartTick(*r)) };

    for (const auto &[offset, note] : m_clipboard)
    {
        Note n { note };
        n.start = std::max<int64_t>(0, int64_t(std::llround(at + double(offset) - origin)));
        n.selected = true;

        if (grooveEdit())
            placeNote(*r, n, Note { n }, at + double(offset), n.length);

        r->notes.push_back(n);
    }

    fitRegions();
    p.commitNotes();
}

std::string PianoRoll::formatPosition(double tick, bool length) const
{
    const Project &p { session.project };
    return length ? p.lengthText(std::max<int64_t>(0, int64_t(std::llround(tick)))) : p.positionText(std::max(0.0, tick));
}

void PianoRoll::setPointerInfo(int pitch, double tick) noexcept
{
    if (pitch == m_infoPitch && tick == m_infoTick)
        return;

    m_infoPitch = pitch;
    m_infoTick = tick;
    updateBar();
}

void PianoRoll::updateBar() noexcept
{
    std::string text;

    if (m_infoPitch >= 0 && m_infoPitch <= 127)
        text = NoteName(m_infoPitch);

    if (m_infoTick >= 0.0)
        text += (text.empty() ? "" : "     ") + formatPosition(m_infoTick);

    m_info.setText(text);
}

void PianoRoll::setTab(Tab tab) noexcept
{
    m_tab.setOn(tab == Tab::PianoRoll);
    m_tempoTab.setOn(tab == Tab::SmartTempo);
    m_drummerTab.setOn(tab == Tab::Drummer);

    if (m_tabShown == tab)
        return;

    m_tabShown = tab;
    m_body.setVisible(tab == Tab::PianoRoll);
    m_smartTempo.setVisible(tab == Tab::SmartTempo);
    m_drummer.setVisible(tab == Tab::Drummer);
    m_drummer.redraw();
    m_info.setVisible(tab == Tab::PianoRoll);
    m_catch.setVisible(tab == Tab::PianoRoll);
    m_smartTempo.updateRegion();
    updateFlexButton();
    m_smartTempo.redraw();
}

void PianoRoll::updateFlexButton() noexcept
{
    m_flex.setVisible(m_tabShown == Tab::PianoRoll && grooveView());
    m_flex.setOn(session.project.flexView());
}

void PianoRoll::redrawAll() noexcept
{
    m_inspector.redraw();
    m_keys.redraw();
    m_ruler.redraw();
    m_grid.redraw();
}

void PianoRoll::updatePlayhead() noexcept
{
    if (!visible())
        return;

    // Asked to show the regions while it had no size yet (hidden, or not laid out)
    if (m_revealPending && m_grid.size().height() > 0.f)
    {
        reveal();
        return;
    }

    const double width { double(m_right.worldRect().width()) };
    double x { tickToX(session.project.tickAt(double(session.playhead()))) };

    // Catch: while playing, the view turns the page when the playhead reaches its right end; moved
    // out of view, the view goes to it
    const int64_t at { session.playhead() };
    const bool moved { std::exchange(m_caughtAt, at) != at };

    if (session.catchEditor && (session.playing() || moved) && width > 100.0 && (x > width - 24.0 || x < 0.0) && !m_regions.empty())
    {
        setScroll(scrollX + x - 24.0, scrollY);
        return;
    }

    x = std::round(x);

    if (x == m_playheadX)
        return;

    m_playheadX = x;
    const bool shown { x >= 0.0 && x <= width };
    m_playhead.setVisible(shown);

    if (shown)
        m_playhead.layout().setPosition(YGEdgeLeft, float(x));
}

void PianoRoll::layoutEvent(const CZLayoutEvent &e)
{
    AKContainer::layoutEvent(e);

    if (m_revealPending && m_grid.size().height() > 0.f)
        reveal();
    else
        setScroll(scrollX, scrollY);
}

void PianoRoll::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    AKContainer::pointerScrollEvent(e);
    const bool wheel { e.source == CZPointerScrollEvent::Wheel || e.source == CZPointerScrollEvent::WheelLegacy };
    const bool finger { e.source == CZPointerScrollEvent::Finger };
    const double speed { wheel ? 4.0 : finger ? double(AKTheme::ScrollKineticSpeed) : 1.0 };
    const double dx { e.hasX ? double(e.axes.x()) * speed : 0.0 }, dy { e.hasY ? double(e.axes.y()) * speed : 0.0 };

    if (m_tabShown == Tab::SmartTempo)
    {
        m_smartTempo.scroll(dx, dy, Canvas::Ctrl());
        return;
    }

    if (m_tabShown == Tab::Drummer)
        return; // It scrolls itself
    const double pointerX { double(AKApp::Get()->pointer().pos().x() - SkIntToScalar(m_grid.worldRect().x())) };

    // Control: zoom in time around the pointer. Option: taller or shorter rows
    if (Canvas::Ctrl())
    {
        if (dy != 0.0)
            setZoom(pxPerTick * std::exp(-dy * 0.01), std::max(0.0, pointerX));

        return;
    }

    if (Canvas::Alt())
    {
        if (dy != 0.0)
        {
            const double pointerY { double(AKApp::Get()->pointer().pos().y() - SkIntToScalar(m_grid.worldRect().y())) };
            const double pitch { (pointerY + scrollY) / rowHeight };
            rowHeight = float(std::clamp(double(rowHeight) * std::exp(-dy * 0.01), 6.0, 40.0));
            setScroll(scrollX, pitch * rowHeight - pointerY);
        }

        return;
    }

    // Scrolled along the timeline by hand while playing: the view stops following the playhead
    if (session.playing() && (dx != 0.0 || (wheel && Canvas::Shift() && dy != 0.0)))
        session.setCatch(true, false);

    if (wheel && Canvas::Shift() && !e.hasX)
    {
        setScroll(scrollX + dy, scrollY);
        return;
    }

    setScroll(scrollX + dx, scrollY + dy);
}

}
