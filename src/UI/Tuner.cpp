#include <UI/Tuner.h>
#include <UI/QuickHelp.h>
#include <Audio/Midi.h>
#include <CZ/Core/CZTime.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkRRect.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace CZ;
using namespace LV::Theme;

namespace LV
{

static constexpr SkColor TunerBackground { 0xFF1D1D1F };
static constexpr SkColor TunerBar        { 0xFF2A2A2C };
static constexpr SkColor TickDim         { 0xFF4A4A4D };
static constexpr SkColor TickCenter      { 0xFF8A8A8E };
static constexpr SkColor InTune          { 0xFF3FD25C }; // Logic's green: tuned
static constexpr SkColor Detuned         { 0xFFF0A03A }; // …orange: slightly off
static constexpr SkColor OutOfTune       { 0xFFE5483B }; // …red: far off
static constexpr SkColor FieldFill       { 0xFF141416 };

static constexpr float BarHeight { 44.f };
static constexpr double TunedCents { 2.0 }, DetunedCents { 15.0 };
static constexpr double ArcDegrees { 60.0 }; // Each side of 12 o'clock: ±50 cents
static constexpr uint64_t HoldMs { 450 };    // What was heard stays this long after it stops

/* ------------------------------------------- Pitch --------------------------------------------- */

double DetectPitch(const float *x, int frames, double rate, float *level) noexcept
{
    if (level)
        *level = 0.f;

    if (!x || frames < 64 || rate <= 0.0)
        return 0.0;

    double sum { 0.0 };

    for (int i = 0; i < frames; i++)
        sum += double(x[i]) * double(x[i]);

    const float rms { float(std::sqrt(sum / frames)) };

    if (level)
        *level = rms;

    if (rms < 0.002f) // About -54 dB: nothing there
        return 0.0;

    // YIN: the difference of the signal and itself delayed by tau, over half the frames
    const int W { frames / 2 };
    const int tauMin { std::max(2, int(rate / 2000.0)) }, tauMax { std::min(W - 1, int(rate / 27.0)) };

    if (tauMax <= tauMin + 2)
        return 0.0;

    std::vector<double> cm(size_t(tauMax + 2), 1.0);
    double running { 0.0 };

    for (int tau = 1; tau <= tauMax + 1; tau++)
    {
        double d { 0.0 };

        for (int j = 0; j < W; j++)
        {
            const double v { double(x[j]) - double(x[j + tau]) };
            d += v * v;
        }

        running += d;
        cm[size_t(tau)] = running > 0.0 ? d * tau / running : 1.0;
    }

    // The first dip under the threshold (its lowest point)
    int best { -1 };

    for (int tau = tauMin; tau <= tauMax; tau++)
        if (cm[size_t(tau)] < 0.15)
        {
            while (tau + 1 <= tauMax && cm[size_t(tau + 1)] < cm[size_t(tau)])
                tau++;

            best = tau;
            break;
        }

    if (best < 0)
        return 0.0;

    // Between samples: the parabola through it and its neighbours
    double tau { double(best) };
    const double a { cm[size_t(best - 1)] }, b { cm[size_t(best)] }, c { cm[size_t(best + 1)] };
    const double den { a - 2.0 * b + c };

    if (std::abs(den) > 1e-12)
        tau += std::clamp(0.5 * (a - c) / den, -1.0, 1.0);

    return tau > 0.0 ? rate / tau : 0.0;
}

void NearestNote(double hz, double reference, int &midi, double &cents) noexcept
{
    const double note { 69.0 + 12.0 * std::log2(hz / reference) };
    midi = int(std::lround(note));
    cents = (note - double(midi)) * 100.0;
}

/* ------------------------------------------- TunerView ----------------------------------------- */

TunerView::TunerView(Session &session, AKNode *parent) noexcept : AKCanvas(parent), m_session(session)
{
    layout().setFlex(1.f);
    QuickHelp::Set(this, "Tuner", "Tunes the instrument plugged into the selected audio track's input. The note nearest to what's played shows "
                   "in the middle, and the arc how far from it, in cents: in tune at the top (green), flat to the left, sharp to the right "
                   "(orange). Mute: tune without being heard. Reference Tuning: the A's frequency, dragged up or down (double-click: 440 Hz).");

    // Up to 85 ms at 48 kHz, read every few frames
    m_buffer.resize(Engine::TunerRingFrames / 4);
}

TunerView::Rects TunerView::rects(const SkSize &s) const noexcept
{
    Rects r;
    const float bar { s.height() - BarHeight };
    r.mute = SkRect::MakeXYWH(14.f, bar + 11.f, 58.f, 22.f);
    r.reference = SkRect::MakeXYWH(s.width() - 14.f - 78.f, bar + 11.f, 78.f, 22.f);
    return r;
}

void TunerView::analyze() noexcept
{
    const uint64_t now { CZTime::Ms() };

    // About 20 times a second
    if (now - m_lastMs < 45)
        return;

    m_lastMs = now;

    const Track *track { m_session.tunerTrack() };
    const int rate { m_session.engine.running() ? m_session.engine.sampleRate() : 0 };
    bool heard { false };

    if (track && rate > 0)
    {
        // Decimated to about 24 kHz (pairs averaged): enough for a bass's low B and a quarter of the work
        const int factor { std::max(1, int(std::lround(double(rate) / 24000.0))) };
        const int frames { std::min(int(m_buffer.size()), 2048 * factor) };

        if (m_session.engine.readTuner(m_buffer.data(), frames) > 0)
        {
            const int n { frames / factor };

            for (int i = 0; i < n; i++)
            {
                float acc { 0.f };

                for (int k = 0; k < factor; k++)
                    acc += m_buffer[size_t(i * factor + k)];

                m_buffer[size_t(i)] = acc / float(factor);
            }

            float level { 0.f };
            const double hz { DetectPitch(m_buffer.data(), n, double(rate) / factor, &level) };
            m_level = level;

            if (hz > 0.0)
            {
                int note;
                double cents;
                NearestNote(hz, m_session.settings.tunerReference, note, cents);

                // The same note: smoothed (the needle doesn't shake); another one: at once
                if (m_signal && note == m_note)
                    m_cents += (cents - m_cents) * 0.35;
                else
                    m_cents = cents;

                m_note = note;
                m_hz = hz;
                m_heardMs = now;
                m_signal = heard = true;
            }
        }
    }

    if (!heard && m_signal && (now - m_heardMs > HoldMs || !track))
        m_signal = false;

    redraw();
}

void TunerView::setReference(double hz) noexcept
{
    m_session.settings.tunerReference = std::clamp(std::round(hz * 10.0) / 10.0, 410.0, 470.0);
    m_session.settings.save();
    redraw();
}

void TunerView::draw(SkCanvas &c, const SkSize &s)
{
    c.clear(TunerBackground);
    const Rects r { rects(s) };
    const bool signal { m_signal && m_note >= 0 };
    const double cents { signal ? std::clamp(m_cents, -50.0, 50.0) : 0.0 };
    const double off { std::abs(cents) };
    const SkColor state { !signal ? TickCenter : off <= TunedCents ? InTune : off <= DetunedCents ? Detuned : OutOfTune };

    /* The Graphic Tuning display: an arc of ticks, a tick every 2 cents (longer every 10) */
    const float area { s.height() - BarHeight };
    const float radius { std::min(s.width() * 0.40f, area * 0.76f) };
    const float cx { s.width() * 0.5f }, cy { 30.f + radius };

    const auto point { [&](double centsAt, float rad) {
        const double a { (centsAt / 50.0 * ArcDegrees - 90.0) * M_PI / 180.0 };
        return SkPoint::Make(cx + rad * float(std::cos(a)), cy + rad * float(std::sin(a)));
    } };

    SkPaint pen;
    pen.setAntiAlias(true);
    pen.setStyle(SkPaint::kStroke_Style);
    pen.setStrokeCap(SkPaint::kRound_Cap);

    for (int k = -25; k <= 25; k++)
    {
        const double at { k * 2.0 };
        const bool major { k % 5 == 0 }, center { k == 0 };
        const float inner { radius - (center ? 30.f : major ? 20.f : 12.f) };

        // Lit from the center to the deviation
        const bool lit { signal && ((cents >= 0.0 && at >= 0.0 && at <= cents + 1.0) || (cents <= 0.0 && at <= 0.0 && at >= cents - 1.0)) };
        pen.setColor(lit ? state : center ? TickCenter : TickDim);
        pen.setStrokeWidth(center ? 3.f : major ? 2.f : 1.4f);
        c.drawLine(point(at, inner), point(at, radius), pen);
    }

    // The scale's numbers, and ♭ and ♯ past its ends
    const SkFont scale { Font(10.f, Weight::Medium) }, sign { Font(17.f, Weight::Medium) };

    for (const int at : { -50, -30, -10, 10, 30, 50 })
    {
        const SkPoint p { point(double(at), radius + 13.f) };
        char text[8];
        std::snprintf(text, sizeof(text), "%+d", at);
        DrawText(c, text, p.x(), p.y() + 3.5f, scale, TextTertiary, Align::Center);
    }

    const SkPoint flat { point(-58.0, radius - 4.f) }, sharp { point(58.0, radius - 4.f) };
    DrawText(c, "♭", flat.x(), flat.y() + 6.f, sign, TextSecondary, Align::Center);
    DrawText(c, "♯", sharp.x(), sharp.y() + 6.f, sign, TextSecondary, Align::Center);

    // The needle: from the hub, under the note, to the arc
    if (signal)
    {
        pen.setColor(state);
        pen.setStrokeWidth(2.5f);
        c.drawLine(point(cents, radius * 0.56f), point(cents, radius + 4.f), pen);
        SkPaint dot;
        dot.setAntiAlias(true);
        dot.setColor(state);
        c.drawCircle(point(cents, radius + 4.f), 3.5f, dot);
    }

    /* The Keynote display and the Tune Deviation display */
    const float noteY { cy - radius * 0.22f };
    const SkFont noteFont { Font(54.f, Weight::Semibold) }, octaveFont { Font(20.f, Weight::Medium) }, small { Font(12.f) };

    if (signal)
    {
        const std::string full { NoteName(std::clamp(m_note, 0, 127)) };
        const size_t digit { full.find_first_of("-0123456789") };
        std::string name { full.substr(0, digit) }, octave { full.substr(digit) };

        if (name.size() > 1)
            name = name.substr(0, 1) + "♯";

        const float w { TextWidth(name, noteFont) }, ow { TextWidth(octave, octaveFont) };
        const float x { cx - (w + ow + 2.f) * 0.5f };
        DrawText(c, name, x, noteY, noteFont, state);
        DrawText(c, octave, x + w + 2.f, noteY, octaveFont, state);

        char deviation[32];

        if (off < 0.05)
            std::snprintf(deviation, sizeof(deviation), "0.0 cents");
        else
            std::snprintf(deviation, sizeof(deviation), "%+.1f cents", cents);

        DrawText(c, deviation, cx, noteY + 22.f, Font(13.f, Weight::Medium), Text, Align::Center);

        char hz[32];
        std::snprintf(hz, sizeof(hz), "%.1f Hz", m_hz);
        DrawText(c, hz, cx, noteY + 39.f, small, TextTertiary, Align::Center);
    }
    else
    {
        DrawText(c, "–", cx, noteY, noteFont, TickDim, Align::Center);
        DrawText(c, m_session.tunerTrack() ? "Play a single note" : "Select an audio track", cx, noteY + 22.f, Font(13.f, Weight::Medium), TextTertiary, Align::Center);
    }

    /* The bar: Mute, what it listens to, Reference Tuning */
    const float bar { s.height() - BarHeight };
    FillRect(c, SkRect::MakeXYWH(0.f, bar, s.width(), BarHeight), TunerBar);
    FillRect(c, SkRect::MakeXYWH(0.f, bar, s.width(), 1.f), Divider);

    const bool muted { m_session.tunerMute() };
    FillRRect(c, r.mute, 5.f, muted ? MuteOn : 0xFF4A4A4D);
    DrawText(c, "Mute", r.mute.centerX(), CenterBaseline(small, r.mute.top(), r.mute.height()), Font(12.f, Weight::Medium), Text, Align::Center);

    std::string source { "No audio track selected" };

    if (const Track *t { m_session.tunerTrack() })
        source = t->name + "  ·  " + Project::RouteName(t->input, true, t->stereo);

    const float sourceLeft { r.mute.right() + 14.f }, sourceRight { r.reference.left() - 128.f };
    DrawText(c, Elide(source, small, std::max(20.f, sourceRight - sourceLeft)), sourceLeft, CenterBaseline(small, r.mute.top(), r.mute.height()), small, TextSecondary);

    DrawText(c, "Reference Tuning:", r.reference.left() - 8.f, CenterBaseline(small, r.reference.top(), r.reference.height()), small, Text, Align::Right);
    FillRRect(c, r.reference, 5.f, FieldFill);
    char ref[24];
    std::snprintf(ref, sizeof(ref), "%.1f Hz", m_session.settings.tunerReference);
    DrawText(c, ref, r.reference.centerX(), CenterBaseline(small, r.reference.top(), r.reference.height()), Font(12.f, Weight::Medium), LcdText, Align::Center);
}

void TunerView::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    if (!e.pressed)
    {
        if (m_dragging)
        {
            m_dragging = false;
            grabPointer(false);
        }

        return;
    }

