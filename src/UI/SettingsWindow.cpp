#include <UI/SettingsWindow.h>
#include <UI/QuickHelp.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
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

static constexpr SkColor ButtonFill    { 0xFF5A5A5A };
static constexpr SkColor DefaultButton { 0xFF2F7BEA };
static constexpr SkColor PaneSelected  { 0xFF4C4C4C };
static constexpr SkColor FieldFill     { 0xFF262626 };

static constexpr float ToolbarHeight { 64.f }, LabelRight { 196.f }, ControlLeft { 206.f }, RowStep { 36.f };
static constexpr float AutoLabelRight { 254.f }, AutoLeft { 264.f }, AutoStep { 30.f }; // The Automation pane's longer labels
static constexpr int MaxDelay { 2000 }; // Samples, either way

SettingsView::SettingsView(Session &session, AKNode *parent) noexcept : AKCanvas(parent), m_session(session)
{
    layout().setFlex(1.f);
    QuickHelp::Set(this, "Settings", "General: what the right mouse button does in the Tracks area, and when Catch turns on. Audio: the devices Levels Pro plays and records through, and how inputs are monitored. Recording: the files recordings are saved as, the count-in, and what recording over audio does (take folders). MIDI: the keyboards and controllers that play the selected track. Automation: what happens to track automation when regions move, how points snap, and what Touch, Latch and Write record.");
}

void SettingsView::show(Pane pane) noexcept
{
    m_devices = Engine::Devices();
    m_audio = m_session.settings.audio;
    m_delay = m_session.settings.recordingDelay;
    m_draggingDelay = false;
    m_midiSerial = ~0u;
    refreshMidi();
    select(pane, m_tab);
}

void SettingsView::refreshMidi() noexcept
{
    const uint32_t serial { m_session.midi.serial() };

    if (serial == m_midiSerial)
        return;

    m_midiSerial = serial;
    m_midiSources = m_session.midi.sources();

    // Those saved as disabled stay listed while unplugged, to be enabled again
    for (const std::string &name : m_session.settings.midiDisabled)
        if (std::none_of(m_midiSources.begin(), m_midiSources.end(), [&name](const MidiInput::Source &src){ return src.name == name; }))
            m_midiSources.push_back({ name, false });

    redraw();
}

void SettingsView::select(Pane pane, Tab tab) noexcept
{
    m_pane = pane;
    m_tab = tab;

    if (onTitle)
        onTitle(pane == Pane::General ? "General" : pane == Pane::Audio ? "Audio" : pane == Pane::Recording ? "Recording" : pane == Pane::Midi ? "MIDI" : "Automation");

    redraw();
}

bool SettingsView::dirty() const noexcept
{
    const Settings &s { m_session.settings };
    return m_audio.output != s.audio.output || m_audio.input != s.audio.input || m_audio.bufferSize != s.audio.bufferSize ||
           m_delay != s.recordingDelay;
}

void SettingsView::apply() noexcept
{
    if (!dirty())
        return;

    m_session.settings.audio = m_audio;
    m_session.settings.recordingDelay = m_delay;
    m_session.applySettings();
    redraw();
}

void SettingsView::setDelay(int samples) noexcept
{
    samples = std::clamp(samples, -MaxDelay, MaxDelay);

    if (samples == m_delay)
        return;

    m_delay = samples;
    redraw();
}

static const char *MidiOverlapName(MidiOverlap overlap) noexcept
{
    switch (overlap)
    {
    case MidiOverlap::CreateTracks: return "Create Tracks";
    case MidiOverlap::CreateTracksAndMute: return "Create Tracks and Mute";
    case MidiOverlap::Replace: return "Replace";
    default: return "Merge";
    }
}

