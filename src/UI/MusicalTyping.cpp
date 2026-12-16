#include <UI/MusicalTyping.h>
#include <UI/QuickHelp.h>
#include <CZ/Core/Events/CZCloseEvent.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/skia/core/SkRRect.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>

using namespace CZ;
using namespace LV::Theme;

namespace LV
{

static constexpr SkColor Background   { 0xFF2B2B2B };
static constexpr SkColor SustainGreen { 0xFF1E8A3C };
static constexpr SkColor OctaveGold   { 0xFFC2950F };
static constexpr SkColor VelocityRust { 0xFFCC6611 };
static constexpr SkColor BendBlue     { 0xFF2C6FB8 };
static constexpr SkColor ModPurple    { 0xFF7A4FB5 };
static constexpr SkColor Pressed      { 0xFF3C8CE7 };
static constexpr SkColor RangeBlue    { 0xFF2F7BEA };

/// Logic's layout: the middle row plays the white keys, the row above the black ones.
struct TypingKey { uint32_t code; int offset; };
static constexpr TypingKey Keys[] {
    { KEY_A, 0 }, { KEY_W, 1 }, { KEY_S, 2 }, { KEY_E, 3 }, { KEY_D, 4 }, { KEY_F, 5 }, { KEY_T, 6 }, { KEY_G, 7 },
    { KEY_Y, 8 }, { KEY_H, 9 }, { KEY_U, 10 }, { KEY_J, 11 }, { KEY_K, 12 }, { KEY_O, 13 }, { KEY_L, 14 }, { KEY_P, 15 },
    { KEY_SEMICOLON, 16 }, { KEY_APOSTROPHE, 17 } };

static constexpr uint32_t WheelCodes[] { KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8 };

// Musical Typing's layout
static constexpr float WhiteWidth { 44.f }, WhiteGap { 3.f }, WhiteHeight { 128.f }, BlackWidth { 32.f }, BlackHeight { 76.f };
static constexpr float PianoLeft { 132.f }, PianoTop { 80.f }, WheelTop { 42.f }, WheelSize { 32.f }, WheelHeight { 26.f };

// The Keyboard's
static constexpr float KeyboardTop { 46.f }, KeyboardSide { 34.f }, MinWhite { 22.f };

static int WhitesBelow(int note) noexcept
{
    int whites { 0 };

    for (int n = 0; n < note; n++)
        whites += !BlackKey(n);

    return whites;
}

TypingView::TypingView(Session &session, AKNode *parent) noexcept : AKCanvas(parent), m_session(session)
{
    layout().setFlex(1.f);
    QuickHelp::Set(this, "Musical Typing", "Plays the selected software instrument track (and records it while recording), as a MIDI keyboard would. "
                                           "The buttons at the top left switch between the on screen Keyboard (click the keys: lower on a key plays it louder) "
                                           "and Musical Typing: A to ' are white keys, W E T Y U O P black ones; Z and X change the octave, C and V the velocity; "
                                           "1 and 2 bend the pitch while held, 3 to 8 set the modulation; Tab holds the notes (sustain). "
                                           "Drag the blue rectangle, or click the overview, to change the range.");
}

/* ----------------------------------------------- Range ----------------------------------------- */

int TypingView::keyboardOctaves() const noexcept
{
    const float width { size().width() - KeyboardSide * 2.f };
    return std::clamp(int((width / MinWhite - 1.f) / 7.f), 1, 10);
}

int TypingView::rangeLow() const noexcept
{
    return m_mode == Mode::Typing ? baseNote() : m_keyboardLow;
}

int TypingView::rangeHigh() const noexcept
{
    return std::min(127, m_mode == Mode::Typing ? baseNote() + 17 : m_keyboardLow + keyboardOctaves() * 12);
}

void TypingView::setRangeLow(int note) noexcept
{
    const int c { std::max(0, note) / 12 * 12 };

    if (m_mode == Mode::Typing)
        octave = std::clamp(c / 12 - 2, -2, 7);
    else
        m_keyboardLow = std::clamp(c, 0, (127 - keyboardOctaves() * 12) / 12 * 12);

    redraw();
}

SkRect TypingView::strip() const noexcept
{
    return SkRect::MakeXYWH(std::round(size().width() * 0.5f - 175.f), 10.f, 350.f, 20.f);
}

SkRect TypingView::modeButton(Mode mode) const noexcept
{
    return SkRect::MakeXYWH(mode == Mode::Keyboard ? 12.f : 44.f, 8.f, 32.f, 24.f);
}

SkRect TypingView::wheelKey(int index) const noexcept
{
    // 1 2 (pitch bend), then 3 … 8 (modulation) after a gap
    const float x { index < 2 ? PianoLeft + float(index) * (WheelSize + 4.f) : PianoLeft + 2.f * (WheelSize + 4.f) + 96.f + float(index - 2) * (WheelSize + 4.f) };
    return SkRect::MakeXYWH(x, WheelTop, WheelSize, WheelHeight);
}

/* ------------------------------------------------ Keys ----------------------------------------- */

std::vector<TypingView::KeyRect> TypingView::keyRects() const
{
    std::vector<KeyRect> keys;

    if (m_mode == Mode::Typing)
    {
        static const char *WhiteLabels[] { "A", "S", "D", "F", "G", "H", "J", "K", "L", ";", "'" };
        static constexpr int WhiteOffsets[] { 0, 2, 4, 5, 7, 9, 11, 12, 14, 16, 17 };
        static const std::pair<int, const char*> Blacks[] { { 1, "W" }, { 3, "E" }, { 6, "T" }, { 8, "Y" }, { 10, "U" }, { 13, "O" }, { 15, "P" } };

        for (int i = 0; i < 11; i++)
            keys.push_back({ SkRect::MakeXYWH(PianoLeft + float(i) * (WhiteWidth + WhiteGap), PianoTop, WhiteWidth, WhiteHeight),
                             baseNote() + WhiteOffsets[i], false, WhiteLabels[i] });

        for (const auto &[offset, label] : Blacks)
        {
            // Over the gap after the white key below it
            const int white { int(std::find(std::begin(WhiteOffsets), std::end(WhiteOffsets), offset - 1) - std::begin(WhiteOffsets)) };
            const float x { PianoLeft + float(white + 1) * (WhiteWidth + WhiteGap) - WhiteGap * 0.5f - BlackWidth * 0.5f };
            keys.push_back({ SkRect::MakeXYWH(x, PianoTop, BlackWidth, BlackHeight), baseNote() + offset, true, label });
        }

        return keys;
    }

    // The Keyboard: as many octaves as fit, from a C to a C
    const int low { rangeLow() }, high { rangeHigh() };
    const float left { KeyboardSide }, width { size().width() - KeyboardSide * 2.f };
    const float height { std::max(40.f, size().height() - KeyboardTop - 12.f) };
    const float whiteW { width / float(WhitesBelow(high + 1) - WhitesBelow(low)) };
    const float blackW { whiteW * 0.6f }, blackH { height * 0.62f };
    int white { 0 };

    for (int n = low; n <= high; n++)
        if (!BlackKey(n))
            keys.push_back({ SkRect::MakeXYWH(left + float(white++) * whiteW, KeyboardTop, whiteW - 1.5f, height), n, false, nullptr });

    white = 0;

    for (int n = low; n <= high; n++)
    {
        if (!BlackKey(n))
        {
            white++;
            continue;
        }

        keys.push_back({ SkRect::MakeXYWH(left + float(white) * whiteW - 0.75f - blackW * 0.5f, KeyboardTop, blackW, blackH), n, true, nullptr });
    }

    return keys;
}

const TypingView::KeyRect *TypingView::keyAt(SkPoint p, const std::vector<KeyRect> &keys) const noexcept
{
    // Black keys first: they're on top
    for (const bool black : { true, false })
        for (const KeyRect &k : keys)
            if (k.black == black && k.rect.contains(p.x(), p.y()))
                return &k;

    return nullptr;
}

/* ----------------------------------------------- Drawing --------------------------------------- */

void TypingView::draw(SkCanvas &c, const SkSize &s)
{
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), Background);
    setOpaque();

    // The modes: Keyboard (a piano) and Musical Typing (a key), as Logic's two buttons
    for (const Mode mode : { Mode::Keyboard, Mode::Typing })
    {
        const SkRect b { modeButton(mode) };
        const bool on { m_mode == mode };
        DrawPlate(c, b, on ? 0xFF6A6A6A : 0xFF464646, 5.f, mode == Mode::Typing, mode == Mode::Keyboard);
        const SkColor glyph { on ? SkColor(SK_ColorWHITE) : TextSecondary };

        if (mode == Mode::Keyboard)
        {
            const SkRect g { SkRect::MakeXYWH(b.centerX() - 9.f, b.centerY() - 6.f, 18.f, 12.f) };
            FillRRect(c, g, 1.5f, glyph);

            for (int i = 1; i < 4; i++)
                FillRect(c, SkRect::MakeXYWH(g.left() + float(i) * 4.5f - 0.5f, g.top(), 1.f, g.height()), on ? 0xFF6A6A6A : 0xFF464646);

            for (const float x : { 4.5f, 9.f, 13.5f })
                FillRect(c, SkRect::MakeXYWH(g.left() + x - 1.5f, g.top(), 3.f, 7.f), on ? 0xFF6A6A6A : 0xFF464646);
        }
        else
        {
            SkPaint key;
            key.setAntiAlias(true);
            key.setStyle(SkPaint::kStroke_Style);
            key.setStrokeWidth(1.3f);
            key.setColor(glyph);
            c.drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(b.centerX() - 7.5f, b.centerY() - 7.5f, 15.f, 15.f), 3.f, 3.f), key);
            DrawText(c, "A", b.centerX(), b.centerY() + 4.f, Font(10.f, Weight::Semibold), glyph, Align::Center);
        }
    }

    // The range played, on a whole piano
    const SkRect st { strip() };
    FillRRect(c, st.makeOutset(3.f, 3.f), 5.f, 0xFF1F1F1F);
    const float whiteW { st.width() / 75.f };
    const int low { rangeLow() }, high { rangeHigh() };
    int white { 0 };

    for (int n = 0; n < 128; n++)
        if (!BlackKey(n))
        {
            const bool inRange { n >= low && n <= high };
            FillRect(c, SkRect::MakeXYWH(st.left() + float(white) * whiteW, st.top(), whiteW - 0.6f, st.height()), inRange ? 0xFF8EC2FF : 0xFFE4E4E4);
            white++;
        }

    white = 0;

    for (int n = 0; n < 128; n++)
    {
        if (!BlackKey(n))
        {
            white++;
            continue;
        }

        const bool inRange { n >= low && n <= high };
        FillRect(c, SkRect::MakeXYWH(st.left() + float(white) * whiteW - whiteW * 0.32f, st.top(), whiteW * 0.64f, st.height() * 0.6f), inRange ? 0xFF1E5CB0 : 0xFF202020);
    }

    SkPaint frame;
    frame.setAntiAlias(true);
    frame.setStyle(SkPaint::kStroke_Style);
    frame.setStrokeWidth(1.5f);
    frame.setColor(RangeBlue);
    c.drawRect(SkRect::MakeXYWH(st.left() + float(WhitesBelow(low)) * whiteW, st.top() - 1.f, whiteW * float(WhitesBelow(high + 1) - WhitesBelow(low)), st.height() + 2.f), frame);

    if (m_mode == Mode::Typing)
        drawTyping(c, s);
    else
        drawKeyboard(c, s);
}

