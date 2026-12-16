#include <UI/ProjectSettings.h>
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

static constexpr SkColor PaneSelected { 0xFF4C4C4C };
static constexpr SkColor FieldFill    { 0xFF262626 };
static constexpr SkColor SliderFill   { 0xFF2F7BEA };

static constexpr float ToolbarHeight { 64.f }, LabelRight { 196.f }, ControlLeft { 206.f }, RowStep { 36.f }, ContentTop { 92.f };
static constexpr float VolumeFloor { -60.f }; // The slider's left end above -∞
static constexpr int SampleRates[] { 44100, 48000, 88200, 96000, 176400, 192000 };

static std::string RateTitle(int rate)
{
    char text[32];

    if (rate % 1000 == 0)
        std::snprintf(text, sizeof(text), "%d kHz", rate / 1000);
    else
        std::snprintf(text, sizeof(text), "%.1f kHz", double(rate) / 1000.0);

    return text;
}

static std::string DbTitle(float db)
{
    if (db <= MinGainDb)
        return "-∞";

    char text[16];
    std::snprintf(text, sizeof(text), "%+.1f", double(db));
    return db == 0.f ? std::string("0.0") : std::string(text);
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

// Smart Tempo's glyph: a metronome
static void DrawMetronome(SkCanvas &c, float cx, float cy, SkColor color)
{
    SkPaint pen;
    pen.setAntiAlias(true);
    pen.setColor(color);
    pen.setStyle(SkPaint::kStroke_Style);
    pen.setStrokeWidth(1.8f);
    pen.setStrokeJoin(SkPaint::kRound_Join);
    pen.setStrokeCap(SkPaint::kRound_Cap);
    SkPathBuilder body;
    body.moveTo(cx - 4.f, cy - 10.f); body.lineTo(cx + 4.f, cy - 10.f); body.lineTo(cx + 9.f, cy + 10.f); body.lineTo(cx - 9.f, cy + 10.f); body.close();
    c.drawPath(body.detach(), pen);
    c.drawLine(cx, cy + 6.f, cx + 7.f, cy - 9.f, pen);
}

ProjectSettingsView::ProjectSettingsView(Session &session, AKNode *parent) noexcept : AKCanvas(parent), m_session(session)
{
    layout().setFlex(1.f);
    QuickHelp::Set(this, "Project Settings", "Saved with the project. General: the tempo, the time signature, the key, and Project End, where playback stops. "
                   "Smart Tempo: what imported audio does to the tempo. Metronome: when it clicks, and how loud. Audio: the sample rate (changing it converts the project's audio) and the playback volume.");

    // The tempo or the end may change from the LCD, the Mixer or undo while it's shown
    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Tempo | Project::Regions | Project::MixerCh | Project::Meta))
            redraw();
    });
}

void ProjectSettingsView::show(Pane pane) noexcept
{
    m_draggingVolume = m_draggingClick = false;
    select(pane);
}

void ProjectSettingsView::select(Pane pane) noexcept
{
    m_pane = pane;

    if (onTitle)
        onTitle(pane == Pane::General ? "General" : pane == Pane::SmartTempo ? "Smart Tempo" : pane == Pane::Metronome ? "Metronome" : "Audio");

    redraw();
}