SettingsView::Rects SettingsView::rects(const SkSize &s) const noexcept
{
    Rects r;
    const float cx { s.width() * 0.5f };
    r.generalPane = SkRect::MakeXYWH(cx - 201.f, 6.f, 72.f, ToolbarHeight - 12.f);
    r.audio = SkRect::MakeXYWH(cx - 123.f, 6.f, 72.f, ToolbarHeight - 12.f);
    r.recording = SkRect::MakeXYWH(cx - 45.f, 6.f, 72.f, ToolbarHeight - 12.f);
    r.midi = SkRect::MakeXYWH(cx + 33.f, 6.f, 72.f, ToolbarHeight - 12.f);
    r.automation = SkRect::MakeXYWH(cx + 111.f, 6.f, 84.f, ToolbarHeight - 12.f);
    r.devices = SkRect::MakeXYWH(cx - 90.f, ToolbarHeight + 16.f, 90.f, 22.f);
    r.general = SkRect::MakeXYWH(cx, ToolbarHeight + 16.f, 90.f, 22.f);

    const float y { contentTop() };
    r.output = SkRect::MakeXYWH(ControlLeft, y, 300.f, 24.f);
    r.input = SkRect::MakeXYWH(ControlLeft, y + RowStep, 300.f, 24.f);
    r.buffer = SkRect::MakeXYWH(ControlLeft, y + RowStep * 2.f, 90.f, 24.f);
    r.slider = SkRect::MakeXYWH(ControlLeft, y + RowStep * 4.f, 170.f, 24.f);
    r.value = SkRect::MakeXYWH(r.slider.right() + 10.f, y + RowStep * 4.f + 1.f, 56.f, 22.f);
    r.stepUp = SkRect::MakeXYWH(r.value.right() + 4.f, r.value.top(), 15.f, 11.f);
    r.stepDown = SkRect::MakeXYWH(r.value.right() + 4.f, r.value.top() + 11.f, 15.f, 11.f);
    r.apply = SkRect::MakeXYWH(s.width() - 16.f - 84.f, s.height() - 16.f - 24.f, 84.f, 24.f);

    r.software = SkRect::MakeXYWH(ControlLeft, y, s.width() - ControlLeft - 16.f, 24.f);
    r.focused = SkRect::MakeXYWH(ControlLeft, y + 28.f, s.width() - ControlLeft - 16.f, 24.f);

    r.fileType = SkRect::MakeXYWH(ControlLeft, y + 30.f, 170.f, 24.f);
    r.bitDepth = SkRect::MakeXYWH(ControlLeft, y + 30.f + RowStep, 170.f, 24.f);
    r.countIn = SkRect::MakeXYWH(ControlLeft, y + 30.f + RowStep * 3.f + 30.f, 78.f, 24.f);
    r.countInBars = SkRect::MakeXYWH(ControlLeft + 82.f, y + 30.f + RowStep * 3.f + 30.f, 100.f, 24.f);
    r.overlapping = SkRect::MakeXYWH(ControlLeft, r.countIn.bottom() + 42.f, 190.f, 24.f);
    r.overlappingMidi = SkRect::MakeXYWH(ControlLeft, r.overlapping.bottom() + 42.f, 190.f, 24.f);

    // General
    r.rightButton = SkRect::MakeXYWH(ControlLeft, y + 30.f, 230.f, 24.f);
    r.catchPlay = SkRect::MakeXYWH(ControlLeft, y + 122.f, 260.f, 22.f);
    r.catchMove = SkRect::MakeXYWH(ControlLeft, y + 148.f, 260.f, 22.f);

    // Automation: a row each, the stepper's arrows either side of its value (like Logic's)
    const float a { y + 14.f };
    r.moveAuto = SkRect::MakeXYWH(AutoLeft, a, 200.f, 24.f);
    r.trails = SkRect::MakeXYWH(AutoLeft, a + 28.f, 220.f, 22.f);
    r.snapAuto = SkRect::MakeXYWH(AutoLeft, a + 28.f + AutoStep, 76.f, 22.f);
    r.snapGrid = SkRect::MakeXYWH(AutoLeft + 82.f, a + 27.f + AutoStep, 118.f, 24.f);
    r.offset = SkRect::MakeXYWH(AutoLeft, a + 28.f + AutoStep * 2.f, 86.f, 24.f);
    r.ramp = SkRect::MakeXYWH(AutoLeft, a + 28.f + AutoStep * 3.f, 86.f, 24.f);

    for (auto [field, down, up] : { std::tuple { &r.offset, &r.offsetDown, &r.offsetUp }, std::tuple { &r.ramp, &r.rampDown, &r.rampUp } })
    {
        *down = SkRect::MakeXYWH(field->left(), field->top(), 20.f, field->height());
        *up = SkRect::MakeXYWH(field->right() - 20.f, field->top(), 20.f, field->height());
    }

    r.writeTo = SkRect::MakeXYWH(AutoLeft, a + 28.f + AutoStep * 4.f, 200.f, 24.f);
    const float w { a + 28.f + AutoStep * 5.f + 2.f };
    r.wVolume = SkRect::MakeXYWH(AutoLeft, w, 88.f, 22.f);
    r.wPan = SkRect::MakeXYWH(AutoLeft, w + 24.f, 88.f, 22.f);
    r.wMute = SkRect::MakeXYWH(AutoLeft, w + 48.f, 88.f, 22.f);
    r.wSend = SkRect::MakeXYWH(AutoLeft + 96.f, w, 90.f, 22.f);
    r.wPlugin = SkRect::MakeXYWH(AutoLeft + 96.f, w + 24.f, 90.f, 22.f);
    return r;
}

SkRect SettingsView::midiRow(const SkSize &s, size_t index) const noexcept
{
    return SkRect::MakeXYWH(25.f, contentTop() + 31.f + 26.f * float(index), s.width() - 50.f, 26.f);
}

std::string SettingsView::deviceName(const std::string &name, bool output) const
{
    const auto &list { output ? m_devices.outputs : m_devices.inputs };
    const std::string &def { output ? m_devices.defaultOutput : m_devices.defaultInput };

    const auto describe { [&list](const std::string &n) -> std::string {
        for (const AudioDevice &d : list)
            if (d.name == n)
                return d.description;

        return {};
    } };

    if (name.empty())
    {
        const std::string d { describe(def) };
        return d.empty() ? "System Default" : "System Default (" + d + ")";
    }

    const std::string d { describe(name) };
    return d.empty() ? name + " (not connected)" : d;
}

std::string SettingsView::latencyText() const
{
    // Measured when the engine runs with what's shown; otherwise a buffer being played and one
    // being made each way
    const Engine &engine { m_session.engine };
    const int rate { std::max(1, engine.sampleRate()) };
    const double buffer { double(m_audio.bufferSize) / double(rate) };
    const bool current { engine.running() && engine.setup().output == m_audio.output && engine.setup().input == m_audio.input &&
                         engine.setup().bufferSize == m_audio.bufferSize };
    const Engine::Latency measured { current ? engine.latency() : Engine::Latency {} };
    const double output { measured.output > 0.0 ? measured.output : buffer * 2.0 };
    const double input { measured.input > 0.0 ? measured.input : buffer * 2.0 };

    char text[96];
    std::snprintf(text, sizeof(text), "%.1f ms Roundtrip (%.1f ms Output)", (input + output) * 1000.0, output * 1000.0);
    return text;
}

// A MIDI (5 pin DIN) connector
static void DrawMidiPlug(SkCanvas &c, float cx, float cy, SkColor color)
{
    SkPaint pen;
    pen.setAntiAlias(true);
    pen.setColor(color);
    pen.setStyle(SkPaint::kStroke_Style);
    pen.setStrokeWidth(1.8f);
    c.drawCircle(cx, cy, 9.5f, pen);
    FillRect(c, SkRect::MakeXYWH(cx - 2.f, cy + 7.f, 4.f, 2.5f), color);

    SkPaint dot;
    dot.setAntiAlias(true);
    dot.setColor(color);

    for (const float angle : { 180.f, 225.f, 270.f, 315.f, 360.f })
    {
        const float a { angle * float(M_PI) / 180.f };
        c.drawCircle(cx + 5.5f * std::cos(a), cy + 5.5f * std::sin(a) + 1.f, 1.4f, dot);
    }
}