void TypingView::drawTyping(SkCanvas &c, const SkSize &s)
{
    const SkFont letter { Font(14.f, Weight::Medium) }, small { Font(12.f) }, caption { Font(12.f, Weight::Medium) };
    const std::bitset<128> live { m_session.liveKeys() | m_down };
    const SkRect st { strip() };
    DrawText(c, "‹", st.left() - 18.f, st.centerY() + 6.f, Font(20.f), TextSecondary, Align::Center);
    DrawText(c, "›", st.right() + 18.f, st.centerY() + 6.f, Font(20.f), TextSecondary, Align::Center);

    // Pitch bend (1 2) and modulation (3 … 8)
    DrawText(c, "pitch bend", PianoLeft - 10.f, CenterBaseline(small, WheelTop, WheelHeight), small, TextSecondary, Align::Right);
    DrawText(c, "modulation", wheelKey(2).left() - 10.f, CenterBaseline(small, WheelTop, WheelHeight), small, TextSecondary, Align::Right);

    for (int i = 0; i < 8; i++)
    {
        const SkRect k { wheelKey(i) };
        const bool on { i < 2 ? m_bend == (i == 0 ? -1 : 1) : (i == 2 ? m_modulation == 0 : m_modulation == (i - 2) * 127 / 5) };
        const SkColor color { i < 2 ? BendBlue : ModPurple };
        FillRRect(c, k, 5.f, on ? Mix(0xFFFFFFFF, color, 0.35f) : color);
        DrawText(c, std::to_string(i + 1), k.left() + 7.f, k.bottom() - 7.f, Font(12.f, Weight::Medium), Text);
        const char *sign { i == 0 ? "−" : i == 1 ? "+" : i == 2 ? "off" : nullptr };

        if (sign)
            DrawText(c, sign, k.right() - 5.f, k.top() + 11.f, Font(9.f), Text, Align::Right);
    }

    // Sustain (Tab)
    const SkRect sustain { SkRect::MakeXYWH(20.f, PianoTop + 6.f, 96.f, 56.f) };
    FillRRect(c, sustain, 7.f, m_sustain ? Mix(0xFFFFFFFF, SustainGreen, 0.25f) : SustainGreen);
    DrawText(c, "sustain", sustain.right() - 10.f, sustain.top() + 20.f, small, Text, Align::Right);
    DrawText(c, "tab", sustain.left() + 10.f, sustain.bottom() - 10.f, letter, 0xFF0E4A20);

    // The piano: white keys, then the black ones over them
    for (const KeyRect &k : keyRects())
    {
        const bool down { k.note <= 127 && live.test(size_t(k.note)) };
        SkColor fill { k.black ? 0xFF050505 : 0xFFF5F5F5 };

        if (down)
            fill = k.black ? Mix(Pressed, 0xFF000000, 0.75f) : Pressed;

        if (k.black)
            FillRRect(c, k.rect.makeOutset(2.f, 0.f), 6.f, Background);

        FillRRect(c, k.rect, 6.f, fill);
        const SkColor text { k.black || down ? SK_ColorWHITE : 0xFF1A1A1A };
        DrawText(c, k.label, k.rect.left() + (k.black ? k.rect.width() * 0.5f : 12.f), k.rect.bottom() - 12.f, letter, text, k.black ? Align::Center : Align::Left);

        // C keys say which one they are
        if (!k.black && k.note % 12 == 0 && k.note <= 127)
            DrawText(c, NoteName(k.note), k.rect.right() - 6.f, k.rect.top() + 16.f, Font(10.f), down ? SK_ColorWHITE : 0xFF8A8A8A, Align::Right);
    }

    // Octave and velocity, with their keys
    const float y { PianoTop + WhiteHeight + 14.f };
    DrawText(c, "Octave:", PianoLeft - 12.f, y + 22.f, caption, TextSecondary, Align::Right);
    DrawText(c, NoteName(baseNote()), PianoLeft - 4.f, y + 22.f, caption, Text);
    const char *labels[] { "Z", "X", "C", "V" };
    const char *signs[] { "−", "+", "−", "+" };

    for (int i = 0; i < 4; i++)
    {
        const SkRect k { SkRect::MakeXYWH(PianoLeft + 32.f + float(i) * 46.f, y, 42.f, 36.f) };
        FillRRect(c, k, 6.f, i < 2 ? OctaveGold : VelocityRust);
        DrawText(c, signs[i], k.right() - 8.f, k.top() + 14.f, small, Text, Align::Right);
        DrawText(c, labels[i], k.left() + 8.f, k.bottom() - 7.f, letter, Text);
    }

    DrawText(c, "Velocity:", PianoLeft + 32.f + 4.f * 46.f + 18.f, y + 22.f, caption, TextSecondary);
    DrawText(c, std::to_string(velocity), PianoLeft + 32.f + 4.f * 46.f + 84.f, y + 22.f, caption, Text);

    if (!m_session.project.selectedInstrumentTrack())
        DrawText(c, "Select a software instrument track to play it", s.width() - 16.f, y + 22.f, small, TextTertiary, Align::Right);
}