ProjectSettingsView::Rects ProjectSettingsView::rects(const SkSize &s) const noexcept
{
    Rects r;
    const float cx { s.width() * 0.5f };
    r.general = SkRect::MakeXYWH(cx - 179.f, 6.f, 76.f, ToolbarHeight - 12.f);
    r.smartTempo = SkRect::MakeXYWH(cx - 99.f, 6.f, 104.f, ToolbarHeight - 12.f);
    r.metronome = SkRect::MakeXYWH(cx + 9.f, 6.f, 90.f, ToolbarHeight - 12.f);
    r.audio = SkRect::MakeXYWH(cx + 103.f, 6.f, 76.f, ToolbarHeight - 12.f);

    const float y { ContentTop };
    r.tempo = SkRect::MakeXYWH(ControlLeft, y, 96.f, 24.f);
    r.sigNum = SkRect::MakeXYWH(ControlLeft, y + RowStep, 56.f, 24.f);
    r.sigDen = SkRect::MakeXYWH(ControlLeft + 74.f, y + RowStep, 56.f, 24.f);
    r.keyRoot = SkRect::MakeXYWH(ControlLeft, y + RowStep * 2.f, 64.f, 24.f);
    r.keyMode = SkRect::MakeXYWH(ControlLeft + 70.f, y + RowStep * 2.f, 90.f, 24.f);
    r.end = SkRect::MakeXYWH(ControlLeft, y + RowStep * 3.f, 96.f, 24.f);

    for (auto [field, down, up] : { std::tuple { &r.tempo, &r.tempoDown, &r.tempoUp }, std::tuple { &r.end, &r.endDown, &r.endUp } })
    {
        *down = SkRect::MakeXYWH(field->left(), field->top(), 22.f, field->height());
        *up = SkRect::MakeXYWH(field->right() - 22.f, field->top(), 22.f, field->height());
    }

    r.tempoMode = SkRect::MakeXYWH(ControlLeft + 60.f, y, 180.f, 24.f);
    r.follow = SkRect::MakeXYWH(ControlLeft + 60.f, y + RowStep, 180.f, 24.f);
    r.simple = SkRect::MakeXYWH(ControlLeft, y, 240.f, 22.f);
    r.whileRecording = SkRect::MakeXYWH(ControlLeft + 18.f, y + 30.f, 240.f, 22.f);
    r.onlyCountIn = SkRect::MakeXYWH(ControlLeft + 36.f, y + 56.f, 240.f, 22.f);
    r.whilePlaying = SkRect::MakeXYWH(ControlLeft + 18.f, y + 82.f, 240.f, 22.f);
    r.clickVolume = SkRect::MakeXYWH(ControlLeft, y + 124.f, 170.f, 24.f);
    r.clickValue = SkRect::MakeXYWH(r.clickVolume.right() + 10.f, r.clickVolume.top() + 1.f, 56.f, 22.f);
    r.rate = SkRect::MakeXYWH(ControlLeft, y, 140.f, 24.f);
    r.volume = SkRect::MakeXYWH(ControlLeft, y + RowStep * 2.5f, 170.f, 24.f);
    r.volumeValue = SkRect::MakeXYWH(r.volume.right() + 10.f, r.volume.top() + 1.f, 56.f, 22.f);
    return r;
}