// Logic's automation glyph: a line rising through two points
static void DrawAutomationGlyph(SkCanvas &c, float cx, float cy, SkColor color)
{
    SkPaint pen;
    pen.setAntiAlias(true);
    pen.setColor(color);
    pen.setStyle(SkPaint::kStroke_Style);
    pen.setStrokeWidth(1.8f);
    pen.setStrokeCap(SkPaint::kRound_Cap);
    const SkPoint a { cx - 5.f, cy + 4.f }, b { cx + 5.f, cy - 4.f };
    c.drawLine(cx - 12.f, a.y(), a.x() - 3.f, a.y(), pen);
    c.drawLine(a.x() + 2.2f, a.y() - 2.f, b.x() - 2.2f, b.y() + 2.f, pen);
    c.drawLine(b.x() + 3.f, b.y(), cx + 12.f, b.y(), pen);
    c.drawCircle(a.x(), a.y(), 3.f, pen);
    c.drawCircle(b.x(), b.y(), 3.f, pen);
}

static const char *AutoModeTitle(AutoMode mode)
{
    return mode == AutoMode::Read ? "Read" : mode == AutoMode::Latch ? "Latch" : "Touch";
}

static std::string SnapGridTitle(int note, bool triplet)
{
    if (note <= 0)
        return "Automatic";

    if (note == 1)
        return "Bar";

    return "1/" + std::to_string(note) + (triplet ? " T" : "");
}

// Logic's General pane glyph: a switch
static void DrawSwitchGlyph(SkCanvas &c, float cx, float cy, SkColor color)
{
    SkPaint pen;
    pen.setAntiAlias(true);
    pen.setColor(color);
    pen.setStyle(SkPaint::kStroke_Style);
    pen.setStrokeWidth(1.8f);
    c.drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(cx - 12.f, cy - 6.f, 24.f, 12.f), 6.f, 6.f), pen);
    SkPaint knob { pen };
    knob.setStyle(SkPaint::kFill_Style);
    c.drawCircle(cx + 6.f, cy, 4.f, knob);
}

static const char *RightButtonTitle(Settings::RightButton b)
{
    using RB = Settings::RightButton;
    return b == RB::Tool ? "Is Assignable to a Tool" : b == RB::ToolMenu ? "Opens Tool Menu" :
           b == RB::ToolAndShortcutMenu ? "Opens Tool and Shortcut Menu" : "Opens Shortcut Menu";
}

static void DrawSpeaker(SkCanvas &c, float cx, float cy, SkColor color)
{
    SkPaint fill;
    fill.setAntiAlias(true);
    fill.setColor(color);
    SkPathBuilder body;
    body.moveTo(cx - 10.f, cy - 4.f); body.lineTo(cx - 5.f, cy - 4.f); body.lineTo(cx + 1.f, cy - 10.f);
    body.lineTo(cx + 1.f, cy + 10.f); body.lineTo(cx - 5.f, cy + 4.f); body.lineTo(cx - 10.f, cy + 4.f); body.close();
    c.drawPath(body.detach(), fill);

    SkPaint wave { fill };
    wave.setStyle(SkPaint::kStroke_Style);
    wave.setStrokeWidth(1.8f);
    wave.setStrokeCap(SkPaint::kRound_Cap);

    for (const float radius : { 5.f, 9.5f })
        c.drawArc(SkRect::MakeXYWH(cx + 1.f - radius, cy - radius, radius * 2.f, radius * 2.f), -45.f, 90.f, false, wave);
}