void TypingView::drawKeyboard(SkCanvas &c, const SkSize &s)
{
    const std::bitset<128> live { m_session.liveKeys() | m_down };
    const auto keys { keyRects() };

    if (keys.empty())
        return;

    // The triangles that move the range an octave
    const float midY { keys.front().rect.centerY() };

    for (const bool right : { false, true })
    {
        const float x { right ? s.width() - KeyboardSide * 0.5f : KeyboardSide * 0.5f };
        const bool can { right ? rangeHigh() < 127 - 11 : rangeLow() > 0 };
        SkPath triangle;
        triangle.moveTo(x + (right ? 5.f : -5.f), midY);
        triangle.lineTo(x + (right ? -4.f : 4.f), midY - 7.f);
        triangle.lineTo(x + (right ? -4.f : 4.f), midY + 7.f);
        triangle.close();
        SkPaint p;
        p.setAntiAlias(true);
        p.setColor(can ? TextSecondary : GlyphDisabled);
        c.drawPath(triangle, p);
    }

    for (const KeyRect &k : keys)
    {
        const bool down { live.test(size_t(k.note)) };
        SkColor fill { k.black ? 0xFF0A0A0A : 0xFFF2F2F2 };

        if (down)
            fill = k.black ? Mix(Pressed, 0xFF000000, 0.75f) : Pressed;

        const SkRRect rr { SkRRect::MakeRectXY(k.rect, 3.f, 3.f) };
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setColor(fill);
        c.drawRRect(rr, paint);

        if (!k.black && k.note % 12 == 0)
            DrawText(c, NoteName(k.note), k.rect.centerX(), k.rect.bottom() - 8.f, Font(std::min(10.f, k.rect.width() * 0.42f)),
                     down ? SK_ColorWHITE : 0xFF8A8A8A, Align::Center);
    }

    if (!m_session.project.selectedInstrumentTrack())
        DrawText(c, "Select a software instrument track to play it", s.width() - 12.f, 24.f, Font(11.f), TextTertiary, Align::Right);
}