void ProjectSettingsView::draw(SkCanvas &c, const SkSize &s)
{
    const Rects r { rects(s) };
    const Project &p { m_session.project };
    const ProjectState &st { p.state() };
    const SkFont label { Font(12.f) }, small { Font(11.f) };
    const auto rowLabel { [&](const char *text, const SkRect &row){
        DrawText(c, text, LabelRight, CenterBaseline(label, row.top(), row.height()), label, Text, Align::Right);
    } };

    /* The toolbar */
    FillRect(c, SkRect::MakeWH(s.width(), ToolbarHeight), 0xFF2E2E2E);
    FillRect(c, SkRect::MakeXYWH(0.f, ToolbarHeight, s.width(), 1.f), Divider);

    for (const Pane pane : { Pane::General, Pane::SmartTempo, Pane::Metronome, Pane::Audio })
    {
        const SkRect button { pane == Pane::General ? r.general : pane == Pane::SmartTempo ? r.smartTempo : pane == Pane::Metronome ? r.metronome : r.audio };
        const bool shown { m_pane == pane };

        if (shown)
            FillRRect(c, button, 6.f, PaneSelected);

        const SkColor glyph { shown ? SkColor(0xFF4FA3FF) : Glyph };

        if (pane == Pane::General)
            DrawSwitchGlyph(c, button.centerX(), button.top() + 18.f, glyph);
        else if (pane == Pane::SmartTempo || pane == Pane::Metronome)
            DrawMetronome(c, button.centerX(), button.top() + 18.f, glyph);
        else
            DrawSpeaker(c, button.centerX(), button.top() + 18.f, glyph);

        DrawText(c, pane == Pane::General ? "General" : pane == Pane::SmartTempo ? "Smart Tempo" : pane == Pane::Metronome ? "Metronome" : "Audio", button.centerX(), button.bottom() - 6.f, small, shown ? Text : TextSecondary, Align::Center);
    }

    // A value in a field, with ⌄ and ⌃ either side (like the Automation settings')
    const auto stepper { [&](const SkRect &field, const SkRect &down, const SkRect &up, const std::string &value, const char *unit) {
        FillRRect(c, field, 5.f, FieldFill);
        DrawText(c, value, field.centerX(), CenterBaseline(label, field.top(), field.height()), label, Text, Align::Center);

        for (const bool isUp : { false, true })
        {
            const SkRect arrow { isUp ? up : down };
            SkPaint pen;
            pen.setAntiAlias(true);
            pen.setStyle(SkPaint::kStroke_Style);
            pen.setStrokeWidth(1.3f);
            pen.setStrokeCap(SkPaint::kRound_Cap);
            pen.setColor(TextSecondary);
            const float ax { arrow.centerX() }, ay { arrow.centerY() }, d { isUp ? 2.f : -2.f };
            c.drawLine(ax - 4.f, ay + d, ax, ay - d, pen);
            c.drawLine(ax, ay - d, ax + 4.f, ay + d, pen);
        }

        DrawText(c, unit, field.right() + 8.f, CenterBaseline(label, field.top(), field.height()), label, Text);
    } };

    if (m_pane == Pane::General)
    {
        char tempo[16];
        std::snprintf(tempo, sizeof(tempo), "%.1f", p.tempo());
        rowLabel("Tempo:", r.tempo);
        stepper(r.tempo, r.tempoDown, r.tempoUp, tempo, "bpm");

        rowLabel("Time Signature:", r.sigNum);
        DrawPopup(c, r.sigNum, std::to_string(st.sigNum));
        DrawText(c, "/", (r.sigNum.right() + r.sigDen.left()) * 0.5f, CenterBaseline(label, r.sigNum.top(), r.sigNum.height()), label, Text, Align::Center);
        DrawPopup(c, r.sigDen, std::to_string(st.sigDen));

        rowLabel("Key Signature:", r.keyRoot);
        const std::string key { Project::KeyName(st.keyRoot, false) };
        DrawPopup(c, r.keyRoot, key.substr(0, key.find(' ')));
        DrawPopup(c, r.keyMode, st.keyMinor ? "minor" : "major");

        rowLabel("Project End:", r.end);
        stepper(r.end, r.endDown, r.endUp, std::to_string(p.projectEndBars() + 1), "bar");

        const float y { r.end.bottom() + 22.f };
        DrawText(c, "Playback stops at Project End (unless recording, or with the cycle on), and looped regions", 24.f, y, small, TextSecondary);
        DrawText(c, "with nothing after them repeat up to it. It's never before the end of the last region.", 24.f, y + 15.f, small, TextSecondary);
        DrawText(c, "Shift-click the arrows: tenths of a bpm, or ten bars at a time.", 24.f, y + 30.f, small, TextSecondary);
        return;
    }

    if (m_pane == Pane::SmartTempo)
    {
        const auto wideLabel { [&](const char *text, const SkRect &row){
            DrawText(c, text, row.left() - 10.f, CenterBaseline(label, row.top(), row.height()), label, Text, Align::Right);
        } };

        wideLabel("Project Tempo Mode:", r.tempoMode);
        DrawPopup(c, r.tempoMode, st.tempoMode == TempoMode::Keep ? "Keep Project Tempo" : st.tempoMode == TempoMode::Adapt ? "Adapt Project Tempo" : "Automatic");
        wideLabel("Set imported audio to Flex & Follow:", r.follow);
        DrawPopup(c, r.follow, st.followImported ? "On" : "Off");

        const float y { r.follow.bottom() + 22.f };
        DrawText(c, "Smart Tempo finds the tempo of audio you import. Keep: the project keeps its tempo (with Flex & Follow,", 24.f, y, small, TextSecondary);
        DrawText(c, "the audio is stretched to it). Adapt: the project takes the audio's tempo, its first downbeat on a bar.", 24.f, y + 15.f, small, TextSecondary);
        DrawText(c, "Automatic: Adapt while the project has nothing else in it, else Keep. Also in the LCD, under the tempo.", 24.f, y + 30.f, small, TextSecondary);
        return;
    }

    if (m_pane == Pane::Metronome)
    {
        // Logic's Project Settings › Metronome (here they're the app's, as the control bar's menu)
        const Settings &set { m_session.settings };
        rowLabel("Metronome:", r.simple);
        DrawCheckbox(c, r.simple, set.clickSimple, "Simple Mode");
        DrawCheckbox(c, r.whileRecording, set.clickWhileRecording, "Click while recording", !set.clickSimple);
        DrawCheckbox(c, r.onlyCountIn, set.clickOnlyCountIn, "Only during count-in", !set.clickSimple && set.clickWhileRecording);
        DrawCheckbox(c, r.whilePlaying, set.clickWhilePlaying, "Click while playing", !set.clickSimple);

        rowLabel("Volume:", r.clickVolume);
        const float midY { r.clickVolume.centerY() };
        FillRRect(c, SkRect::MakeLTRB(r.clickVolume.left(), midY - 2.f, r.clickVolume.right(), midY + 2.f), 2.f, 0xFF2A2A2A);
        const float t { (set.clickVolumeDb + 40.f) / 46.f };
        const float knob { r.clickVolume.left() + 8.f + (r.clickVolume.width() - 16.f) * t };
        FillRRect(c, SkRect::MakeLTRB(r.clickVolume.left(), midY - 2.f, knob, midY + 2.f), 2.f, SliderFill);
        SkPaint k;
        k.setAntiAlias(true);
        k.setColor(0xFFE6E6E6);
        c.drawCircle(knob, midY, 7.f, k);
        FillRRect(c, r.clickValue, 4.f, FieldFill);
        DrawText(c, DbTitle(set.clickVolumeDb), r.clickValue.right() - 6.f, CenterBaseline(label, r.clickValue.top(), r.clickValue.height()), label, Text, Align::Right);
        DrawText(c, "dB", r.clickValue.right() + 8.f, CenterBaseline(label, r.clickValue.top(), r.clickValue.height()), label, Text);
        DrawText(c, "Simple Mode clicks whenever the metronome is on (K). The count-in always clicks. Also in the menu", 24.f, r.clickVolume.bottom() + 22.f, small, TextSecondary);
        DrawText(c, "of the metronome's button in the control bar. Double-click the slider: 0 dB.", 24.f, r.clickVolume.bottom() + 37.f, small, TextSecondary);
        return;
    }

    rowLabel("Sample Rate:", r.rate);
    DrawPopup(c, r.rate, RateTitle(p.sampleRate()));
    DrawText(c, "Changing it converts the project: its audio is resampled,", ControlLeft, r.rate.bottom() + 16.f, small, TextSecondary);
    DrawText(c, "and everything keeps its time. An undo step.", ControlLeft, r.rate.bottom() + 31.f, small, TextSecondary);

    // Playback Volume: the Stereo Out's fader, in dB from -∞ (left) to +6
    rowLabel("Playback Volume:", r.volume);
    const float midY { r.volume.centerY() };
    FillRRect(c, SkRect::MakeLTRB(r.volume.left(), midY - 2.f, r.volume.right(), midY + 2.f), 2.f, 0xFF2A2A2A);
    const float db { st.masterGainDb };
    const float t { db <= MinGainDb ? 0.f : std::clamp((db - VolumeFloor) / (MaxGainDb - VolumeFloor), 0.f, 1.f) };
    const float knob { r.volume.left() + 8.f + (r.volume.width() - 16.f) * t };
    FillRRect(c, SkRect::MakeLTRB(r.volume.left(), midY - 2.f, knob, midY + 2.f), 2.f, SliderFill);
    const float zero { r.volume.left() + 8.f + (r.volume.width() - 16.f) * (-VolumeFloor / (MaxGainDb - VolumeFloor)) };
    FillRect(c, SkRect::MakeXYWH(zero - 0.5f, midY + 5.f, 1.f, 4.f), TextSecondary);
    SkPaint k;
    k.setAntiAlias(true);
    k.setColor(0xFFE6E6E6);
    c.drawCircle(knob, midY, 7.f, k);

    FillRRect(c, r.volumeValue, 4.f, FieldFill);
    DrawText(c, DbTitle(db), r.volumeValue.right() - 6.f, CenterBaseline(label, r.volumeValue.top(), r.volumeValue.height()), label, Text, Align::Right);
    DrawText(c, "dB", r.volumeValue.right() + 8.f, CenterBaseline(label, r.volumeValue.top(), r.volumeValue.height()), label, Text);
    DrawText(c, "The Stereo Out's volume (its fader in the Mixer).", ControlLeft, r.volume.bottom() + 16.f, small, TextSecondary);
    DrawText(c, "Double-click the slider: 0 dB.", ControlLeft, r.volume.bottom() + 31.f, small, TextSecondary);
}