void SettingsView::draw(SkCanvas &c, const SkSize &s)
{
    const Rects r { rects(s) };
    const SkFont label { Font(12.f) }, small { Font(11.f) }, bold { Font(12.f, Weight::Semibold) };
    const auto rowLabel { [&](const char *text, const SkRect &row){
        DrawText(c, text, LabelRight, CenterBaseline(label, row.top(), row.height()), label, Text, Align::Right);
    } };

    /* The toolbar: a pane per button, the one shown highlighted */
    FillRect(c, SkRect::MakeWH(s.width(), ToolbarHeight), 0xFF2E2E2E);
    FillRect(c, SkRect::MakeXYWH(0.f, ToolbarHeight, s.width(), 1.f), Divider);

    for (const Pane pane : { Pane::General, Pane::Audio, Pane::Recording, Pane::Midi, Pane::Automation })
    {
        const SkRect button { pane == Pane::General ? r.generalPane : pane == Pane::Audio ? r.audio : pane == Pane::Recording ? r.recording :
                              pane == Pane::Midi ? r.midi : r.automation };
        const bool shown { m_pane == pane };

        if (shown)
            FillRRect(c, button, 6.f, PaneSelected);

        const SkColor glyph { shown ? SkColor(0xFF4FA3FF) : Glyph };

        if (pane == Pane::General)
            DrawSwitchGlyph(c, button.centerX(), button.top() + 18.f, glyph);
        else if (pane == Pane::Audio)
            DrawSpeaker(c, button.centerX(), button.top() + 18.f, glyph);
        else if (pane == Pane::Midi)
            DrawMidiPlug(c, button.centerX(), button.top() + 18.f, glyph);
        else if (pane == Pane::Automation)
            DrawAutomationGlyph(c, button.centerX(), button.top() + 18.f, glyph);
        else
        {
            SkPaint ring;
            ring.setAntiAlias(true);
            ring.setColor(RecordRed);
            c.drawCircle(button.centerX(), button.top() + 18.f, 9.f, ring);
        }

        DrawText(c, pane == Pane::General ? "General" : pane == Pane::Audio ? "Audio" : pane == Pane::Recording ? "Recording" : pane == Pane::Midi ? "MIDI" : "Automation",
                 button.centerX(), button.bottom() - 6.f, small, shown ? Text : TextSecondary, Align::Center);
    }

    if (m_pane == Pane::Audio)
    {
        // The tabs: a segmented control
        for (const Tab tab : { Tab::Devices, Tab::General })
        {
            const SkRect seg { tab == Tab::Devices ? r.devices : r.general };
            const bool on { m_tab == tab };
            DrawPlate(c, seg, on ? 0xFF6A6A6A : ButtonFill, 5.f, tab == Tab::General, tab == Tab::Devices);
            DrawText(c, tab == Tab::Devices ? "Devices" : "General", seg.centerX(), CenterBaseline(label, seg.top(), seg.height()), label,
                     on ? Text : TextSecondary, Align::Center);
        }

        if (m_tab == Tab::Devices)
        {
            rowLabel("Output Device:", r.output);
            DrawPopup(c, r.output, deviceName(m_audio.output, true));
            rowLabel("Input Device:", r.input);
            DrawPopup(c, r.input, deviceName(m_audio.input, false));
            rowLabel("I/O Buffer Size:", r.buffer);
            DrawPopup(c, r.buffer, std::to_string(m_audio.bufferSize));
            DrawText(c, "Samples", r.buffer.right() + 8.f, CenterBaseline(label, r.buffer.top(), r.buffer.height()), label, Text);

            const SkRect latency { SkRect::MakeXYWH(ControlLeft, contentTop() + RowStep * 3.f, 300.f, 24.f) };
            rowLabel("Resulting Latency:", latency);
            DrawText(c, latencyText(), ControlLeft, CenterBaseline(label, latency.top(), latency.height()), label, TextSecondary);

            // Recording Delay: a slider centered on 0, its value and a stepper
            rowLabel("Recording Delay:", r.slider);
            const float midY { r.slider.centerY() };
            FillRRect(c, SkRect::MakeLTRB(r.slider.left(), midY - 2.f, r.slider.right(), midY + 2.f), 2.f, 0xFF2A2A2A);
            const float zero { r.slider.centerX() };
            const float knob { r.slider.left() + 8.f + (r.slider.width() - 16.f) * (float(m_delay + MaxDelay) / float(2 * MaxDelay)) };
            FillRRect(c, SkRect::MakeLTRB(std::min(zero, knob), midY - 2.f, std::max(zero, knob), midY + 2.f), 2.f, DefaultButton);
            FillRect(c, SkRect::MakeXYWH(zero - 0.5f, midY + 5.f, 1.f, 4.f), TextSecondary);
            SkPaint k;
            k.setAntiAlias(true);
            k.setColor(0xFFE6E6E6);
            c.drawCircle(knob, midY, 7.f, k);

            FillRRect(c, r.value, 4.f, FieldFill);
            DrawText(c, std::to_string(m_delay), r.value.right() - 6.f, CenterBaseline(label, r.value.top(), r.value.height()), label, Text, Align::Right);

            for (const bool up : { true, false })
            {
                const SkRect step { up ? r.stepUp : r.stepDown };
                DrawPlate(c, step, ButtonFill, 3.f);
                SkPaint pen;
                pen.setAntiAlias(true);
                pen.setStyle(SkPaint::kStroke_Style);
                pen.setStrokeWidth(1.3f);
                pen.setStrokeCap(SkPaint::kRound_Cap);
                pen.setColor(Text);
                const float ax { step.centerX() }, ay { step.centerY() }, d { up ? 1.5f : -1.5f };
                c.drawLine(ax - 3.f, ay + d, ax, ay - d, pen);
                c.drawLine(ax, ay - d, ax + 3.f, ay + d, pen);
            }

            DrawText(c, "Samples", r.stepUp.right() + 8.f, CenterBaseline(label, r.value.top(), r.value.height()), label, Text);

            const SkRect note { SkRect::MakeXYWH(ControlLeft, r.slider.bottom() + 4.f, s.width() - ControlLeft - 16.f, 30.f) };
            DrawText(c, "Moves recordings earlier, for latency PipeWire doesn't report (later if negative).",
                     note.left(), note.top() + 12.f, small, TextSecondary);

            // Apply: only with changes
            FillRect(c, SkRect::MakeXYWH(0.f, r.apply.top() - 14.f, s.width(), 1.f), Divider);
            const bool enabled { dirty() };
            DrawPlate(c, r.apply, enabled ? DefaultButton : 0xFF464646, 5.f);
            DrawText(c, "Apply", r.apply.centerX(), CenterBaseline(bold, r.apply.top(), r.apply.height()), bold, enabled ? Text : GlyphDisabled, Align::Center);
        }
        else
        {
            const Settings &st { m_session.settings };
            rowLabel("Monitoring:", r.software);
            DrawCheckbox(c, r.software, st.softwareMonitoring, "Software monitoring");
            DrawCheckbox(c, r.focused, st.focusedMonitoring, "Input monitoring only for the selected track (as in GarageBand)", st.softwareMonitoring);

            const float y { r.focused.bottom() + 14.f };
            DrawText(c, "With software monitoring, tracks with Input Monitoring (I) on are heard through their", ControlLeft, y, small, TextSecondary);
            DrawText(c, "channel strip (with its plug-ins). Off: use your interface's direct monitoring.", ControlLeft, y + 15.f, small, TextSecondary);
        }
    }
    else if (m_pane == Pane::Automation)
        drawAutomation(c, s, r);
    else if (m_pane == Pane::General)
        drawGeneral(c, s, r);
    else if (m_pane == Pane::Midi)
    {
        // Inputs: a list, a checkbox per input
        DrawText(c, "Inputs", 24.f, contentTop() + 10.f, bold, Text);
        const size_t rows { std::max<size_t>(m_midiSources.size(), 1) };
        const SkRect box { SkRect::MakeLTRB(24.f, contentTop() + 30.f, s.width() - 24.f, midiRow(s, rows - 1).bottom() + 1.f) };
        FillRRect(c, box, 5.f, FieldFill);

        if (m_midiSources.empty())
            DrawText(c, "No MIDI inputs: connect a MIDI keyboard or controller.", box.centerX(),
                     CenterBaseline(label, box.top(), box.height()), label, TextSecondary, Align::Center);

        for (size_t i = 0; i < m_midiSources.size(); i++)
        {
            const SkRect row { midiRow(s, i) };

            if (i > 0)
                FillRect(c, SkRect::MakeXYWH(row.left() + 8.f, row.top(), row.width() - 16.f, 1.f), Divider);

            DrawCheckbox(c, row.makeInset(8.f, 1.f), m_midiSources[i].enabled, m_midiSources[i].name);
        }

        const float y { box.bottom() + 20.f };
        DrawText(c, "Notes from the inputs checked play the selected software instrument track; a sustain pedal", 24.f, y, small, TextSecondary);
        DrawText(c, "holds them. Keyboards plugged in later are added to the list, checked.", 24.f, y + 15.f, small, TextSecondary);
    }
    else
    {
        const Settings &st { m_session.settings };
        DrawText(c, "Audio Recording", 24.f, contentTop() + 10.f, bold, Text);
        rowLabel("File Type:", r.fileType);
        DrawPopup(c, r.fileType, st.fileType == Settings::FileType::Aiff ? "AIFF" : "WAVE");
        rowLabel("Bit Depth:", r.bitDepth);
        DrawPopup(c, r.bitDepth, st.bitDepth == WavFormat::PCM16 ? "16-bit" : st.bitDepth == WavFormat::Float32 ? "32-bit Float" : "24-bit");

        const SkRect path { SkRect::MakeXYWH(ControlLeft, r.bitDepth.bottom() + 12.f, 300.f, 24.f) };
        rowLabel("Audio Recording Path:", path);
        DrawText(c, "The project's Audio Files folder", ControlLeft, CenterBaseline(label, path.top(), path.height()), label, TextSecondary);

        DrawText(c, "Count-in", 24.f, r.countIn.top() - 12.f, bold, Text);
        rowLabel("When Beginning:", r.countIn);
        DrawCheckbox(c, r.countIn, st.countIn, "Count-in");
        const std::string bars { std::to_string(st.countInBars) + (st.countInBars == 1 ? " Bar" : " Bars") };
        DrawPopup(c, r.countInBars, bars, st.countIn);

        DrawText(c, "Overlapping Audio Recordings", 24.f, r.overlapping.top() - 12.f, bold, Text);
        rowLabel("Cycle On or Off:", r.overlapping);
        DrawPopup(c, r.overlapping, st.takeFolders ? "Create Take Folders" : "Replace");

        DrawText(c, "Overlapping MIDI Recordings", 24.f, r.overlappingMidi.top() - 12.f, bold, Text);
        rowLabel("Cycle On or Off:", r.overlappingMidi);
        DrawPopup(c, r.overlappingMidi, MidiOverlapName(st.midiOverlap));
    }
}