/* -------------------------------------------- Playing ------------------------------------------ */

void TypingView::noteOn(int note, int vel) noexcept
{
    if (note < 0 || note > 127)
        return;

    if (m_down.test(size_t(note)))
        m_session.sendMidi(0x80, uint8_t(note), 0);

    m_down.set(size_t(note));
    m_session.sendMidi(0x90, uint8_t(note), uint8_t(std::clamp(vel, 1, 127)));
    redraw();
}

void TypingView::noteOff(int note) noexcept
{
    if (note < 0 || note > 127 || !m_down.test(size_t(note)))
        return;

    // The sustain (Tab or a pedal) is the engine's: it holds what's let go
    m_down.reset(size_t(note));
    m_session.sendMidi(0x80, uint8_t(note), 0);
    redraw();
}

void TypingView::setSustain(bool on) noexcept
{
    if (m_sustain == on)
        return;

    m_sustain = on;
    m_session.sendMidi(0xB0, 64, on ? 127 : 0);
    redraw();
}

void TypingView::setBend(int bend) noexcept
{
    if (m_bend == bend)
        return;

    m_bend = bend;
    const int value { bend < 0 ? 0 : bend > 0 ? 16383 : 8192 };
    m_session.sendMidi(0xE0, uint8_t(value & 0x7F), uint8_t(value >> 7));
    redraw();
}