void ProjectSettingsView::setVolume(float db) noexcept
{
    m_session.project.setMasterGain(db);
    redraw();
}

void ProjectSettingsView::dragVolume() noexcept
{
    const Rects r { rects(size()) };
    const float t { std::clamp((pointerPos().x() - r.volume.left() - 8.f) / (r.volume.width() - 16.f), 0.f, 1.f) };
    setVolume(t <= 0.f ? MinGainDb : std::round((VolumeFloor + t * (MaxGainDb - VolumeFloor)) * 10.f) / 10.f);
}

void ProjectSettingsView::dragClickVolume() noexcept
{
    const Rects r { rects(size()) };
    const float t { std::clamp((pointerPos().x() - r.clickVolume.left() - 8.f) / (r.clickVolume.width() - 16.f), 0.f, 1.f) };
    m_session.settings.clickVolumeDb = std::round((-40.f + t * 46.f) * 2.f) / 2.f;
    m_session.applyMetronome();
    redraw();
}

void ProjectSettingsView::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    if (!e.pressed)
    {
        if (m_draggingVolume || m_draggingClick)
        {
            m_draggingVolume = m_draggingClick = false;
            grabPointer(false);
        }

        return;
    }

    const SkPoint pos { pointerPos() };
    const Rects r { rects(size()) };
    const auto in = [&pos](const SkRect &rect){ return rect.contains(pos.x(), pos.y()); };
    Project &p { m_session.project };
    const ProjectState &st { p.state() };

    if (in(r.general))
        return select(Pane::General);

    if (in(r.audio))
        return select(Pane::Audio);

    if (in(r.smartTempo))
        return select(Pane::SmartTempo);

    if (in(r.metronome))
        return select(Pane::Metronome);

    if (m_pane == Pane::Metronome)
    {
        Settings &set { m_session.settings };
        const auto toggle { [&](bool &field){ field = !field; m_session.applyMetronome(); redraw(); } };

        if (in(r.simple))
            toggle(set.clickSimple);
        else if (in(r.whileRecording) && !set.clickSimple)
            toggle(set.clickWhileRecording);
        else if (in(r.onlyCountIn) && !set.clickSimple && set.clickWhileRecording)
            toggle(set.clickOnlyCountIn);
        else if (in(r.whilePlaying) && !set.clickSimple)
            toggle(set.clickWhilePlaying);
        else if (in(r.clickVolume))
        {
            if (doubleClick())
            {
                set.clickVolumeDb = 0.f;
                m_session.applyMetronome();
                redraw();
                return;
            }

            m_draggingClick = true;
            grabPointer(true);
            dragClickVolume();
        }

        return;
    }

    if (m_pane == Pane::SmartTempo)
    {
        if (in(r.tempoMode) && showMenu)
        {
            std::vector<MenuItem> items;

            for (const auto &[name, mode] : { std::pair { "Keep Project Tempo", TempoMode::Keep }, std::pair { "Adapt Project Tempo", TempoMode::Adapt },
                                              std::pair { "Automatic", TempoMode::Auto } })
                items.push_back({ name, [this, mode]{ m_session.project.setTempoMode(mode); redraw(); }, true, st.tempoMode == mode });

            showMenu(items, r.tempoMode);
        }
        else if (in(r.follow) && showMenu)
        {
            std::vector<MenuItem> items;

            for (const bool on : { false, true })
                items.push_back({ on ? "On" : "Off", [this, on]{ m_session.project.setFollowImported(on); redraw(); }, true, st.followImported == on });

            showMenu(items, r.follow);
        }

        return;
    }

    if (m_pane == Pane::General)
    {
        if (in(r.tempoDown) || in(r.tempoUp))
        {
            const double step { (Shift() ? 0.1 : 1.0) * (in(r.tempoUp) ? 1.0 : -1.0) };
            p.setTempo(std::round((p.tempo() + step) * 10.0) / 10.0);
        }
        else if (in(r.tempo) && doubleClick())
            p.setTempo(120.0);
        else if (in(r.endDown) || in(r.endUp))
            p.setProjectEnd(std::max(1, p.projectEndBars() + (Shift() ? 10 : 1) * (in(r.endUp) ? 1 : -1)));
        else if (in(r.end) && doubleClick())
            p.setProjectEnd(0);
        else if (in(r.sigNum) && showMenu)
        {
            std::vector<MenuItem> items;

            for (int num = 1; num <= 16; num++)
                items.push_back({ std::to_string(num), [this, num]{ m_session.project.setSignature(num, m_session.project.state().sigDen); }, true, st.sigNum == num });

            showMenu(items, r.sigNum);
        }
        else if (in(r.sigDen) && showMenu)
        {
            std::vector<MenuItem> items;

            for (const int den : { 2, 4, 8, 16 })
                items.push_back({ std::to_string(den), [this, den]{ m_session.project.setSignature(m_session.project.state().sigNum, den); }, true, st.sigDen == den });

            showMenu(items, r.sigDen);
        }
        else if (in(r.keyRoot) && showMenu)
        {
            std::vector<MenuItem> items;

            for (int root = 0; root < 12; root++)
            {
                const std::string name { Project::KeyName(root, false) };
                items.push_back({ name.substr(0, name.find(' ')), [this, root]{ m_session.project.setKey(root, m_session.project.state().keyMinor); }, true, st.keyRoot == root });
            }

            showMenu(items, r.keyRoot);
        }
        else if (in(r.keyMode) && showMenu)
        {
            std::vector<MenuItem> items;

            for (const bool minor : { false, true })
                items.push_back({ minor ? "minor" : "major", [this, minor]{ m_session.project.setKey(m_session.project.state().keyRoot, minor); }, true, st.keyMinor == minor });

            showMenu(items, r.keyMode);
        }

        redraw();
        return;
    }

    if (in(r.rate) && showMenu)
    {
        std::vector<MenuItem> items;

        for (const int rate : SampleRates)
            items.push_back({ RateTitle(rate), [this, rate]{ m_session.project.setSampleRate(rate); redraw(); }, true, p.sampleRate() == rate });

        showMenu(items, r.rate);
    }
    else if (in(r.volume))
    {
        if (doubleClick())
            return setVolume(0.f);

        m_draggingVolume = true;
        grabPointer(true);
        dragVolume();
    }
}

void ProjectSettingsView::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKCanvas::pointerMoveEvent(e);

    if (m_draggingVolume)
        dragVolume();
    else if (m_draggingClick)
        dragClickVolume();
}

/* ------------------------------------ ProjectSettingsWindow ------------------------------------ */

ProjectSettingsWindow::ProjectSettingsWindow(Session &session) noexcept : ToolWindow("Project Settings", 600, 330), m_view(session, &body)
{
    setMinSize(SkISize::Make(560, 330));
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
                m_pending = [this, run]{ run(); m_view.redraw(); };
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

void ProjectSettingsWindow::open(ProjectSettingsView::Pane pane) noexcept
{
    m_view.show(pane);
    setMapped(true);
    setKeyboardFocus(true);
}

void ProjectSettingsWindow::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    ToolWindow::keyboardKeyEvent(e);

    if (e.isPressed && e.code == KEY_ESC)
        setMapped(false);
}

}