void SettingsView::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    if (!e.pressed)
    {
        if (m_draggingDelay)
        {
            m_draggingDelay = false;
            grabPointer(false);
        }

        return;
    }

    const SkPoint p { pointerPos() };
    const Rects r { rects(size()) };
    const auto in = [&p](const SkRect &rect){ return rect.contains(p.x(), p.y()); };
    Settings &st { m_session.settings };

    if (in(r.generalPane))
        return select(Pane::General, m_tab);

    if (in(r.audio))
        return select(Pane::Audio, m_tab);

    if (in(r.recording))
        return select(Pane::Recording, m_tab);

    if (in(r.midi))
        return select(Pane::Midi, m_tab);

    if (in(r.automation))
        return select(Pane::Automation, m_tab);

    if (m_pane == Pane::General)
    {
        if (pressGeneral(p, r))
        {
            m_session.settings.save();
            m_session.onSettingsChanged.notify();
            redraw();
        }

        return;
    }

    if (m_pane == Pane::Automation)
    {
        if (pressAutomation(p, r))
        {
            m_session.settings.save();
            redraw();
        }

        return;
    }

    if (m_pane == Pane::Midi)
    {
        for (size_t i = 0; i < m_midiSources.size(); i++)
        {
            if (!in(midiRow(size(), i)))
                continue;

            MidiInput::Source &src { m_midiSources[i] };
            src.enabled = !src.enabled;

            if (src.enabled)
                st.midiDisabled.erase(src.name);
            else
                st.midiDisabled.insert(src.name);

            m_session.applySettings(); // Saves them and links or unlinks the input
            redraw();
            break;
        }

        return;
    }

    if (m_pane == Pane::Audio && in(r.devices))
        return select(m_pane, Tab::Devices);

    if (m_pane == Pane::Audio && in(r.general))
        return select(m_pane, Tab::General);

    if (m_pane == Pane::Audio && m_tab == Tab::Devices)
    {
        if ((in(r.output) || in(r.input)) && showMenu)
        {
            const bool output { in(r.output) };
            std::string &current { output ? m_audio.output : m_audio.input };
            std::vector<MenuItem> items;
            items.push_back({ deviceName({}, output), [this, &current]{ current.clear(); redraw(); }, true, current.empty() });
            const auto &list { output ? m_devices.outputs : m_devices.inputs };

            if (!list.empty())
                items.push_back({});

            for (const AudioDevice &d : list)
                items.push_back({ d.description, [this, &current, name = d.name]{ current = name; redraw(); }, true, current == d.name });

            // A device saved but not connected now stays listed
            if (!current.empty() && std::none_of(list.begin(), list.end(), [&current](const AudioDevice &d){ return d.name == current; }))
                items.push_back({ deviceName(current, output), {}, false, true });

            showMenu(items, output ? r.output : r.input);
        }
        else if (in(r.buffer) && showMenu)
        {
            std::vector<MenuItem> items;

            for (const int size : Settings::BufferSizes)
                items.push_back({ std::to_string(size), [this, size]{ m_audio.bufferSize = size; redraw(); }, true, m_audio.bufferSize == size });

            showMenu(items, r.buffer);
        }
        else if (in(r.slider))
        {
            if (doubleClick())
                return setDelay(0);

            m_draggingDelay = true;
            grabPointer(true);
            dragDelay();
        }
        else if (in(r.stepUp))
            setDelay(m_delay + 1);
        else if (in(r.stepDown))
            setDelay(m_delay - 1);
        else if (in(r.apply))
            apply();

        return;
    }

    if (m_pane == Pane::Audio)
    {
        if (in(r.software))
            st.softwareMonitoring = !st.softwareMonitoring;
        else if (in(r.focused) && st.softwareMonitoring)
            st.focusedMonitoring = !st.focusedMonitoring;
        else
            return;

        m_session.applySettings(); // Saves them; what's heard changes right away
        redraw();
        return;
    }

    // Recording
    if (in(r.fileType) && showMenu)
    {
        std::vector<MenuItem> items;

        for (const auto type : { Settings::FileType::Aiff, Settings::FileType::Wave })
            items.push_back({ type == Settings::FileType::Aiff ? "AIFF" : "WAVE", [this, type]{
                m_session.settings.fileType = type;
                m_session.settings.save();
                redraw();
            }, true, st.fileType == type });

        showMenu(items, r.fileType);
    }
    else if (in(r.bitDepth) && showMenu)
    {
        std::vector<MenuItem> items;

        for (const auto &[depth, title] : { std::pair { WavFormat::PCM16, "16-bit" }, std::pair { WavFormat::PCM24, "24-bit" },
                                           std::pair { WavFormat::Float32, "32-bit Float" } })
            items.push_back({ title, [this, depth]{
                m_session.settings.bitDepth = depth;
                m_session.settings.save();
                redraw();
            }, true, st.bitDepth == depth });

        showMenu(items, r.bitDepth);
    }
    else if (in(r.overlapping) && showMenu)
    {
        std::vector<MenuItem> items;

        for (const bool folders : { true, false })
            items.push_back({ folders ? "Create Take Folders" : "Replace", [this, folders]{
                m_session.settings.takeFolders = folders;
                m_session.settings.save();
                redraw();
            }, true, st.takeFolders == folders });

        showMenu(items, r.overlapping);
    }
    else if (in(r.overlappingMidi) && showMenu)
    {
        std::vector<MenuItem> items;

        for (const MidiOverlap overlap : { MidiOverlap::Merge, MidiOverlap::CreateTracks, MidiOverlap::CreateTracksAndMute, MidiOverlap::Replace })
            items.push_back({ MidiOverlapName(overlap), [this, overlap]{
                m_session.settings.midiOverlap = overlap;
                m_session.settings.save();
                redraw();
            }, true, st.midiOverlap == overlap });

        showMenu(items, r.overlappingMidi);
    }
    else if (in(r.countIn))
    {
        m_session.toggleCountIn();
        redraw();
    }
    else if (in(r.countInBars) && st.countIn && showMenu)
    {
        std::vector<MenuItem> items;

        for (int bars = 1; bars <= 6; bars++)
            items.push_back({ std::to_string(bars) + (bars == 1 ? " Bar" : " Bars"), [this, bars]{
                m_session.setCountInBars(bars);
                redraw();
            }, true, st.countInBars == bars });

        showMenu(items, r.countInBars);
    }
}