void TypingView::setModulation(int value) noexcept
{
    value = std::clamp(value, 0, 127);

    if (m_modulation == value)
        return;

    m_modulation = value;
    m_session.sendMidi(0xB0, 1, uint8_t(value));
    redraw();
}

void TypingView::playClicked(int note, float y, const SkRect &key) noexcept
{
    // The Keyboard: lower on a key, louder (as in Logic). Musical Typing: its velocity
    int vel { velocity };

    if (m_mode == Mode::Keyboard)
        vel = std::clamp(int(std::lround(16.f + 111.f * (y - key.top()) / std::max(1.f, key.height()))), 1, 127);

    m_clicked = note;
    noteOn(note, vel);
}

bool TypingView::key(uint32_t code, bool pressed) noexcept
{
    // Shortcuts with ⌃ or Option aren't Musical Typing's
    if (pressed && (Ctrl() || Alt()))
        return false;

    if (code == KEY_TAB)
    {
        setSustain(pressed);
        return true;
    }

    // 1 and 2 bend while held; 3 … 8 set the modulation
    for (int i = 0; i < 8; i++)
        if (WheelCodes[i] == code)
        {
            if (i < 2)
            {
                const int bend { i == 0 ? -1 : 1 };

                if (pressed)
                    setBend(bend);
                else if (m_bend == bend)
                    setBend(0);
            }
            else if (pressed)
                setModulation((i - 2) * 127 / 5);

            return true;
        }

    for (const TypingKey &k : Keys)
        if (k.code == code)
        {
            if (pressed)
            {
                // The keyboard repeats held keys: only the first press plays
                if (m_held.contains(code))
                    return true;

                const int note { baseNote() + k.offset };
                m_held[code] = note;
                noteOn(note, velocity);
            }
            else if (const auto it { m_held.find(code) }; it != m_held.end())
            {
                noteOff(it->second);
                m_held.erase(it);
            }

            return true;
        }

    if (!pressed)
        return code == KEY_Z || code == KEY_X || code == KEY_C || code == KEY_V;

    switch (code)
    {
    case KEY_Z: octave = std::max(-2, octave - 1); break;
    case KEY_X: octave = std::min(7, octave + 1); break;
    case KEY_C: velocity = std::max(1, velocity - 12); break;
    case KEY_V: velocity = std::min(127, velocity + 12); break;
    default: return false;
    }

    redraw();
    return true;
}

