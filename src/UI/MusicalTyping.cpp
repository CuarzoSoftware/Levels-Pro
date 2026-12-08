#include <UI/MusicalTyping.h>
#include <UI/QuickHelp.h>
#include <CZ/Core/Events/CZCloseEvent.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/skia/core/SkRRect.h>
#include <linux/input-event-codes.h>
#include <algorithm>

using namespace CZ;
using namespace LV::Theme;

namespace LV
{

static constexpr SkColor Background   { 0xFF2B2B2B };
static constexpr SkColor SustainGreen { 0xFF1E8A3C };
static constexpr SkColor OctaveGold   { 0xFFC2950F };
static constexpr SkColor VelocityRust { 0xFFCC6611 };
static constexpr SkColor Pressed      { 0xFF3C8CE7 };

/// Logic's layout: the middle row plays the white keys, the row above the black ones.
struct TypingKey { uint32_t code; int offset; };
static constexpr TypingKey Keys[] {
    { KEY_A, 0 }, { KEY_W, 1 }, { KEY_S, 2 }, { KEY_E, 3 }, { KEY_D, 4 }, { KEY_F, 5 }, { KEY_T, 6 }, { KEY_G, 7 },
    { KEY_Y, 8 }, { KEY_H, 9 }, { KEY_U, 10 }, { KEY_J, 11 }, { KEY_K, 12 }, { KEY_O, 13 }, { KEY_L, 14 }, { KEY_P, 15 },
    { KEY_SEMICOLON, 16 }, { KEY_APOSTROPHE, 17 } };

static constexpr float WhiteWidth { 44.f }, WhiteGap { 3.f }, WhiteHeight { 128.f }, BlackWidth { 32.f }, BlackHeight { 76.f };
static constexpr float PianoLeft { 132.f }, PianoTop { 52.f };

TypingView::TypingView(Session &session, AKNode *parent) noexcept : Canvas(parent), m_session(session)
{
    layout().setFlex(1.f);
    QuickHelp::Set(this, "Musical Typing", "Plays the selected software instrument track with the computer's keyboard: "
                                           "A to ' are white keys, W E T Y U O P black ones. Z and X change the octave, C and V the velocity; "
                                           "Tab holds the notes (sustain). The keys can be clicked too.");
}

std::vector<TypingView::KeyRect> TypingView::keyRects(const SkSize &) const
{
    static const char *WhiteLabels[] { "A", "S", "D", "F", "G", "H", "J", "K", "L", ";", "'" };
    static constexpr int WhiteOffsets[] { 0, 2, 4, 5, 7, 9, 11, 12, 14, 16, 17 };
    static const std::pair<int, const char*> Blacks[] { { 1, "W" }, { 3, "E" }, { 6, "T" }, { 8, "Y" }, { 10, "U" }, { 13, "O" }, { 15, "P" } };
    std::vector<KeyRect> keys;

    for (int i = 0; i < 11; i++)
        keys.push_back({ SkRect::MakeXYWH(PianoLeft + float(i) * (WhiteWidth + WhiteGap), PianoTop, WhiteWidth, WhiteHeight), WhiteOffsets[i], false, WhiteLabels[i] });

    for (const auto &[offset, label] : Blacks)
    {
        // Over the gap after the white key below it
        const int white { int(std::find(std::begin(WhiteOffsets), std::end(WhiteOffsets), offset - 1) - std::begin(WhiteOffsets)) };
        const float x { PianoLeft + float(white + 1) * (WhiteWidth + WhiteGap) - WhiteGap * 0.5f - BlackWidth * 0.5f };
        keys.push_back({ SkRect::MakeXYWH(x, PianoTop, BlackWidth, BlackHeight), offset, true, label });
    }

    return keys;
}

void TypingView::draw(SkCanvas &c, const SkSize &s)
{
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), Background);
    const auto &live { m_session.liveKeys() };
    const SkFont letter { Font(14.f, Weight::Medium) }, small { Font(12.f) }, caption { Font(12.f, Weight::Medium) };

    // The range played, on a whole piano
    const SkRect strip { SkRect::MakeXYWH(s.width() * 0.5f - 175.f, 12.f, 350.f, 22.f) };
    FillRRect(c, strip.makeOutset(3.f, 3.f), 5.f, 0xFF1F1F1F);
    const float whiteW { strip.width() / 75.f };
    int white { 0 };

    for (int n = 0; n < 128; n++)
        if (!BlackKey(n))
        {
            const bool inRange { n >= baseNote() && n <= baseNote() + 17 };
            FillRect(c, SkRect::MakeXYWH(strip.left() + float(white) * whiteW, strip.top(), whiteW - 0.6f, strip.height()), inRange ? 0xFF8EC2FF : 0xFFE4E4E4);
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

        const bool inRange { n >= baseNote() && n <= baseNote() + 17 };
        FillRect(c, SkRect::MakeXYWH(strip.left() + float(white) * whiteW - whiteW * 0.32f, strip.top(), whiteW * 0.64f, strip.height() * 0.6f), inRange ? 0xFF1E5CB0 : 0xFF202020);
    }

    // The range as a frame, and the arrows that move it
    {
        int whitesBefore { 0 };

        for (int n = 0; n < baseNote(); n++)
            whitesBefore += !BlackKey(n);

        SkPaint frame;
        frame.setAntiAlias(true);
        frame.setStyle(SkPaint::kStroke_Style);
        frame.setStrokeWidth(1.5f);
        frame.setColor(0xFF2F7BEA);
        c.drawRect(SkRect::MakeXYWH(strip.left() + float(whitesBefore) * whiteW, strip.top() - 1.f, whiteW * 11.f, strip.height() + 2.f), frame);
        DrawText(c, "‹", strip.left() - 18.f, strip.centerY() + 6.f, Font(20.f), TextSecondary, Align::Center);
        DrawText(c, "›", strip.right() + 18.f, strip.centerY() + 6.f, Font(20.f), TextSecondary, Align::Center);
    }

    // Sustain (Tab)
    const SkRect sustain { SkRect::MakeXYWH(20.f, PianoTop + 6.f, 96.f, 56.f) };
    FillRRect(c, sustain, 7.f, m_sustain ? Mix(0xFFFFFFFF, SustainGreen, 0.25f) : SustainGreen);
    DrawText(c, "sustain", sustain.right() - 10.f, sustain.top() + 20.f, small, Text, Align::Right);
    DrawText(c, "tab", sustain.left() + 10.f, sustain.bottom() - 10.f, letter, 0xFF0E4A20);

    // The piano: white keys, then the black ones over them
    for (const KeyRect &k : keyRects(s))
    {
        const int note { baseNote() + k.offset };
        const bool down { note <= 127 && live.test(size_t(note)) };
        SkColor fill { k.black ? 0xFF050505 : 0xFFF5F5F5 };

        if (down)
            fill = k.black ? Mix(Pressed, 0xFF000000, 0.75f) : Pressed;

        if (k.black)
            FillRRect(c, k.rect.makeOutset(2.f, 0.f).makeOffset(0.f, 0.f), 6.f, Background);

        FillRRect(c, k.rect, 6.f, fill);
        const SkColor text { k.black || down ? SK_ColorWHITE : 0xFF1A1A1A };
        DrawText(c, k.label, k.rect.left() + (k.black ? k.rect.width() * 0.5f : 12.f), k.rect.bottom() - 12.f, letter, text, k.black ? Align::Center : Align::Left);

        // C keys say which one they are
        if (!k.black && note % 12 == 0 && note <= 127)
            DrawText(c, NoteName(note), k.rect.right() - 6.f, k.rect.top() + 16.f, Font(10.f), down ? SK_ColorWHITE : 0xFF8A8A8A, Align::Right);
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

void TypingView::noteOn(int note) noexcept
{
    if (note < 0 || note > 127)
        return;

    m_sustained.reset(size_t(note));
    m_session.playNote(note, velocity);
}

void TypingView::noteOff(int note) noexcept
{
    if (note < 0 || note > 127)
        return;

    // Held by the sustain key until it's released
    if (m_sustain)
        m_sustained.set(size_t(note));
    else
        m_session.playNote(note, 0);
}

void TypingView::setSustain(bool on) noexcept
{
    if (m_sustain == on)
        return;

    m_sustain = on;

    if (!on)
    {
        for (int n = 0; n < 128; n++)
            if (m_sustained.test(size_t(n)))
                m_session.playNote(n, 0);

        m_sustained.reset();
    }

    redraw();
}

bool TypingView::key(uint32_t code, bool pressed) noexcept
{
    // Shortcuts with ⌘ or Option aren't Musical Typing's
    if (pressed && (Ctrl() || Alt()))
        return false;

    if (code == KEY_TAB)
    {
        m_tabDown = pressed;
        setSustain(pressed);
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
                noteOn(note);
            }
            else if (const auto it { m_held.find(code) }; it != m_held.end())
            {
                noteOff(it->second);
                m_held.erase(it);
            }

            redraw();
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
    for (const auto &[code, note] : m_held)
        m_session.playNote(note, 0);

    m_held.clear();
    m_sustain = false;

    for (int n = 0; n < 128; n++)
        if (m_sustained.test(size_t(n)))
            m_session.playNote(n, 0);

    m_sustained.reset();

    if (m_clicked >= 0)
        m_session.playNote(m_clicked, 0);

    m_clicked = -1;
    redraw();
}

void TypingView::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    if (!e.pressed)
    {
        if (m_clicked >= 0)
            noteOff(m_clicked);

        m_clicked = -1;
        grabPointer(false);
        return;
    }

    const SkPoint p { pointerPos() };
    const SkSize s { size() };

    // The range's arrows
    const SkRect strip { SkRect::MakeXYWH(s.width() * 0.5f - 175.f, 12.f, 350.f, 22.f) };

    if (p.y() < strip.bottom() + 4.f)
    {
        if (p.x() < strip.left())
            octave = std::max(-2, octave - 1);
        else if (p.x() > strip.right())
            octave = std::min(7, octave + 1);

        redraw();
        return;
    }

    const SkRect sustain { SkRect::MakeXYWH(20.f, PianoTop + 6.f, 96.f, 56.f) };

    if (sustain.contains(p.x(), p.y()))
    {
        setSustain(!m_sustain);
        return;
    }

    const float y { PianoTop + WhiteHeight + 14.f };

    for (int i = 0; i < 4; i++)
        if (SkRect::MakeXYWH(PianoLeft + 32.f + float(i) * 46.f, y, 42.f, 36.f).contains(p.x(), p.y()))
        {
            key(i == 0 ? KEY_Z : i == 1 ? KEY_X : i == 2 ? KEY_C : KEY_V, true);
            return;
        }

    // Black keys first: they're on top
    auto keys { keyRects(s) };
    std::stable_partition(keys.begin(), keys.end(), [](const KeyRect &k){ return k.black; });

    for (const KeyRect &k : keys)
        if (k.rect.contains(p.x(), p.y()))
        {
            m_clicked = baseNote() + k.offset;
            noteOn(m_clicked);
            grabPointer(true);
            return;
        }
}

/* ----------------------------------------- MusicalTyping --------------------------------------- */

MusicalTyping::MusicalTyping(Session &session) noexcept :
    ToolWindow("Musical Typing", 690, 300),
    m_view(session, &body)
{
    setMinSize(SkISize::Make(690, 300));
    setKeyboardFocusable(true);
    session.onLiveKeysChanged.subscribe(this, [this]{ m_view.redraw(); });
    session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Selection | Project::Structure))
            m_view.redraw();
    });
    onBeforeClose.subscribe(this, [this](const CZCloseEvent &){ m_view.releaseAll(); });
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
    key(e.code, e.isPressed);
}

}