void SettingsView::drawGeneral(SkCanvas &c, const SkSize &s, const Rects &r)
{
    const Settings &st { m_session.settings };
    const SkFont label { Font(12.f) }, small { Font(11.f) }, bold { Font(12.f, Weight::Semibold) };
    const auto rowLabel { [&](const char *text, const SkRect &row){
        DrawText(c, text, LabelRight, CenterBaseline(label, row.top(), row.height()), label, Text, Align::Right);
    } };

    DrawText(c, "Editing", 24.f, contentTop() + 10.f, bold, Text);
    rowLabel("Right Mouse Button:", r.rightButton);
    DrawPopup(c, r.rightButton, RightButtonTitle(st.rightButton));

    const char *what { nullptr }, *more { nullptr };

    switch (st.rightButton)
    {
    case Settings::RightButton::Tool:
        what = "A right-click in the Tracks area uses the Right-click tool,";
        more = "chosen in the third Tool menu of the Tracks area's bar.";
        break;
    case Settings::RightButton::ToolMenu:
        what = "A right-click in the Tracks area opens the Tool menu at the";
        more = "pointer: the tool chosen becomes the Left-click tool.";
        break;
    case Settings::RightButton::ShortcutMenu:
        what = "A right-click opens the shortcut menu of what's under the pointer.";
        break;
    case Settings::RightButton::ToolAndShortcutMenu:
        what = "A right-click in the Tracks area opens the Tool menu and, below";
        more = "it, the shortcut menu of what's under the pointer.";
        break;
    }

    DrawText(c, what, ControlLeft, r.rightButton.bottom() + 16.f, small, TextSecondary);

    if (more)
        DrawText(c, more, ControlLeft, r.rightButton.bottom() + 31.f, small, TextSecondary);

    DrawText(c, "Catch", 24.f, r.catchPlay.top() - 12.f, bold, Text);
    rowLabel("Catch:", r.catchPlay);
    DrawCheckbox(c, r.catchPlay, st.catchOnPlay, "When playback starts");
    DrawCheckbox(c, r.catchMove, st.catchOnMove, "When the playhead is moved");

    const float y { r.catchMove.bottom() + 18.f };
    DrawText(c, "Catch makes the Tracks area and the Piano Roll follow the playhead (their Catch buttons, or `).", 24.f, y, small, TextSecondary);
    DrawText(c, "Scrolling one of them by hand while playing turns its Catch off; these turn it on again.", 24.f, y + 15.f, small, TextSecondary);
    (void)s;
}