void TypingView::releaseAll() noexcept
{
    for (int n = 0; n < 128; n++)
        if (m_down.test(size_t(n)))
            noteOff(n);

    m_held.clear();
    m_clicked = -1;
    setSustain(false);
    setBend(0);
    setModulation(0);
    redraw();
}

void TypingView::setMode(Mode mode) noexcept
{
    if (m_mode == mode)
        return;

    if (m_clicked >= 0)
        noteOff(m_clicked);

    m_clicked = -1;
    m_mode = mode;
    redraw();
}

/* -------------------------------------------- Pointer ------------------------------------------ */

void TypingView::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    if (!e.pressed)
    {
        if (m_clicked >= 0)
            noteOff(m_clicked);
        else if (m_clicked == -2)
            setBend(0); // A pitch bend key clicked: back to the middle

        m_clicked = -1;
        m_draggingRange = false;
        grabPointer(false);
        return;
    }

    const SkPoint p { pointerPos() };
    const SkSize s { size() };
    const auto in = [&p](const SkRect &r){ return r.contains(p.x(), p.y()); };

    for (const Mode mode : { Mode::Keyboard, Mode::Typing })
        if (in(modeButton(mode)))
            return setMode(mode);

    // The overview: drag the range, or click elsewhere to move it there
    const SkRect st { strip() };
    const float whiteW { st.width() / 75.f };

    if (in(st.makeOutset(4.f, 4.f)))
    {
        const float whites { (p.x() - st.left()) / whiteW };
        const float lowWhites { float(WhitesBelow(rangeLow())) }, span { float(WhitesBelow(rangeHigh() + 1)) - lowWhites };

        if (whites >= lowWhites && whites <= lowWhites + span)
            m_rangeGrab = whites - lowWhites;
        else
        {
            m_rangeGrab = span * 0.5f;
            const int note { std::clamp(int(std::floor((whites - m_rangeGrab) / 7.f)) * 12, 0, 127) };
            setRangeLow(note);
        }

        m_draggingRange = true;
        grabPointer(true);
        return;
    }

    if (m_mode == Mode::Typing)
    {
        // The arrows beside the overview
        if (p.y() < st.bottom() + 4.f)
        {
            if (p.x() < st.left())
                octave = std::max(-2, octave - 1);
            else if (p.x() > st.right())
                octave = std::min(7, octave + 1);

            redraw();
            return;
        }

        if (in(SkRect::MakeXYWH(20.f, PianoTop + 6.f, 96.f, 56.f)))
            return setSustain(!m_sustain);

        for (int i = 0; i < 8; i++)
            if (in(wheelKey(i)))
            {
                if (i < 2)
                {
                    // Bent while the click lasts
                    setBend(i == 0 ? -1 : 1);
                    m_clicked = -2;
                    grabPointer(true);
                }
                else
                    setModulation((i - 2) * 127 / 5);

                return;
            }

        const float y { PianoTop + WhiteHeight + 14.f };

        for (int i = 0; i < 4; i++)
            if (in(SkRect::MakeXYWH(PianoLeft + 32.f + float(i) * 46.f, y, 42.f, 36.f)))
            {
                key(i == 0 ? KEY_Z : i == 1 ? KEY_X : i == 2 ? KEY_C : KEY_V, true);
                return;
            }
    }
    else if (p.x() < KeyboardSide || p.x() > s.width() - KeyboardSide)
    {
        // The triangles: an octave down or up
        setRangeLow(rangeLow() + (p.x() < KeyboardSide ? -12 : 12));
        return;
    }

    const auto keys { keyRects() };

    if (const KeyRect *k { keyAt(p, keys) })
    {
        playClicked(k->note, p.y(), k->rect);
        grabPointer(true);
    }
}