    const SkPoint pos { pointerPos() };
    const Rects r { rects(size()) };

    if (r.mute.contains(pos.x(), pos.y()))
    {
        m_session.setTunerMute(!m_session.tunerMute());
        redraw();
    }
    else if (r.reference.contains(pos.x(), pos.y()))
    {
        if (doubleClick())
            return setReference(440.0);

        m_dragging = true;
        m_dragY = pos.y();
        m_dragFrom = m_session.settings.tunerReference;
        grabPointer(true);
    }
}

void TunerView::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKCanvas::pointerMoveEvent(e);

    // A tenth of a Hz a point (Shift: finer)
    if (m_dragging)
        setReference(m_dragFrom + double(m_dragY - pointerPos().y()) * (Shift() ? 0.02 : 0.1));
}

void TunerView::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    AKCanvas::pointerScrollEvent(e);
    const SkPoint pos { pointerPos() };

    if (!e.hasY || e.axes.y() == 0.f || !rects(size()).reference.contains(pos.x(), pos.y()))
        return;

    setReference(m_session.settings.tunerReference + (e.axes.y() < 0.f ? 0.1 : -0.1));
}

/* ------------------------------------------ TunerWindow ---------------------------------------- */

TunerWindow::TunerWindow(Session &session) noexcept : ToolWindow("Tuner", 440, 330), m_session(session), m_view(session, &body)
{
    setMinSize(SkISize::Make(360, 280));
    setKeyboardFocusable(true);

    // Closed from its title bar: the Tuner lets the input go
    onMappedChanged.subscribe(this, [this]{
        if (!mapped())
            m_session.setTunerShown(false);
    });

    m_session.onTick.subscribe(this, [this]{
        if (mapped())
            m_view.analyze();
    });

    m_session.onTunerChanged.subscribe(this, [this]{
        updateTitle();
        m_view.redraw();
    });

    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Meta | Project::Routing | Project::Structure))
        {
            updateTitle();
            m_view.redraw();
        }
    });
}

void TunerWindow::updateTitle() noexcept
{
    const Track *t { m_session.tunerTrack() };
    setWindowTitle(t ? "Tuner: " + t->name : "Tuner");
}

void TunerWindow::open() noexcept
{
    m_session.setTunerShown(true);
    updateTitle();
    setMapped(true);
    setKeyboardFocus(true);
}

void TunerWindow::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    ToolWindow::keyboardKeyEvent(e);

    if (e.isPressed && e.code == KEY_ESC)
        setMapped(false);
}

}