bool SettingsView::pressGeneral(const SkPoint &p, const Rects &r)
{
    const auto in = [&p](const SkRect &rect){ return rect.contains(p.x(), p.y()); };
    Settings &st { m_session.settings };
    using RB = Settings::RightButton;

    if (in(r.rightButton) && showMenu)
    {
        std::vector<MenuItem> items;

        for (const RB b : { RB::Tool, RB::ToolMenu, RB::ShortcutMenu, RB::ToolAndShortcutMenu })
            items.push_back({ RightButtonTitle(b), [this, b]{
                m_session.settings.rightButton = b;
                m_session.settings.save();
                m_session.onSettingsChanged.notify();
                redraw();
            }, true, st.rightButton == b });

        showMenu(items, r.rightButton);
        return false;
    }

    if (in(r.catchPlay))
        st.catchOnPlay = !st.catchOnPlay;
    else if (in(r.catchMove))
        st.catchOnMove = !st.catchOnMove;
    else
        return false;

    return true;
}

void SettingsView::drawAutomation(SkCanvas &c, const SkSize &s, const Rects &r)
{
    const Settings &st { m_session.settings };
    const SkFont label { Font(12.f) }, small { Font(11.f) };
    const auto rowLabel { [&](const char *text, const SkRect &row){
        DrawText(c, text, AutoLabelRight, CenterBaseline(label, row.top(), row.height()), label, Text, Align::Right);
    } };

    using Move = Settings::MoveAutomation;
    rowLabel("Move Track Automation with Regions:", r.moveAuto);
    DrawPopup(c, r.moveAuto, st.moveAutomation == Move::Never ? "Never" : st.moveAutomation == Move::Always ? "Always" : "Ask");
    DrawCheckbox(c, r.trails, st.automationTrails, "Include trails, if possible", st.moveAutomation != Move::Never);

    rowLabel("Snap Automation:", r.snapAuto);
    DrawCheckbox(c, r.snapAuto, st.snapAutomation, "Active");
    DrawPopup(c, r.snapGrid, SnapGridTitle(st.snapAutomationNote, st.snapAutomationTriplet), st.snapAutomation);

    // The steppers: ⌄ value ⌃, in a field
    const auto stepper { [&](const SkRect &field, const SkRect &down, const SkRect &up, int value, const char *unit, bool enabled) {
        FillRRect(c, field, 5.f, FieldFill);
        const SkColor ink { enabled ? Text : GlyphDisabled };
        DrawText(c, std::to_string(value), field.centerX(), CenterBaseline(label, field.top(), field.height()), label, ink, Align::Center);

        for (const bool isUp : { false, true })
        {
            const SkRect arrow { isUp ? up : down };
            SkPaint pen;
            pen.setAntiAlias(true);
            pen.setStyle(SkPaint::kStroke_Style);
            pen.setStrokeWidth(1.3f);
            pen.setStrokeCap(SkPaint::kRound_Cap);
            pen.setColor(enabled ? TextSecondary : GlyphDisabled);
            const float ax { arrow.centerX() }, ay { arrow.centerY() }, d { isUp ? 2.f : -2.f };
            c.drawLine(ax - 4.f, ay + d, ax, ay - d, pen);
            c.drawLine(ax, ay - d, ax + 4.f, ay + d, pen);
        }

        DrawText(c, unit, field.right() + 8.f, CenterBaseline(label, field.top(), field.height()), label, enabled ? Text : GlyphDisabled);
    } };

    rowLabel("Snap Offset:", r.offset);
    stepper(r.offset, r.offsetDown, r.offsetUp, st.snapAutomationOffset, "Ticks", st.snapAutomation);
    rowLabel("Ramp Time:", r.ramp);
    stepper(r.ramp, r.rampDown, r.rampUp, st.automationRampMs, "ms", true);

    rowLabel("Write Mode Changes To:", r.writeTo);
    DrawPopup(c, r.writeTo, AutoModeTitle(st.writeModeChangesTo));

    rowLabel("Write Automation For:", r.wVolume);
    DrawCheckbox(c, r.wVolume, st.writeVolume, "Volume");
    DrawCheckbox(c, r.wPan, st.writePan, "Pan");
    DrawCheckbox(c, r.wMute, st.writeMute, "Mute");
    DrawCheckbox(c, r.wSend, st.writeSend, "Send");
    DrawCheckbox(c, r.wPlugin, st.writePlugin, "Plug-in");

    const float y { r.wMute.bottom() + 18.f };
    DrawText(c, "Ramp Time: how long Touch takes to go back to the automation that was there, and moved", 24.f, y, small, TextSecondary);
    DrawText(c, "regions' automation to what follows them. Shift-click the arrows: ten at a time.", 24.f, y + 15.f, small, TextSecondary);
    (void)s;
}