void TypingView::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKCanvas::pointerMoveEvent(e);
    const SkPoint p { pointerPos() };

    if (m_draggingRange)
    {
        const SkRect st { strip() };
        const float whites { (p.x() - st.left()) / (st.width() / 75.f) - m_rangeGrab };
        const int note { std::clamp(int(std::lround(whites / 7.f)) * 12, 0, 127) };

        if (note != rangeLow())
            setRangeLow(note);

        return;
    }

    if (m_clicked == -2)
        return; // A pitch bend key held with the pointer: until it's released

    if (m_clicked < 0)
        return;

    // A glissando: the key under the pointer plays
    const auto keys { keyRects() };
    const KeyRect *k { keyAt(p, keys) };

    if (!k || k->note == m_clicked)
        return;

    noteOff(m_clicked);
    playClicked(k->note, p.y(), k->rect);
}

/* ----------------------------------------- MusicalTyping --------------------------------------- */

MusicalTyping::MusicalTyping(Session &session) noexcept :
    ToolWindow("Musical Typing", 720, 340),
    m_view(session, &body)
{
    setMinSize(SkISize::Make(690, 330));
    setKeyboardFocusable(true);
    session.onLiveKeysChanged.subscribe(this, [this]{ m_view.redraw(); });
    session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Selection | Project::Structure))
            m_view.redraw();
    });
    onBeforeClose.subscribe(this, [this](const CZCloseEvent &){ m_view.releaseAll(); });

    // It has the keyboard whenever it's shown or activated (nothing in it would take it otherwise,
    // and keys only reach a window's focused node). Hidden or left: what it held is let go
    onMappedChanged.subscribe(this, [this]{
        if (mapped())
            setKeyboardFocus(true);
        else
            m_view.releaseAll();
    });
    onStatesChanged.subscribe(this, [this](const auto&){
        if (states().has(CZWinActivated))
            setKeyboardFocus(true);
        else
            m_view.releaseAll();
    });
}

bool MusicalTyping::key(uint32_t code, bool pressed) noexcept
{
    if (!mapped())
        return false;

    return m_view.key(code, pressed);
}

void MusicalTyping::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    ToolWindow::keyboardKeyEvent(e);

    // Its keys play (no shortcut runs with them); the others are the app's
    if (!key(e.code, e.isPressed) && onOtherKey)
        onOtherKey(e);
}

}