bool SettingsView::pressAutomation(const SkPoint &p, const Rects &r)
{
    const auto in = [&p](const SkRect &rect){ return rect.contains(p.x(), p.y()); };
    Settings &st { m_session.settings };
    const int times { Shift() ? 10 : 1 };
    using Move = Settings::MoveAutomation;

    if (in(r.moveAuto) && showMenu)
    {
        std::vector<MenuItem> items;

        for (const auto &[move, title] : { std::pair { Move::Never, "Never" }, std::pair { Move::Always, "Always" }, std::pair { Move::Ask, "Ask" } })
            items.push_back({ title, [this, move]{ m_session.settings.moveAutomation = move; m_session.settings.save(); redraw(); }, true, st.moveAutomation == move });

        showMenu(items, r.moveAuto);
        return false;
    }

    if (in(r.snapGrid) && st.snapAutomation && showMenu)
    {
        // Like Logic's Snap Automation submenu: the zoom's grid, a bar, note values, then triplets
        std::vector<MenuItem> items;
        const auto add { [&](int note, bool triplet) {
            items.push_back({ SnapGridTitle(note, triplet), [this, note, triplet]{
                m_session.settings.snapAutomationNote = note;
                m_session.settings.snapAutomationTriplet = triplet;
                m_session.settings.save();
                redraw();
            }, true, st.snapAutomationNote == note && (note <= 1 || st.snapAutomationTriplet == triplet) });
        } };

        add(0, false);
        add(1, false);

        for (const int note : { 2, 4, 8, 16, 32, 64 })
            add(note, false);

        items.push_back({});

        for (const int note : { 2, 4, 8, 16, 32, 64 })
            add(note, true);

        showMenu(items, r.snapGrid);
        return false;
    }

    if (in(r.writeTo) && showMenu)
    {
        std::vector<MenuItem> items;

        for (const AutoMode mode : { AutoMode::Read, AutoMode::Touch, AutoMode::Latch })
            items.push_back({ AutoModeTitle(mode), [this, mode]{ m_session.settings.writeModeChangesTo = mode; m_session.settings.save(); redraw(); },
                              true, st.writeModeChangesTo == mode });

        showMenu(items, r.writeTo);
        return false;
    }

    if (in(r.trails) && st.moveAutomation != Move::Never)
        st.automationTrails = !st.automationTrails;
    else if (in(r.snapAuto))
        st.snapAutomation = !st.snapAutomation;
    else if (in(r.offsetDown) && st.snapAutomation)
        st.snapAutomationOffset = std::max(-960, st.snapAutomationOffset - times);
    else if (in(r.offsetUp) && st.snapAutomation)
        st.snapAutomationOffset = std::min(960, st.snapAutomationOffset + times);
    else if (in(r.offset) && st.snapAutomation && doubleClick())
        st.snapAutomationOffset = 0;
    else if (in(r.rampDown))
        st.automationRampMs = std::max(0, st.automationRampMs - 10 * times);
    else if (in(r.rampUp))
        st.automationRampMs = std::min(2000, st.automationRampMs + 10 * times);
    else if (in(r.ramp) && doubleClick())
        st.automationRampMs = 200;
    else if (in(r.wVolume))
        st.writeVolume = !st.writeVolume;
    else if (in(r.wPan))
        st.writePan = !st.writePan;
    else if (in(r.wMute))
        st.writeMute = !st.writeMute;
    else if (in(r.wSend))
        st.writeSend = !st.writeSend;
    else if (in(r.wPlugin))
        st.writePlugin = !st.writePlugin;
    else
        return false;

    return true;
}

void SettingsView::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKCanvas::pointerMoveEvent(e);

    if (m_draggingDelay)
        dragDelay();
}

void SettingsView::dragDelay() noexcept
{
    const Rects r { rects(size()) };
    const float t { std::clamp((pointerPos().x() - r.slider.left() - 8.f) / (r.slider.width() - 16.f), 0.f, 1.f) };
    setDelay(int(std::lround(t * float(2 * MaxDelay))) - MaxDelay);
}

/* ---------------------------------------- SettingsWindow --------------------------------------- */

SettingsWindow::SettingsWindow(Session &session) noexcept : ToolWindow("Settings", 640, 430), m_view(session, &body)
{
    setMinSize(SkISize::Make(600, 430));
    setKeyboardFocusable(true);
    m_anchor.layout().setPositionType(YGPositionTypeAbsolute);
    m_anchor.layout().setWidth(1.f);
    m_anchor.layout().setHeight(1.f);
    m_view.onTitle = [this](const std::string &title){ setWindowTitle(title); };

    m_timer.setCallback([this](CZTimer*){
        if (auto fn { std::move(m_pending) })
        {
            m_pending = {};
            fn();
        }
    });

    // The measured latency changes as PipeWire settles
    m_refresh.setCallback([this](CZTimer *timer){
        if (!mapped())
            return;

        if (m_view.pane() == SettingsView::Pane::Audio)
            m_view.redraw();
        else if (m_view.pane() == SettingsView::Pane::Midi)
            m_view.refreshMidi();

        timer->start(500);
    });

    m_view.showMenu = [this](const std::vector<MenuItem> &items, const SkRect &below){
        // Below the popup, in the window's coordinates
        const SkIRect view { m_view.worldRect() };
        const SkIRect rect { SkIRect::MakeXYWH(view.x() - worldRect().x() + int(below.left()), view.y() - worldRect().y() + int(below.top()),
                                               int(below.width()), int(below.height())) };

        // The popup pressed again while its menu is shown: it only closes
        if (!m_menuGuard.open(rect))
            return;

        m_menu.clear();

        for (const MenuItem &item : items)
        {
            if (item.title.empty())
            {
                m_menu.addDivider();
                continue;
            }

            auto run { item.run };
            m_menu.addAction(item.title, [this, run]{
                if (!run)
                    return;

                // Not from inside the menu's own click
                m_pending = run;
                m_timer.start(0);
            }, item.enabled && item.run).setChecked(item.checked);
        }

        // On the next turn of the loop, after the press
        m_pending = [this, rect]{
            m_menu.popup(m_anchor);
            m_menu.setAnchorRect(rect);
        };
        m_timer.start(0);
    };
}

void SettingsWindow::open(SettingsView::Pane pane) noexcept
{
    m_view.show(pane);
    setMapped(true);
    setKeyboardFocus(true);
    m_refresh.start(500);
}

void SettingsWindow::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    ToolWindow::keyboardKeyEvent(e);

    if (!e.isPressed)
        return;

    if (e.code == KEY_ESC)
        setMapped(false);
    else if ((e.code == KEY_ENTER || e.code == KEY_KPENTER) && m_view.dirty())
        m_view.apply();
}

}
