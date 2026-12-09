#include <UI/QuickHelp.h>
#include <CZ/skia/core/SkBitmap.h>
#include <CZ/Marco/MScreen.h>
#include <CZ/Marco/MApp.h>
#include <CZ/AK/AKTheme.h>
#include <UI/TracksArea.h>
#include <CZ/AK/AKApp.h>
#include <CZ/Core/CZMouseSettings.h>
#include <CZ/Core/CZTime.h>
#include <CZ/Core/Events/CZLayoutEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkRRect.h>
#include <algorithm>
#include <cmath>

using namespace CZ;

namespace LV
{

using namespace Theme;

static const SkRegion NoInput;

static void StyleText(AKText &text, float size, SkColor color, Weight weight = Weight::Regular) noexcept
{
    text.setFontSize(size);
    text.setTextColor(CZAdaptiveColor(color));
    text.setFontStyle(SkFontStyle(int(weight), SkFontStyle::kNormal_Width, SkFontStyle::kUpright_Slant));
    text.setInputRegion(&NoInput);
}

/* ------------------------------------------ ResizeGrip ----------------------------------------- */

ResizeGrip::ResizeGrip(AKNode *parent) noexcept : Canvas(parent)
{
    setCursor(CZCursorShape::ResizeRow);
}

void ResizeGrip::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    m_dragging = e.pressed;
    grabPointer(e.pressed);

    if (e.pressed)
    {
        m_startY = AKApp::Get()->pointer().pos().y();

        if (onBegin)
            onBegin();
    }
}

void ResizeGrip::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    Canvas::pointerMoveEvent(e);

    if (m_dragging && onDrag)
        onDrag(AKApp::Get()->pointer().pos().y() - m_startY);
}

/* ----------------------------------------- TrackHeader ----------------------------------------- */

TrackHeader::TrackHeader(Session &session, uint64_t trackId, AKNode *parent) noexcept :
    AKSolidColor(Header, parent),
    m_session(session),
    m_id(trackId)
{
    layout().setFlexDirection(YGFlexDirectionRow);
    layout().setAlignItems(YGAlignCenter);
    layout().setFlexShrink(0.f);
    layout().setPadding(YGEdgeRight, 12.f);

    m_numberBox.layout().setWidth(24.f);
    m_numberBox.layout().setFlexShrink(0.f);
    m_numberBox.layout().setJustifyContent(YGJustifyCenter);
    m_numberBox.setInputRegion(&NoInput);
    StyleText(m_number, 11.f, Text);

    m_icon.layout().setWidth(40.f);
    m_icon.layout().setHeight(30.f);
    m_icon.layout().setMargin(YGEdgeLeft, 4.f);
    m_icon.layout().setMargin(YGEdgeRight, 10.f);

    m_column.layout().setFlex(1.f);
    m_column.layout().setMinWidth(0.f);
    m_column.layout().setGap(YGGutterRow, 6.f);
    StyleText(m_name, 12.5f, Text);
    m_name.setTruncates(true);
    m_name.layout().setHeight(16.f);

    m_nameEdit.setVisible(false);
    m_nameEdit.layout().setHeight(20.f);
    m_nameEdit.layout().setMargin(YGEdgeTop, -2.f);
    m_nameEdit.layout().setMargin(YGEdgeBottom, -2.f);
    m_nameEdit.onSubmit.subscribe(this, [this](const std::string &){ endRename(true); });
    m_nameEdit.onCancel.subscribe(this, [this]{ endRename(false); });
    m_session.onEndEditing.subscribe(this, [this]{ endRename(true); });

    m_controls.layout().setAlignItems(YGAlignCenter);

    for (Button *b : { &m_mute, &m_solo, &m_record, &m_monitor })
    {
        b->layout().setWidth(20.f);
        b->layout().setHeight(16.f);
        b->setRadius(3.f);
    }

    m_mute.setJoin(false, true);
    m_solo.setJoin(true, false);
    m_solo.layout().setMargin(YGEdgeLeft, 1.f);
    m_record.setJoin(false, true);
    m_record.layout().setMargin(YGEdgeLeft, 5.f);
    m_monitor.setJoin(true, false);
    m_monitor.layout().setMargin(YGEdgeLeft, 1.f);
    m_mute.setColors(HeaderButton, MuteOn);
    m_solo.setColors(HeaderButton, SoloOn);
    m_volume.layout().setFlex(1.f);
    m_volume.layout().setMargin(YGEdgeLeft, 12.f);
    m_volume.layout().setMargin(YGEdgeRight, 10.f);

    m_autoRow.layout().setHeight(AutoRow::Height);
    m_autoRow.layout().setMargin(YGEdgeRight, -4.f);
    m_autoRow.setVisible(m_session.project.autoView());

    m_separator.setInputRegion(&NoInput);
    m_separator.layout().setPositionType(YGPositionTypeAbsolute);
    m_separator.layout().setPosition(YGEdgeLeft, 0.f);
    m_separator.layout().setPosition(YGEdgeBottom, 0.f);
    m_separator.layout().setWidthPercent(100.f);
    m_separator.layout().setHeight(1.f);

    QuickHelp::Set(this, "Track Header", "Click to select the track. Right-click for its menu. Drag its bottom edge to make it taller or shorter.");
    QuickHelp::SetDynamic(&m_icon, [this]() -> HelpText {
        const Track *t { m_session.project.track(m_id) };
        return { "Track Icon", t && t->instrumentTrack() ? "Software instrument track: its MIDI regions play its instrument. Its color is the color of its regions."
                                                         : "Audio track. Its color is the color of its regions." };
    });
    QuickHelp::Set(&m_name, "Track Name", "Double-click to rename the track (or Shift-Return).");
    QuickHelp::Set(&m_mute, "Mute", "Silences the track. (M)");
    QuickHelp::Set(&m_solo, "Solo", "Plays only the soloed tracks. (S)");
    QuickHelp::Set(&m_record, "Record Enable", "Arms the track: Record records its input on it (on an instrument track, what you play on a MIDI keyboard). It blinks while armed and stays red while recording. "
                                               "With no track armed, the selected one records (its R shows a red letter). Option-click arms only this track.");
    QuickHelp::Set(&m_monitor, "Input Monitoring", "Lets you hear the track's input through its channel strip (with its plug-ins), whether or not it's armed. On an instrument track: MIDI keyboards play it even when it isn't selected.");
    QuickHelp::Set(&m_volume, "Volume", "The track's volume, with its level inside. Drag to change it; double-click or Option-click to go back to 0 dB.");
    QuickHelp::Set(&m_pan, "Pan", "Where the track sits between the left and right speakers. Drag up or down; double-click to center it.");
    QuickHelp::Set(&m_grip, "Track Height", "Drag to change the height of the track. With Shift, every track's.");

    // Its bottom edge resizes the track (every track with Shift)
    m_grip.layout().setPositionType(YGPositionTypeAbsolute);
    m_grip.layout().setPosition(YGEdgeLeft, 0.f);
    m_grip.layout().setPosition(YGEdgeBottom, 0.f);
    m_grip.layout().setWidthPercent(100.f);
    m_grip.layout().setHeight(ResizeGrip::Height);
    m_grip.onBegin = [this]{
        if (const Track *t { m_session.project.track(m_id) })
            m_gripStartHeight = t->height;
    };
    m_grip.onDrag = [this](float dy){ m_session.project.setTrackHeight(m_id, m_gripStartHeight + dy, Canvas::Shift()); };

    m_mute.onClick.subscribe(this, [this]{
        if (const Track *t { m_session.project.track(m_id) })
            m_session.project.setTrackMute(m_id, !t->mute);
    });

    m_solo.onClick.subscribe(this, [this]{
        if (const Track *t { m_session.project.track(m_id) })
            m_session.project.setTrackSolo(m_id, !t->solo);
    });

    m_record.onClick.subscribe(this, [this]{
        Project &p { m_session.project };
        const Track *t { p.track(m_id) };

        if (!t)
            return;

        // Option-click: only this track (as in Logic)
        if (Canvas::Alt())
            for (const uint64_t other : p.recordEnabledTracks())
                if (other != m_id)
                    p.setTrackRecordEnabled(other, false);

        p.setTrackRecordEnabled(m_id, Canvas::Alt() ? true : !t->recordEnabled);
    });

    m_monitor.onClick.subscribe(this, [this]{
        if (const Track *t { m_session.project.track(m_id) })
            m_session.project.setTrackInputMonitoring(m_id, !t->inputMonitoring);
    });

    m_volume.onChanged.subscribe(this, [this](float pos){ m_session.project.setTrackGain(m_id, FaderToDb(pos)); });
    m_volume.onTouch.subscribe(this, [this](bool down){ m_session.touchControl(m_id, { AutoTarget::Kind::Volume }, down); });
    m_pan.onTouch.subscribe(this, [this](bool down){ m_session.touchControl(m_id, { AutoTarget::Kind::Pan }, down); });
    m_volume.onReset.subscribe(this, [this]{ m_session.project.setTrackGain(m_id, 0.f); });
    m_pan.onChanged.subscribe(this, [this](float pan){ m_session.project.setTrackPan(m_id, pan); });
    sync();
}

void TrackHeader::sync() noexcept
{
    const Track *t { m_session.project.track(m_id) };

    if (!t)
        return;

    const bool selected { m_session.project.selectedTrackId() == m_id };
    layout().setHeight(m_session.project.laneHeight(*t));
    m_autoRow.setVisible(m_session.project.autoView());
    m_autoRow.redraw();
    setColor(CZAdaptiveColor(selected ? HeaderSelected : Header));
    m_number.setText(std::to_string(m_session.project.trackIndex(m_id) + 1));
    m_icon.setColor(ColorsFull[t->color % ColorCount]);
    m_icon.setKind(TrackIcon::KindOf(*t));

    if (!m_renaming)
        m_name.setText(t->name);

    m_mute.setColors(selected ? HeaderButtonSel : HeaderButton, MuteOn);
    m_solo.setColors(selected ? HeaderButtonSel : HeaderButton, SoloOn);
    m_mute.setOn(t->mute);
    m_solo.setOn(t->solo);

    // R and I only where there's an input to record (as in Logic: hidden with No Input)
    const bool canRecord { t->canRecord() };
    m_record.setVisible(canRecord);
    m_monitor.setVisible(canRecord);
    m_monitor.setColors(selected ? HeaderButtonSel : HeaderButton, MonitorOn);
    m_monitor.setOn(t->inputMonitoring);
    m_volume.setValue(DbToFader(t->gainDb));
    m_pan.setValue(t->pan);
    updateLevel();
}

void TrackHeader::updateLevel() noexcept
{
    const Track *t { m_session.project.track(m_id) };

    if (!t)
        return;

    const Level &l { m_session.level(t->params) };
    m_volume.setLevels(l.db[0], l.db[1]);

    // What the automation plays moves the controls (like Logic's)
    using K = AutoTarget::Kind;

    if (m_session.autoPlays(*t, { K::Volume }))
        m_volume.setValue(m_session.autoValueNow(*t, { K::Volume }));

    if (m_session.autoPlays(*t, { K::Pan }))
        m_pan.setValue(m_session.autoValueNow(*t, { K::Pan }) * 2.f - 1.f);

    m_mute.setOn(m_session.autoPlays(*t, { K::Mute }) ? m_session.autoValueNow(*t, { K::Mute }) >= 0.5f : t->mute);

    if (m_autoRow.visible())
        m_autoRow.update();

    if (!t->canRecord())
        return;

    // R: blinks while armed, red while recording. Unarmed on the selected track when none is armed:
    // a red letter (Record would record it)
    const bool selected { m_session.project.selectedTrackId() == m_id };
    bool recordingHere { false };

    for (const auto &take : m_session.takes())
        recordingHere |= take.trackId == m_id;

    const bool lit { recordingHere || (t->recordEnabled && (CZTime::Ms() / 400) % 2 == 0) };
    const bool focused { !t->recordEnabled && !recordingHere && selected && m_session.focusedRecordTrack() == m_id &&
                         m_session.project.recordEnabledTracks().empty() };
    m_record.setColors(selected ? HeaderButtonSel : HeaderButton, RecordRed);
    m_record.setGlyphColors(focused ? RecordRed : Text, Text);
    m_record.setOn(lit);
}

void TrackHeader::rename() noexcept
{
    const Track *t { m_session.project.track(m_id) };

    if (!t || m_renaming)
        return;

    m_renaming = true;
    m_name.setVisible(false);
    m_nameEdit.setVisible(true);
    m_nameEdit.setText(t->name);
    m_nameEdit.editor.selectAll();
    m_nameEdit.focus();
}

void TrackHeader::endRename(bool apply) noexcept
{
    if (!m_renaming)
        return;

    m_renaming = false;
    const std::string name { m_nameEdit.text() };
    m_nameEdit.editor.setKeyboardFocus(false);
    m_nameEdit.setVisible(false);
    m_name.setVisible(true);

    if (apply)
        m_session.project.renameTrack(m_id, name);

    sync();
}

void TrackHeader::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKSolidColor::pointerButtonEvent(e);

    if (!e.pressed)
        return;

    m_session.project.selectTrack(m_id);

    if (e.button == BTN_RIGHT)
    {
        m_session.ask("track-menu", &e);
        return;
    }

    if (e.button != BTN_LEFT)
        return;

    // A double click on the name edits it
    const SkPoint p { AKApp::Get()->pointer().pos() };
    const bool onName { SkRect::Make(m_name.worldRect()).makeOutset(4.f, 4.f).contains(p.x(), p.y()) };
    const UInt64 now { CZTime::Ms() };

    if (onName && !m_renaming && now - m_lastPressMs < CZMouseSettings::DoubleClickMs())
    {
        m_lastPressMs = 0;
        rename();
        return;
    }

    m_lastPressMs = onName ? now : 0;

    if (m_renaming && !SkRect::Make(m_nameEdit.worldRect()).contains(p.x(), p.y()))
        endRename(true);
}

/* -------------------------------------------- Ruler -------------------------------------------- */

Ruler::Ruler(Session &session, AKNode *parent) noexcept : Canvas(parent), m_session(session)
{
    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        if (pointerPos().y() < RulerUpperHeight)
            return { "Cycle Area", "Click to turn the cycle on or off. Drag to set the range that repeats, or drag its ends to change it. (C, ⌘U sets it to the selected regions)" };

        return { "Ruler", "Bars and beats. Click or drag to move the playhead." };
    });

    layout().setHeight(RulerHeight);
    layout().setFlexShrink(0.f);
}

void Ruler::draw(SkCanvas &c, const SkSize &s)
{
    const Project &p { m_session.project };
    FillRect(c, SkRect::MakeWH(s.width(), RulerUpperHeight), RulerUpper);
    FillRect(c, SkRect::MakeLTRB(0.f, RulerUpperHeight, s.width(), s.height()), RulerLower);
    FillRect(c, SkRect::MakeXYWH(0.f, RulerUpperHeight, s.width(), 1.f), RulerSeparator);

    // The cycle strip
    const auto &st { p.state() };

    if (st.cycleEnd > st.cycleStart)
    {
        const float x0 { float(m_session.frameToX(st.cycleStart)) }, x1 { float(m_session.frameToX(st.cycleEnd)) };

        if (x1 > 0.f && x0 < s.width())
        {
            const SkRect strip { SkRect::MakeLTRB(std::max(x0, -4.f), 1.f, std::min(x1, s.width() + 4.f), RulerUpperHeight - 1.f) };
            FillRRect(c, strip, 2.f, st.cycle ? CycleEdge : Mix(0xFFFFFFFF, CycleOff, 0.12f));
            FillRRect(c, strip.makeInset(1.f, 1.f), 1.5f, st.cycle ? CycleYellow : CycleOff);
        }
    }

    const double rate { double(p.sampleRate()) };
    const double bar { p.framesPerBar() }, beat { p.framesPerBeat() };
    const double pxPerBar { bar / rate * m_session.pxPerSecond }, pxPerBeat { beat / rate * m_session.pxPerSecond };

    // A number every so many bars, so they never touch
    int every { 1 };

    while (pxPerBar * every < 52.0)
        every *= 2;

    const SkFont font { Font(11.f) };
    const int64_t firstBar { std::max<int64_t>(0, int64_t(std::floor(double(m_session.xToFrame(0.0)) / bar))) };

    for (int64_t b = firstBar; ; b++)
    {
        const float x { float(std::round(m_session.frameToX(int64_t(std::llround(double(b) * bar))))) };

        if (x > s.width())
            break;

        if (b % every == 0)
        {
            FillRect(c, SkRect::MakeXYWH(x, 0.f, 1.f, RulerUpperHeight), 0xFF6E6E6E);
            DrawText(c, std::to_string(b + 1), x + 4.f, 13.f, font, RulerText);
            FillRect(c, SkRect::MakeXYWH(x, s.height() - 12.f, 1.f, 12.f), RulerTickBar);
        }
        else if (pxPerBar >= 6.0)
            FillRect(c, SkRect::MakeXYWH(x, s.height() - 9.f, 1.f, 9.f), RulerTickBar);

        if (pxPerBeat < 7.0)
            continue;

        const int divisions { pxPerBeat / 4.0 >= 6.0 ? 4 : 1 };

        for (int i = 1; i < st.sigNum * divisions; i++)
        {
            const float tx { float(std::round(m_session.frameToX(int64_t(std::llround(double(b) * bar + double(i) * beat / divisions))))) };
            const bool onBeat { i % divisions == 0 };
            FillRect(c, SkRect::MakeXYWH(tx, s.height() - (onBeat ? 6.f : 3.f), 1.f, onBeat ? 6.f : 3.f), onBeat ? RulerTickBeat : RulerTickDiv);
        }
    }
}

void Ruler::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);

    if (e.pressed)
        m_session.onGrab.notify();

    if (e.button != BTN_LEFT)
        return;

    const SkPoint p { pointerPos() };
    Project &project { m_session.project };
    const auto &st { project.state() };

    if (e.pressed)
    {
        m_session.onEndEditing.notify();
        grabPointer(true);
        m_pressX = p.x();

        if (p.y() >= RulerUpperHeight)
        {
            m_drag = Drag::Playhead;
            m_session.locate(m_session.snapFrame(m_session.xToFrame(p.x())));
            return;
        }

        const float x0 { float(m_session.frameToX(st.cycleStart)) }, x1 { float(m_session.frameToX(st.cycleEnd)) };
        const bool hasStrip { st.cycleEnd > st.cycleStart };

        if (hasStrip && std::abs(p.x() - x0) <= 5.f)
            m_drag = Drag::CycleStart;
        else if (hasStrip && std::abs(p.x() - x1) <= 5.f)
            m_drag = Drag::CycleEnd;
        else
        {
            m_drag = Drag::CyclePending;
            m_anchor = m_session.snapFrame(m_session.xToFrame(p.x()));
        }
    }
    else
    {
        // A click (no drag) on the strip turns the cycle on and off
        if (m_drag == Drag::CyclePending && st.cycleEnd > st.cycleStart)
        {
            const int64_t frame { m_session.xToFrame(p.x()) };

            if (frame >= st.cycleStart && frame <= st.cycleEnd)
                project.setCycle(!st.cycle, st.cycleStart, st.cycleEnd);
        }

        m_drag = Drag::None;
        grabPointer(false);
    }
}

void Ruler::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    Canvas::pointerMoveEvent(e);
    const SkPoint p { pointerPos() };
    Project &project { m_session.project };
    const auto &st { project.state() };
    const int64_t frame { std::max<int64_t>(0, m_session.snapFrame(m_session.xToFrame(p.x()))) };
    const int64_t minLength { std::max<int64_t>(1, int64_t(m_session.gridStep())) };

    switch (m_drag)
    {
    case Drag::None:
    {
        // The ends of the cycle strip can be dragged
        const bool hasStrip { st.cycleEnd > st.cycleStart && p.y() < RulerUpperHeight };
        const bool onEdge { hasStrip && (std::abs(p.x() - float(m_session.frameToX(st.cycleStart))) <= 5.f || std::abs(p.x() - float(m_session.frameToX(st.cycleEnd))) <= 5.f) };
        setCursor(onEdge ? CZCursorShape::ResizeColumn : CZCursorShape::Default);
        break;
    }
    case Drag::Playhead:
        m_session.locate(frame);
        break;
    case Drag::CyclePending:
        if (std::abs(p.x() - m_pressX) < 4.f)
            break;

        m_drag = Drag::CycleNew;
        [[fallthrough]];
    case Drag::CycleNew:
        if (frame != m_anchor)
            project.setCycle(true, std::min(frame, m_anchor), std::max(frame, m_anchor));
        break;
    case Drag::CycleStart:
        project.setCycle(st.cycle, std::min(frame, st.cycleEnd - minLength), st.cycleEnd);
        break;
    case Drag::CycleEnd:
        project.setCycle(st.cycle, st.cycleStart, std::max(frame, st.cycleStart + minLength));
        break;
    }
}

/* ------------------------------------------ Workspace ------------------------------------------ */

// The Loop pointer: a thin circular arrow, turning clockwise, open at the top right. White over a
// dark outline, like the other pointers.
[[maybe_unused]] static void DrawLoopPointer(SkCanvas &c, float size)
{
    const SkPoint center { size * 0.5f, size * 0.5f };
    const float radius { size * 0.29f };
    const SkRect oval { SkRect::MakeLTRB(center.x() - radius, center.y() - radius, center.x() + radius, center.y() + radius) };

    // From the right, all the way around (clockwise on screen), to the top right: the head goes there
    constexpr float StartDeg { 5.f }, SweepDeg { 285.f };
    const float end { (StartDeg + SweepDeg) * SK_ScalarPI / 180.f };
    const SkPoint tip { center.x() + radius * std::cos(end), center.y() + radius * std::sin(end) };
    const SkPoint along { -std::sin(end), std::cos(end) }, across { std::cos(end), std::sin(end) };
    constexpr float HeadLength { 5.f }, HeadHalf { 3.6f };
    SkPathBuilder head;
    head.moveTo(tip.x() + along.x() * HeadLength, tip.y() + along.y() * HeadLength);
    head.lineTo(tip.x() + across.x() * HeadHalf, tip.y() + across.y() * HeadHalf);
    head.lineTo(tip.x() - across.x() * HeadHalf, tip.y() - across.y() * HeadHalf);
    head.close();
    const SkPath arrow { head.detach() };

    for (const bool outline : { true, false })
    {
        SkPaint p;
        p.setAntiAlias(true);
        p.setColor(outline ? 0xF0000000 : SK_ColorWHITE);
        p.setStyle(SkPaint::kStroke_Style);
        p.setStrokeCap(outline ? SkPaint::kRound_Cap : SkPaint::kButt_Cap);
        p.setStrokeWidth(outline ? 3.8f : 1.8f);
        c.drawArc(oval, StartDeg, SweepDeg, false, p);

        p.setStyle(outline ? SkPaint::kStrokeAndFill_Style : SkPaint::kFill_Style);
        p.setStrokeWidth(outline ? 2.f : 0.f);
        p.setStrokeJoin(SkPaint::kRound_Join);
        c.drawPath(arrow, p);
    }

    // Round start of the white line (its end is under the head)
    SkPaint dot;
    dot.setAntiAlias(true);
    dot.setColor(SK_ColorWHITE);
    const float start { StartDeg * SK_ScalarPI / 180.f };
    c.drawCircle(center.x() + radius * std::cos(start), center.y() + radius * std::sin(start), 0.9f, dot);
}

Workspace::Workspace(Session &session, AKNode *parent) noexcept : Canvas(parent), m_session(session)
{
    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        if (AutoHit a; autoLaneAt(pointerPos(), a))
        {
            autoHitTest(pointerPos(), a);
            const Track &t { m_session.project.tracks()[size_t(a.lane.track)] };
            const std::string name { m_session.project.autoName(t, a.target) };

            if (a.point >= 0)
                return { name + " Point", "Drag to move it (Control: finer). Shift-click adds it to the selection; double-click deletes it, as Delete does with the selected points." };

            if (a.onLine)
                return { name + " Automation", "Click the line to add a point on it. Drag it up or down to move the segment; Control-Shift-drag bends it into a curve." };

            if (!t.automates(a.target))
                return { name + " Automation", "Click to start automating it: a point there, and one at the start of the project with the same value. "
                                               "Or move its control while playing in Touch, Latch or Write." };

            return { name + " Automation", "Drag to select the points in a range (Shift adds them). Double-click to add a point. Hide Automation with A." };
        }

        const Hit hit { hitTest(pointerPos()) };

        switch (hit.part)
        {
        case Part::Body:
            if (const Region *r { m_session.project.findRegion(hit.regionId) }; r && r->midi)
                return { "MIDI Region", "Notes played by the track's instrument. Double-click to edit them in the Piano Roll (E). Drag to move it, Option-drag to copy it; drag its edges to resize it. Right-click for its menu." };

            return { "Region", "Click to select it (Shift adds it to the selection). Drag to move it, also to other tracks; Option-drag to copy it. Right-click for its menu." };
        case Part::Left:
            return { "Region Start", "Drag to trim the start of the region." };
        case Part::Right:
            return { "Region End", "Drag to trim the end of the region." };
        case Part::Loop:
            return { "Loop", "Drag to repeat the region up to where it's dropped. Drag back to its end to stop looping it. (L loops it to the next region)" };
        case Part::None:
            break;
        }

        if (hit.track >= 0 && hit.track < int(m_session.project.tracks().size()))
        {
            if (m_session.project.tracks()[size_t(hit.track)].instrumentTrack())
                return { "Workspace", "Double-click to create an empty MIDI region here, a bar long. Right-click to create one, or to paste." };

            return { "Workspace", "Click to deselect the regions. Drop audio files here to import them on this track. Right-click to paste or import." };
        }

        return { "Workspace", "Drop audio files below the last track to import each one on a new track." };
    });

    layout().setFlex(1.f);
    layout().setMinHeight(0.f);
}

int Workspace::trackAt(float y) const noexcept
{
    return m_session.project.trackIndexAt(double(y) + m_session.scrollY);
}

bool Workspace::laneAt(float y, Lane &lane) const noexcept
{
    const Project &p { m_session.project };
    lane = {};
    lane.track = trackAt(y);

    if (lane.track < 0 || lane.track >= int(p.tracks().size()))
        return false;

    const Track &t { p.tracks()[size_t(lane.track)] };
    const float top { float(p.trackTop(lane.track) - m_session.scrollY) };
    lane.height = p.laneHeight(t);
    const int subs { p.autoView() && t.autoSubLanesOpen ? int(t.autoSubLanes.size()) : 0 };
    lane.sub = std::clamp(int(std::floor((y - top) / lane.height)) - 1, -1, subs - 1);
    lane.top = top + float(lane.sub + 1) * lane.height;
    return true;
}

void Workspace::drawRegion(SkCanvas &c, const Track &track, const Region &r, float laneY, float laneHeight, float width,
                           bool repetition, int64_t position, int64_t length, bool content)
{
    if (position < 0)
        position = r.position;

    if (length < 0)
        length = r.length;

    const double x0d { m_session.frameToX(position) }, x1d { m_session.frameToX(position + length) };

    if (x1d < 0.0 || x0d > width)
        return;

    // Far ends are drawn just outside the view: huge coordinates lose precision
    const float x0 { float(std::max(x0d, -8.0)) }, x1 { float(std::min(x1d, double(width) + 8.0)) };
    const SkRect rect { SkRect::MakeLTRB(x0, laneY + 1.f, std::max(x1, x0 + 2.f), laneY + laneHeight - 2.f) };
    const SkRRect rr { SkRRect::MakeRectXY(rect, 4.f, 4.f) };
    const SkColor base { ColorsRegion[track.color % ColorCount] }, pale { Pale(base) };
    const bool muted { track.mute };

    SkPaint fill;
    fill.setAntiAlias(true);
    fill.setColor(muted ? Mix(0xFF4A4A4A, base, 0.6f) : base);

    // A repetition of a looped region: darker, and without a name
    if (repetition)
        fill.setColor(Mix(fill.getColor(), Theme::Workspace, 0.5f));
    c.save();
    c.clipRRect(rr, true);

    // Automation shown: the region's body darker, its name strip as it is (like Logic's). Not
    // with its track's Display Off
    const bool autoShown { m_session.project.autoView() && !track.autoDisplayOff };

    if (autoShown)
        fill.setColor(Mix(fill.getColor(), 0xFF000000, 0.42f));

    c.drawPaint(fill);

    if (autoShown)
        FillRect(c, SkRect::MakeLTRB(rect.left(), rect.top(), rect.right(), rect.top() + RegionNameStrip),
                 repetition ? Mix(base, Theme::Workspace, 0.5f) : muted ? Mix(0xFF4A4A4A, base, 0.6f) : base);

    if (r.selected && !repetition)
        FillRect(c, SkRect::MakeLTRB(rect.left(), rect.top(), rect.right(), rect.top() + RegionNameStrip), pale);

    // The waveform: for each column of pixels, the lowest and highest sample that falls in it
    const float waveTop { rect.top() + RegionNameStrip }, waveBottom { rect.bottom() - 2.f };
    const float mid { (waveTop + waveBottom) * 0.5f }, amp { (waveBottom - waveTop) * 0.5f };
    const int first { int(std::floor(std::max(x0d, 0.0))) }, last { int(std::ceil(std::min(x1d, double(width)))) };

    if (r.midi && content && waveBottom - waveTop > 4.f && last > first)
        drawNotes(c, r, x0d, x1d, waveTop, waveBottom, muted || repetition ? Mix(pale, fill.getColor(), 0.55f) : pale);
    else if (r.source && content && amp > 2.f && last > first)
    {
        const double framesPerPx { double(m_session.project.sampleRate()) / m_session.pxPerSecond };
        std::vector<SkPoint> top, bottom;
        top.reserve(size_t(last - first));
        bottom.reserve(size_t(last - first));

        for (int px = first; px < last; px++)
        {
            // Frames of the source under this column
            const double f0 { (double(px) - x0d) * framesPerPx + double(r.offset) };
            const int64_t s { std::max(r.offset, int64_t(f0)) };
            const int64_t e { std::min(r.offset + r.length, std::max(s + 1, int64_t(f0 + framesPerPx))) };

            if (s >= e)
                continue;

            float mn, mx;
            r.source->peak(s, e, mn, mx);
            top.push_back({ float(px), mid - std::clamp(mx, -1.f, 1.f) * amp - 0.5f });
            bottom.push_back({ float(px), mid - std::clamp(mn, -1.f, 1.f) * amp + 0.5f });
        }

        if (top.size() > 1)
        {
            SkPathBuilder path;
            path.moveTo(top.front());

            for (size_t i = 1; i < top.size(); i++)
                path.lineTo(top[i]);

            for (size_t i = bottom.size(); i-- > 0; )
                path.lineTo(bottom[i]);

            path.close();
            SkPaint wave;
            wave.setAntiAlias(true);
            wave.setColor(muted || repetition ? Mix(pale, fill.getColor(), 0.55f) : pale);
            c.drawPath(path.detach(), wave);
        }
    }

    // Name
    if (!repetition && rect.width() > 24.f)
    {
        const SkFont font { Font(10.5f, Weight::Medium) };
        const float tx { std::max(rect.left(), 0.f) + 5.f };
        DrawText(c, Elide(r.name, font, rect.right() - tx - 4.f), tx, CenterBaseline(font, rect.top(), RegionNameStrip),
                 font, r.selected ? 0xFF10202E : 0xFFFFFCF2);
    }

    c.restore();

    SkPaint border;
    border.setAntiAlias(true);
    border.setStyle(SkPaint::kStroke_Style);

    if (r.selected)
    {
        border.setColor(pale);
        border.setStrokeWidth(1.f);
        c.drawRRect(SkRRect::MakeRectXY(rect.makeInset(1.f, 1.f), 3.f, 3.f), border);
    }

    border.setColor(RegionBorder);
    border.setStrokeWidth(1.f);
    c.drawRRect(SkRRect::MakeRectXY(rect.makeInset(0.5f, 0.5f), 4.f, 4.f), border);
}

void Workspace::drawNotes(SkCanvas &c, const Region &r, double x0, double x1, float top, float bottom, SkColor color)
{
    if (r.notes.empty())
        return;

    // The pitches the region uses fill its height (a narrow range isn't stretched past a few rows each)
    int lo { 127 }, hi { 0 };

    for (const Note &n : r.notes)
    {
        lo = std::min(lo, int(n.pitch));
        hi = std::max(hi, int(n.pitch));
    }

    const int span { std::max(hi - lo + 1, 12) };
    const int below { (span - (hi - lo + 1)) / 2 };
    lo -= below;
    const float row { (bottom - top) / float(span) };
    const float thick { std::clamp(row * 0.8f, 1.5f, 4.f) };
    const Project &p { m_session.project };
    const double pxPerFrame { m_session.pxPerSecond / double(p.sampleRate()) };
    const double width { size().width() };
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(color);

    for (const Note &n : r.notes)
    {
        // Frames from the region's start: what's before or after it isn't played, nor drawn
        const int64_t start { p.ticksToFrames(n.start) - r.offset }, end { p.ticksToFrames(n.end()) - r.offset };

        if (end <= 0 || start >= int64_t(double(x1 - x0) / pxPerFrame) + 1 || start < 0)
            continue;

        const double nx0 { x0 + double(start) * pxPerFrame }, nx1 { std::min(x1, x0 + double(end) * pxPerFrame) };

        if (nx1 < 0.0 || nx0 > width)
            continue;

        const float y { bottom - (float(n.pitch - lo) + 0.5f) * row };
        const SkRect rect { SkRect::MakeLTRB(float(std::max(nx0, -4.0)), y - thick * 0.5f, float(std::max(nx1, nx0 + 1.5)), y + thick * 0.5f) };
        c.drawRRect(SkRRect::MakeRectXY(rect, thick * 0.3f, thick * 0.3f), paint);
    }
}

void Workspace::drawTake(SkCanvas &c, const Session::Take &take, float laneY, float laneHeight, float width)
{
    const int64_t end { std::max(take.start + take.frames(), m_session.playhead()) };
    const double x0d { m_session.frameToX(take.start) }, x1d { m_session.frameToX(end) };

    if (x1d < 0.0 || x0d > width)
        return;

    const float x0 { float(std::max(x0d, -8.0)) }, x1 { float(std::min(x1d, double(width) + 8.0)) };
    const SkRect rect { SkRect::MakeLTRB(x0, laneY + 1.f, std::max(x1, x0 + 2.f), laneY + laneHeight - 2.f) };
    const SkRRect rr { SkRRect::MakeRectXY(rect, 4.f, 4.f) };
    const SkColor fillColor { Mix(0xFF000000, RecordRed, 0.25f) }, pale { Pale(RecordRed) };

    c.save();
    c.clipRRect(rr, true);
    SkPaint fill;
    fill.setColor(fillColor);
    c.drawPaint(fill);

    // The waveform, from the take's overview (a block of samples per entry)
    const float waveTop { rect.top() + RegionNameStrip }, waveBottom { rect.bottom() - 2.f };
    const float mid { (waveTop + waveBottom) * 0.5f }, amp { (waveBottom - waveTop) * 0.5f };
    const double framesPerPx { double(m_session.project.sampleRate()) / m_session.pxPerSecond };
    const int first { int(std::floor(std::max(x0d, 0.0))) }, last { int(std::ceil(std::min(m_session.frameToX(take.start + take.frames()), double(width)))) };

    if (take.midi && !take.notes.empty() && waveBottom - waveTop > 4.f)
    {
        // The notes played so far, as dashes (those still held reach the playhead)
        int lo { 127 }, hi { 0 };

        for (const auto &n : take.notes)
        {
            lo = std::min(lo, int(n.pitch));
            hi = std::max(hi, int(n.pitch));
        }

        const int span { std::max(hi - lo + 1, 12) };
        lo -= (span - (hi - lo + 1)) / 2;
        const float row { (waveBottom - waveTop) / float(span) };
        const float thick { std::clamp(row * 0.8f, 1.5f, 4.f) };
        const int64_t now { m_session.playhead() };
        SkPaint dash;
        dash.setAntiAlias(true);
        dash.setColor(pale);

        for (const auto &n : take.notes)
        {
            const float nx0 { float(m_session.frameToX(n.start)) }, nx1 { float(m_session.frameToX(n.end < 0 ? now : n.end)) };

            if (nx1 < 0.f || nx0 > width)
                continue;

            const float y { waveBottom - (float(n.pitch - lo) + 0.5f) * row };
            const SkRect note { SkRect::MakeLTRB(std::max(nx0, -4.f), y - thick * 0.5f, std::max(nx1, nx0 + 1.5f), y + thick * 0.5f) };
            c.drawRRect(SkRRect::MakeRectXY(note, thick * 0.3f, thick * 0.3f), dash);
        }
    }
    else if (amp > 2.f && last > first && !take.peaks.empty())
    {
        std::vector<SkPoint> top, bottom;

        for (int px = first; px < last; px++)
        {
            const double f0 { (double(px) - x0d) * framesPerPx };
            const size_t b0 { size_t(std::max(0.0, f0) / Session::TakeBlock) };
            const size_t b1 { std::min(take.peaks.size(), std::max(b0 + 1, size_t((f0 + framesPerPx) / Session::TakeBlock))) };

            if (b0 >= b1)
                continue;

            float mn { 0.f }, mx { 0.f };

            for (size_t b = b0; b < b1; b++)
            {
                mn = std::min(mn, take.peaks[b].first);
                mx = std::max(mx, take.peaks[b].second);
            }

            top.push_back({ float(px), mid - std::clamp(mx, -1.f, 1.f) * amp - 0.5f });
            bottom.push_back({ float(px), mid - std::clamp(mn, -1.f, 1.f) * amp + 0.5f });
        }

        if (top.size() > 1)
        {
            SkPathBuilder path;
            path.moveTo(top.front());

            for (size_t i = 1; i < top.size(); i++)
                path.lineTo(top[i]);

            for (size_t i = bottom.size(); i-- > 0; )
                path.lineTo(bottom[i]);

            path.close();
            SkPaint wave;
            wave.setAntiAlias(true);
            wave.setColor(pale);
            c.drawPath(path.detach(), wave);
        }
    }

    if (rect.width() > 24.f)
    {
        const SkFont font { Font(10.5f, Weight::Medium) };
        const float tx { std::max(rect.left(), 0.f) + 5.f };
        DrawText(c, Elide("Recording", font, rect.right() - tx - 4.f), tx, CenterBaseline(font, rect.top(), RegionNameStrip), font, 0xFFFFFCF2);
    }

    c.restore();
    SkPaint border;
    border.setAntiAlias(true);
    border.setStyle(SkPaint::kStroke_Style);
    border.setStrokeWidth(1.f);
    border.setColor(RecordRed);
    c.drawRRect(SkRRect::MakeRectXY(rect.makeInset(0.5f, 0.5f), 4.f, 4.f), border);
}

void Workspace::draw(SkCanvas &c, const SkSize &s)
{
    const Project &p { m_session.project };
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), Theme::Workspace);
    const auto &tracks { p.tracks() };

    // The selected track's lane, a touch lighter
    if (const int sel { p.trackIndex(p.selectedTrackId()) }; sel >= 0)
        FillRect(c, SkRect::MakeXYWH(0.f, float(p.trackTop(sel) - m_session.scrollY), s.width(), p.laneHeight(tracks[size_t(sel)]) - 1.f), WorkspaceSelected);

    // Grid: bars, beats and divisions, as the zoom lets them fit
    const double rate { double(p.sampleRate()) };
    const double bar { p.framesPerBar() }, beat { p.framesPerBeat() };
    const double pxPerBar { bar / rate * m_session.pxPerSecond }, pxPerBeat { beat / rate * m_session.pxPerSecond };
    int every { 1 };

    while (pxPerBar * every < 9.0)
        every *= 2;

    const int divisions { pxPerBeat / 4.0 >= 9.0 ? 4 : 1 };
    const int64_t firstBar { std::max<int64_t>(0, int64_t(std::floor(double(m_session.xToFrame(0.0)) / bar))) };

    for (int64_t b = firstBar - firstBar % every; ; b += every)
    {
        const float x { float(std::round(m_session.frameToX(int64_t(std::llround(double(b) * bar))))) };

        if (x > s.width())
            break;

        FillRect(c, SkRect::MakeXYWH(x, 0.f, 1.f, s.height()), GridBar);

        if (every > 1 || pxPerBeat < 9.0)
            continue;

        for (int i = 1; i < p.state().sigNum * divisions; i++)
        {
            const float tx { float(std::round(m_session.frameToX(int64_t(std::llround(double(b) * bar + double(i) * beat / divisions))))) };
            FillRect(c, SkRect::MakeXYWH(tx, 0.f, 1.f, s.height()), i % divisions == 0 ? GridBeat : GridDiv);
        }
    }

    for (size_t i = 0; i < tracks.size(); i++)
    {
        const float h { p.laneHeight(tracks[i]) };
        const float y { float(p.trackTop(int(i)) - m_session.scrollY) };

        if (y > s.height() || y + p.trackSpan(tracks[i]) < 0.f)
            continue;

        FillRect(c, SkRect::MakeXYWH(0.f, y + h - 1.f, s.width(), 1.f), LaneSeparator);

        // Its automation sub-lanes: darker, with their curves
        if (p.autoView() && tracks[i].autoSubLanesOpen)
            for (size_t k = 0; k < tracks[i].autoSubLanes.size(); k++)
            {
                const Lane lane { int(i), int(k), y + float(k + 1) * h, h };

                if (lane.top > s.height() || lane.top + h < 0.f)
                    continue;

                FillRect(c, SkRect::MakeXYWH(0.f, lane.top, s.width(), h - 1.f), SkColorSetA(0xFF000000, 0x38));
                FillRect(c, SkRect::MakeXYWH(0.f, lane.top + h - 1.f, s.width(), 1.f), LaneSeparator);
                drawAutomation(c, tracks[i], tracks[i].autoSubLanes[k], lane, s.width(), false);
            }

        if (y > s.height() || y + h < 0.f)
            continue;

        for (const Region &r : tracks[i].regions)
        {
            drawRegion(c, tracks[i], r, y, h, s.width());

            // Looped: its repetitions, the ones in view
            if (!r.loop || r.length <= 0)
                continue;

            const int64_t loopEnd { p.soundingEnd(tracks[i], r) };
            const int64_t firstFrame { std::max(r.end(), m_session.xToFrame(0.0)) }, lastFrame { std::min(loopEnd, m_session.xToFrame(double(s.width())) + 1) };

            // Zoomed far out they're thinner than a pixel: one block for all of them
            if (double(r.length) / p.sampleRate() * m_session.pxPerSecond < 1.0)
            {
                if (lastFrame > firstFrame)
                    drawRegion(c, tracks[i], r, y, h, s.width(), true, firstFrame, lastFrame - firstFrame, false);

                continue;
            }

            for (int64_t n = std::max<int64_t>(1, (firstFrame - r.position) / r.length); r.position + n * r.length < lastFrame; n++)
            {
                const int64_t at { r.position + n * r.length };
                drawRegion(c, tracks[i], r, y, h, s.width(), true, at, std::min(r.length, loopEnd - at));
            }
        }
    }

    // What's being recorded
    for (const Session::Take &take : m_session.takes())
    {
        const int index { p.trackIndex(take.trackId) };

        if (index < 0 || take.start < 0)
            continue;

        const float h { p.laneHeight(tracks[size_t(index)]) };
        drawTake(c, take, float(p.trackTop(index) - m_session.scrollY), h, s.width());
    }

    // The automation of the tracks' lanes, over their regions
    if (p.autoView())
        for (size_t i = 0; i < tracks.size(); i++)
        {
            const float h { p.laneHeight(tracks[i]) };
            const float y { float(p.trackTop(int(i)) - m_session.scrollY) };

            if (y <= s.height() && y + h >= 0.f && !tracks[i].autoDisplayOff)
                drawAutomation(c, tracks[i], tracks[i].autoShown, { int(i), -1, y, h }, s.width(), true);
        }

    // The cycle's ends, down the workspace
    if (const auto &st { p.state() }; st.cycle && st.cycleEnd > st.cycleStart)
        for (const int64_t f : { st.cycleStart, st.cycleEnd })
            FillRect(c, SkRect::MakeXYWH(float(std::round(m_session.frameToX(f))), 0.f, 1.f, s.height()), SkColorSetA(CycleYellow, 0x90));

    if (p.autoView())
        drawAutoHelpTag(c, s);
}

Workspace::Hit Workspace::hitTest(const SkPoint &p) noexcept
{
    Hit hit;
    hit.track = trackAt(p.y());
    auto &tracks { m_session.project.tracks() };

    if (hit.track < 0 || hit.track >= int(tracks.size()))
        return hit;

    const Track &track { tracks[size_t(hit.track)] };

    // Sub-lanes have no regions
    if (Lane lane; laneAt(p.y(), lane) && lane.sub >= 0)
        return hit;

    // The name strip of the lane's regions: their right edge there loops them
    const bool upper { double(p.y()) + m_session.scrollY < m_session.project.trackTop(hit.track) + 1.0 + double(RegionNameStrip) };

    for (const Region &r : track.regions)
    {
        const double x0 { m_session.frameToX(r.position) }, x1 { m_session.frameToX(r.end()) };

        if (p.x() < x0 || p.x() >= x1)
            continue;

        hit.regionId = r.id;

        // The edges resize, unless the region is too narrow to tell them from its body. On the
        // name strip, the right one loops.
        const double edge { std::min(6.0, (x1 - x0) / 4.0) };
        hit.part = p.x() - x0 < edge ? Part::Left : x1 - p.x() <= edge ? (upper ? Part::Loop : Part::Right) : Part::Body;
        break;
    }

    // The end of a looped region's repetitions, at the height of the name strip: to drag how far it loops
    if (!hit.regionId && upper)
        for (const Region &r : track.regions)
        {
            if (!r.loop)
                continue;

            const double end { m_session.frameToX(m_session.project.soundingEnd(track, r)) };

            if (end > m_session.frameToX(r.end()) && p.x() >= end - 6.0 && p.x() < end)
            {
                hit.regionId = r.id;
                hit.part = Part::Loop;
                break;
            }
        }

    return hit;
}

void Workspace::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);

    if (e.pressed)
        m_session.onGrab.notify();
    Project &project { m_session.project };
    const SkPoint p { pointerPos() };

    if (!e.pressed)
    {
        if (e.button == BTN_LEFT)
        {
            if (m_autoDrag != AutoDrag::None)
                autoRelease();
            else
                endDrag();
        }

        return;
    }

    m_session.onEndEditing.notify();

    // Automation lanes take the presses, but on the regions' name strips
    if (autoPress(e, p))
        return;

    const Hit hit { hitTest(p) };

    if (hit.track >= 0 && hit.track < int(project.tracks().size()))
        project.selectTrack(project.tracks()[size_t(hit.track)].id);

    const bool twice { e.button == BTN_LEFT && doubleClick() };
    const Track *laneTrack { hit.track >= 0 && hit.track < int(project.tracks().size()) ? &project.tracks()[size_t(hit.track)] : nullptr };
    m_session.focus = Session::Focus::Tracks;

    if (e.button == BTN_RIGHT)
    {
        m_session.workspaceTarget = { laneTrack ? laneTrack->id : 0, std::max<int64_t>(0, m_session.xToFrame(p.x())) };

        if (hit.regionId)
        {
            if (const Region *r { project.findRegion(hit.regionId) }; r && !r->selected)
                project.selectRegion(hit.regionId);

            m_session.ask("region-menu", &e);
        }
        else
            m_session.ask("workspace-menu", &e);

        return;
    }

    if (e.button != BTN_LEFT)
        return;

    if (!hit.regionId)
    {
        project.clearRegionSelection();

        // A double click on a software instrument track's lane: an empty MIDI region, a bar long, there
        if (twice && laneTrack && laneTrack->instrumentTrack())
        {
            const double bar { project.framesPerBar() };
            const int64_t at { int64_t(std::floor(double(std::max<int64_t>(0, m_session.xToFrame(p.x()))) / bar) * bar) };
            project.addMidiRegion(laneTrack->id, at, int64_t(std::llround(bar)));
        }

        return;
    }

    const Region *r { project.findRegion(hit.regionId) };

    // A double click on a MIDI region opens it in the Piano Roll
    if (twice && r && r->midi && hit.part == Part::Body)
    {
        project.selectRegion(hit.regionId);
        m_session.ask("open-piano-roll", &e);
        return;
    }

    m_pressWasSelected = r && r->selected;

    if (Shift())
        project.selectRegion(hit.regionId, true);
    else if (!m_pressWasSelected)
        project.selectRegion(hit.regionId);

    m_drag = Drag::Pending;
    m_pressPart = hit.part;
    m_press = p;
    m_grabbed = hit.regionId;
    m_copy = Alt() && hit.part == Part::Body;
    grabPointer(true);
}

void Workspace::beginDrag() noexcept
{
    Project &project { m_session.project };

    // Resizing acts on the grabbed region alone, moving on all the selected ones
    if (m_pressPart != Part::Body)
        project.selectRegion(m_grabbed);
    else if (const Region *r { project.findRegion(m_grabbed) }; r && !r->selected)
        project.selectRegion(m_grabbed);

    project.pushUndo();

    // Alt: copies are left behind, where the regions were
    if (m_pressPart == Part::Body && m_copy)
        for (auto &t : project.tracks())
        {
            std::vector<Region> copies;

            for (const Region &r : t.regions)
                if (r.selected)
                {
                    Region copy { r };
                    copy.id = project.newId();
                    copy.selected = false;
                    copies.emplace_back(std::move(copy));
                }

            t.regions.insert(t.regions.end(), copies.begin(), copies.end());
        }

    m_origins.clear();
    auto &tracks { project.tracks() };

    for (size_t i = 0; i < tracks.size(); i++)
        for (const Region &r : tracks[i].regions)
            if (r.selected)
                m_origins.push_back({ r.id, int(i), r.position, r.offset, r.length });

    m_drag = m_pressPart == Part::Left ? Drag::TrimLeft : m_pressPart == Part::Right ? Drag::TrimRight : m_pressPart == Part::Loop ? Drag::Loop : Drag::Move;
}

void Workspace::updateDrag() noexcept
{
    Project &project { m_session.project };
    const SkPoint p { pointerPos() };
    const int64_t delta { int64_t(std::llround(double(p.x() - m_press.x()) / m_session.pxPerSecond * project.sampleRate())) };
    const auto grabbed { std::find_if(m_origins.begin(), m_origins.end(), [this](const Origin &o){ return o.id == m_grabbed; }) };

    if (grabbed == m_origins.end())
        return;

    if (m_drag == Drag::Move)
    {
        // The grabbed region snaps; the others keep their distance to it
        int64_t shift { m_session.snapFrame(grabbed->position + delta) - grabbed->position };
        int trackShift { trackAt(p.y()) - trackAt(m_press.y()) };
        const int trackCount { int(project.tracks().size()) };

        for (const Origin &o : m_origins)
        {
            shift = std::max(shift, -o.position);
            trackShift = std::clamp(trackShift, -o.track, trackCount - 1 - o.track);
        }

        for (const Origin &o : m_origins)
        {
            Track *current {};
            Region *r { project.findRegion(o.id, &current) };

            if (!r)
                continue;

            r->position = o.position + shift;
            const uint64_t target { project.tracks()[size_t(o.track + trackShift)].id };

            if (current->id != target)
                project.moveRegionToTrack(o.id, target);
        }
    }
    else if (Region *r { project.findRegion(m_grabbed) })
    {
        const int64_t minLength { std::max<int64_t>(64, int64_t(2.0 / m_session.pxPerSecond * project.sampleRate())) };
        const int64_t end { grabbed->position + grabbed->length };

        if (m_drag == Drag::Loop)
        {
            // It repeats up to the pointer; back at its end, it doesn't loop
            const int64_t to { m_session.snapFrame(m_session.xToFrame(double(p.x()))) };
            r->loop = to >= end + minLength;
            r->loopSpan = r->loop ? to - grabbed->position : 0;
        }
        else if (m_drag == Drag::TrimLeft)
        {
            // Not before the source's first frame (a MIDI region has none: it grows), not past the region's end
            const int64_t first { r->midi ? 0 : std::max<int64_t>(0, grabbed->position - grabbed->offset) };
            const int64_t start { std::clamp(m_session.snapFrame(grabbed->position + delta), first, end - minLength) };
            r->position = start;
            r->offset = grabbed->offset + (start - grabbed->position);
            r->length = end - start;
        }
        else
        {
            const int64_t maxEnd { r->midi || !r->source ? INT64_MAX / 4 : grabbed->position + r->source->frames - grabbed->offset };
            r->length = std::clamp(m_session.snapFrame(end + delta), grabbed->position + minLength, maxEnd) - grabbed->position;
        }
    }

    project.changed(Project::Regions);
}

void Workspace::endDrag() noexcept
{
    Project &project { m_session.project };
    const Drag drag { m_drag };
    m_drag = Drag::None;
    grabPointer(false);
    showLoopPointer(false);

    if (drag == Drag::Pending)
    {
        // A plain click on one of several selected regions leaves only that one selected
        if (m_pressWasSelected && !Shift())
            project.selectRegion(m_grabbed);
    }
    else if (drag != Drag::None)
    {
        std::vector<uint64_t> ids;

        for (const Origin &o : m_origins)
            ids.push_back(o.id);

        // The track automation under the regions moved goes with them (Settings › Automation)
        std::vector<Project::AutoMove> moves;

        if (drag == Drag::Move)
            for (const Origin &o : m_origins)
            {
                Track *now {};
                const Region *r { project.findRegion(o.id, &now) };

                if (!r || size_t(o.track) >= project.tracks().size())
                    continue;

                const Track &was { project.tracks()[size_t(o.track)] };

                if (r->position == o.position && now->id == was.id)
                    continue;

                Project::AutoMove m { was.id, now->id, o.position, o.position + o.length, r->position - o.position };

                // With its trails: the points after it, up to the next region (where they were)
                if (m_session.settings.automationTrails)
                {
                    int64_t next { INT64_MAX };

                    for (const Region &other : was.regions)
                        if (other.id != o.id && std::none_of(m_origins.begin(), m_origins.end(), [&other](const Origin &x){ return x.id == other.id; }) &&
                            other.position >= m.end)
                            next = std::min(next, other.position);

                    for (const Origin &x : m_origins)
                        if (x.id != o.id && x.track == o.track && x.position >= m.end)
                            next = std::min(next, x.position);

                    if (next == INT64_MAX)
                        for (const AutoLane &l : was.automation)
                            if (!l.points.empty())
                                next = std::max(next == INT64_MAX ? m.end : next, l.points.back().frame + 1);

                    m.end = std::max(m.end, next == INT64_MAX ? m.end : next);
                }

                moves.push_back(m);
            }

        project.commitRegionEdit(ids);
        m_origins.clear();

        if (!moves.empty())
            m_session.regionsMoved(moves, m_copy);
    }
}

void Workspace::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    Canvas::pointerMoveEvent(e);
    const SkPoint p { pointerPos() };

    if (m_autoDrag != AutoDrag::None || (m_drag == Drag::None && m_session.project.autoView()))
    {
        autoMove(p);

        if (m_autoDrag != AutoDrag::None)
            return;

        if (AutoHit h; autoLaneAt(p, h))
        {
            setCursor(CZCursorShape::Default);
            showLoopPointer(false);
            return;
        }
    }

    if (m_drag == Drag::None)
    {
        const Hit hit { hitTest(p) };
#ifdef LV_CURSOR_IMAGE
        constexpr CZCursorShape LoopShape { CZCursorShape::Default }; // Replaced by the Loop pointer's image
#else
        constexpr CZCursorShape LoopShape { CZCursorShape::Alias };   // A Marco without cursor images: the closest shape
#endif
        setCursor(hit.part == Part::Left || hit.part == Part::Right ? CZCursorShape::ResizeColumn : hit.part == Part::Loop ? LoopShape : CZCursorShape::Default);
        showLoopPointer(hit.part == Part::Loop);
        return;
    }

    if (m_drag == Drag::Pending)
    {
        if (std::abs(p.x() - m_press.x()) < 4.f && std::abs(p.y() - m_press.y()) < 4.f)
            return;

        beginDrag();
    }

    updateDrag();
    showLoopPointer(m_drag == Drag::Loop);
}

void Workspace::pointerLeaveEvent(const CZPointerLeaveEvent &e)
{
    Canvas::pointerLeaveEvent(e);

    if (m_drag == Drag::None)
    {
        setCursor(CZCursorShape::Default);
        showLoopPointer(false);
    }
}

void Workspace::showLoopPointer(bool show) noexcept
{
    if (show == m_loopPointerShown)
        return;

    m_loopPointerShown = show;

#ifdef LV_CURSOR_IMAGE
    auto app { MApp::Get() };

    if (!app)
        return;

    if (!show)
    {
        app->clearCursorImage();
        return;
    }

    // Drawn for the densest screen; its center is at the pointer's position
    constexpr int Size { 24 };
    int scale { 1 };

    for (const MScreen *screen : app->screens())
        scale = std::max(scale, int(screen->props().scale));

    SkBitmap bitmap;

    if (!bitmap.tryAllocPixels(SkImageInfo::MakeN32Premul(Size * scale, Size * scale)))
        return;

    bitmap.eraseColor(SK_ColorTRANSPARENT);
    SkCanvas canvas { bitmap };
    canvas.scale(float(scale), float(scale));
    DrawLoopPointer(canvas, float(Size));
    app->setCursorImage(bitmap.pixmap(), { Size / 2, Size / 2 }, scale);
#endif
}

/* ---------------------------------------- PlayheadMarker --------------------------------------- */

PlayheadMarker::PlayheadMarker(AKNode *parent) noexcept : Canvas(parent)
{
    setInputRegion(&NoInput);
    layout().setPositionType(YGPositionTypeAbsolute);
    layout().setPosition(YGEdgeTop, 0.f);
    layout().setWidth(Width);
    layout().setHeightPercent(100.f);
}

void PlayheadMarker::draw(SkCanvas &c, const SkSize &s)
{
    const float cx { std::floor(s.width() * 0.5f) + 0.5f };
    const SkColor line { m_recording ? RecordRed : Playhead }, headColor { m_recording ? RecordRed : PlayheadHead };
    FillRect(c, SkRect::MakeXYWH(cx - 0.5f, RulerHeight - 2.f, 1.f, s.height()), SkColorSetA(line, 0xB0));

    // The head: a rounded top and a pointed bottom, on the lower half of the ruler
    const float top { RulerUpperHeight + 1.f }, bottom { RulerHeight - 1.f }, half { 6.5f };
    SkPathBuilder head;
    head.moveTo(cx - half, top + 3.f);
    head.quadTo(cx - half, top, cx - half + 3.f, top);
    head.lineTo(cx + half - 3.f, top);
    head.quadTo(cx + half, top, cx + half, top + 3.f);
    head.lineTo(cx + half, bottom - 7.f);
    head.lineTo(cx, bottom);
    head.lineTo(cx - half, bottom - 7.f);
    head.close();
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(headColor);
    c.drawPath(head.detach(), p);
    FillRect(c, SkRect::MakeXYWH(cx - 0.5f, top + 3.f, 1.f, bottom - top - 5.f), m_recording ? 0xFFFFD0CC : Playhead);
}

/* ------------------------------------------ TracksArea ----------------------------------------- */

TracksArea::TracksArea(Session &session, AKNode *parent) noexcept :
    AKContainer(YGFlexDirectionColumn, true, parent),
    m_session(session)
{
    layout().setFlex(1.f);
    layout().setMinHeight(120.f);

    /* Bar */

    m_bar.layout().setFlexDirection(YGFlexDirectionRow);
    m_bar.layout().setAlignItems(YGAlignCenter);
    m_bar.layout().setHeight(PaneBarHeight);
    m_bar.layout().setFlexShrink(0.f);
    m_bar.layout().setPadding(YGEdgeHorizontal, 10.f);
    m_bar.layout().setGap(YGGutterColumn, 6.f);
    m_barSpacer.layout().setFlex(1.f);
    m_barSpacer.setInputRegion(&NoInput);
    StyleText(m_zoomLabel, 11.5f, TextSecondary);

    // Show/Hide Automation (A), like the button in Logic's Tracks area menu bar
    m_autoButton.layout().setWidth(34.f);
    m_autoButton.layout().setHeight(20.f);
    m_autoButton.setColors(PaneBarButton, Accent);
    m_autoButton.setOn(m_session.project.autoView());
    m_autoButton.onClick.subscribe(this, [this]{ m_session.project.setAutoView(!m_session.project.autoView()); });

    m_snap.layout().setWidth(92.f);
    m_snap.layout().setHeight(20.f);
    m_snap.setColors(PaneBarButton, Accent);
    m_snap.setFont(11.5f, Weight::Regular);
    m_snap.onClick.subscribe(this, [this]{
        m_session.snap = !m_session.snap;
        m_session.onViewChanged.notify();
    });

    for (Button *b : { &m_zoomOut, &m_zoomIn })
    {
        b->layout().setWidth(26.f);
        b->layout().setHeight(20.f);
        b->setColors(PaneBarButton, Accent);
        b->setFont(14.f, Weight::Regular);
    }

    // Around the playhead if it's in view, else around the middle
    const auto zoom = [this](double factor){
        const double w { double(m_workspace.worldRect().width()) }, x { m_session.frameToX(m_session.playhead()) };
        m_session.setZoom(m_session.pxPerSecond * factor, x >= 0.0 && x <= w ? x : w * 0.5);
    };
    m_zoomOut.onClick.subscribe(this, [zoom]{ zoom(1.0 / 1.5); });
    m_zoomIn.onClick.subscribe(this, [zoom]{ zoom(1.5); });
    m_barLine.layout().setHeight(1.f);
    m_barLine.layout().setFlexShrink(0.f);

    /* Body */

    m_body.layout().setFlex(1.f);
    m_body.layout().setMinHeight(0.f);
    m_left.layout().setWidth(HeaderWidth);
    m_left.layout().setFlexShrink(0.f);
    m_headerToolbar.layout().setFlexDirection(YGFlexDirectionRow);
    m_headerToolbar.layout().setAlignItems(YGAlignCenter);
    m_headerToolbar.layout().setHeight(RulerHeight);
    m_headerToolbar.layout().setFlexShrink(0.f);
    m_headerToolbar.layout().setPadding(YGEdgeHorizontal, 10.f);
    m_add.layout().setWidth(32.f);
    m_add.layout().setHeight(20.f);
    m_add.setColors(HeaderToolbarButton, Accent);
    m_add.onClick.subscribe(this, [this]{ m_session.ask("new-track"); });
    m_headersClip.layout().setFlex(1.f);
    m_headersClip.layout().setMinHeight(0.f);
    m_headersList.layout().setPositionType(YGPositionTypeAbsolute);
    m_headersList.layout().setPosition(YGEdgeLeft, 0.f);
    m_headersList.layout().setWidthPercent(100.f);
    m_divider.layout().setWidth(1.f);
    m_divider.layout().setFlexShrink(0.f);
    m_right.layout().setFlex(1.f);
    m_right.layout().setMinWidth(0.f);

    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Structure | Project::Automation | Project::Layout))
            rebuildHeaders();

        m_autoButton.setOn(m_session.project.autoView());

        if (changes & (Project::Structure | Project::MixerCh | Project::Selection | Project::Layout | Project::Routing | Project::Automation | Project::Plugins))
            syncHeaders();

        if (changes & (Project::Structure | Project::Regions | Project::Selection | Project::Tempo | Project::Cycle | Project::MixerCh | Project::Layout |
                       Project::Automation | Project::Plugins))
            m_workspace.redraw();

        if (changes & (Project::Tempo | Project::Cycle))
            m_ruler.redraw();

        if (changes & (Project::Structure | Project::Layout))
            applyScroll();
    });

    m_session.onViewChanged.subscribe(this, [this]{
        applyScroll();
        m_snap.setOn(m_session.snap);
        m_ruler.redraw();
        m_workspace.redraw();
        updatePlayhead();
    });

    m_session.onTick.subscribe(this, [this]{
        updatePlayhead();

        for (auto &h : m_headers)
            h->updateLevel();

        for (auto &h : m_subHeaders)
            h->update();

        // The recording grows
        m_playhead.setRecording(m_session.recording());

        // The recording grows, the automation being written too (and the values on the curves move)
        const bool live { m_session.recording() || !m_session.autoPasses().empty() };

        if (live || m_hadTakes || (m_session.project.autoView() && m_session.playing()))
            m_workspace.redraw();

        m_hadTakes = live;
    });

    /* Gliding (see Axis) and pinch to zoom */

    m_glider.setDuration(3600000);
    m_glider.onUpdate.subscribe(this, [this](CZAnimation*){ glide(); });
    m_glider.onFinish.subscribe(this, [this](CZAnimation*){
        for (const Axis &a : m_axes)
            if (a.phase == Axis::Phase::Momentum || a.phase == Axis::Phase::Wheel)
                return m_glider.start();
    });
    m_session.onGrab.subscribe(this, [this]{ stopGliding(); });

    m_pinch.onBegin.subscribe(this, [this]{
        if (pointerInside())
            stopGliding();
    });
    m_pinch.onUpdate.subscribe(this, [this](double factor){
        if (pointerInside())
            m_session.setZoom(m_session.pxPerSecond * factor, pointerX());
    });

    QuickHelp::Set(&m_autoButton, "Show/Hide Automation", "Shows the tracks' automation: curves on their lanes, a mode and a parameter in each header. (A)");
    QuickHelp::Set(&m_snap, "Snap", "When on, regions and the playhead snap to the grid: bars, beats or divisions, depending on the zoom. Hold Control while dragging to move freely. (⌘G)");
    QuickHelp::Set(&m_zoomOut, "Zoom Out", "Shows more of the timeline. Also ⌘←, Control-scroll or pinching.");
    QuickHelp::Set(&m_zoomIn, "Zoom In", "Shows the timeline in more detail. Also ⌘→, Control-scroll or pinching.");
    QuickHelp::Set(&m_add, "New Track", "Adds an audio track below the selected one. (⌥⌘A)");

    m_snap.setOn(m_session.snap);
    rebuildHeaders();
    applyScroll();
}

void TracksArea::rebuildHeaders() noexcept
{
    const Project &p { m_session.project };
    std::vector<std::pair<uint64_t, size_t>> shown;

    for (const Track &t : p.tracks())
        shown.emplace_back(t.id, p.autoView() && t.autoSubLanesOpen ? t.autoSubLanes.size() : 0);

    // Only when tracks were added, removed or reordered, or sub-lanes shown or hidden (a rename
    // comes from inside a header)
    if (shown == m_headersShown)
        return;

    m_headersShown = shown;
    m_subHeaders.clear();
    m_headers.clear();

    for (const auto &[id, subs] : shown)
    {
        m_headers.emplace_back(std::make_unique<TrackHeader>(m_session, id, &m_headersList));

        for (size_t k = 0; k < subs; k++)
            m_subHeaders.emplace_back(std::make_unique<AutoRow>(m_session, id, int(k), &m_headersList));
    }
}

void TracksArea::syncHeaders() noexcept
{
    for (auto &h : m_headers)
        h->sync();

    for (auto &h : m_subHeaders)
    {
        if (const Track *t { m_session.project.track(h->trackIdOf()) })
            h->layout().setHeight(m_session.project.laneHeight(*t));

        h->redraw();
    }
}

void TracksArea::applyScroll() noexcept
{
    // As far down as the last track (and a little air below it)
    const double content { m_session.project.trackTop(int(m_session.project.tracks().size())) + 24.0 };
    const double maxY { std::max(0.0, content - double(m_headersClip.worldRect().height())) };
    m_session.scrollY = std::clamp(m_session.scrollY, 0.0, maxY);
    m_headersList.layout().setPosition(YGEdgeTop, float(-std::round(m_session.scrollY)));
}

void TracksArea::updatePlayhead() noexcept
{
    const double width { double(m_right.worldRect().width()) };
    double x { m_session.frameToX(m_session.playhead()) };

    // While playing, the view turns the page when the playhead reaches its right end
    if (m_session.playing() && width > 100.0 && (x > width - 24.0 || x < 0.0))
    {
        m_session.setScroll(m_session.scrollX + x - 24.0, m_session.scrollY);
        return; // Back here from onViewChanged
    }

    x = std::round(x);

    if (x == m_playheadX)
        return;

    m_playheadX = x;
    const bool visible { x >= -PlayheadMarker::Width && x <= width + PlayheadMarker::Width };
    m_playhead.setVisible(visible);

    if (visible)
        m_playhead.layout().setPosition(YGEdgeLeft, float(x) - std::floor(PlayheadMarker::Width * 0.5f));
}

void TracksArea::revealPlayhead() noexcept
{
    const double width { double(m_right.worldRect().width()) }, x { m_session.frameToX(m_session.playhead()) };

    if (x < 0.0 || x > width - 24.0)
        m_session.setScroll(m_session.scrollX + x - width * 0.25, m_session.scrollY);
}

void TracksArea::renameSelectedTrack() noexcept
{
    for (auto &h : m_headers)
        if (h->trackId() == m_session.project.selectedTrackId())
            h->rename();
}

void TracksArea::layoutEvent(const CZLayoutEvent &e)
{
    AKContainer::layoutEvent(e);
    applyScroll();
    m_playheadX = -1e9;
    updatePlayhead();
}

double TracksArea::pointerX() const noexcept
{
    return std::max(0.0, double(AKApp::Get()->pointer().pos().x() - SkIntToScalar(m_workspace.worldRect().x())));
}

bool TracksArea::pointerInside() const noexcept
{
    const SkPoint p { AKApp::Get()->pointer().pos() };
    return worldRect().contains(SkScalarFloorToInt(p.x()), SkScalarFloorToInt(p.y()));
}

void TracksArea::stopGliding() noexcept
{
    for (Axis &a : m_axes)
    {
        a.phase = Axis::Phase::Idle;
        a.vel = 0.0;
    }

    m_glider.pause();
}

void TracksArea::scrollAxis(int axis, double delta, CZPointerScrollEvent::Source source, bool stop) noexcept
{
    Axis &a { m_axes[axis] };
    const uint64_t now { CZTime::Us() };

    const auto move { [&](double d){
        m_session.setScroll(m_session.scrollX + (axis == 0 ? d : 0.0), m_session.scrollY + (axis == 1 ? d : 0.0));
        m_glided[axis] = scroll(axis);
    } };

    const auto startGliding { [&]{
        m_glided[0] = m_session.scrollX;
        m_glided[1] = m_session.scrollY;

        if (!m_glider.isRunning())
        {
            m_lastGlideUs = now;
            m_glider.start();
        }
    } };

    if (source == CZPointerScrollEvent::Finger)
    {
        if (stop)
        {
            // Fingers lifted: it keeps the speed it had (none if they rested first)
            if (a.phase != Axis::Phase::Tracking)
                return;

            if (now - a.lastEventUs > 64000)
                a.vel = 0.0;

            a.vel = std::clamp(a.vel, -10.0, 10.0);

            if (std::abs(a.vel) > 0.05)
            {
                a.phase = Axis::Phase::Momentum;
                startGliding();
            }
            else
            {
                a.phase = Axis::Phase::Idle;
                a.vel = 0.0;
            }

            return;
        }

        if (a.phase != Axis::Phase::Tracking)
        {
            a.phase = Axis::Phase::Tracking;
            a.vel = 0.0;
            a.lastEventUs = 0;
        }

        // The speed, smoothed over the latest events (a long pause restarts it)
        const double dtMs { a.lastEventUs ? std::clamp(double(now - a.lastEventUs) / 1000.0, 1.0, 100.0) : 16.0 };
        const double instant { delta / dtMs };
        a.vel = (a.lastEventUs && dtMs < 50.0) ? a.vel * 0.4 + instant * 0.6 : instant;
        a.lastEventUs = now;
        move(delta);
        return;
    }

    if (source == CZPointerScrollEvent::Wheel || source == CZPointerScrollEvent::WheelLegacy)
    {
        // Glides to where the steps lead, and they add up
        a.wheelTarget = std::max(0.0, (a.phase == Axis::Phase::Wheel ? a.wheelTarget : scroll(axis)) + delta);
        a.phase = Axis::Phase::Wheel;
        a.vel = 0.0;
        startGliding();
        return;
    }

    a.phase = Axis::Phase::Idle;
    move(delta);
}

void TracksArea::glide() noexcept
{
    const uint64_t now { CZTime::Us() };
    const double dt { std::clamp(double(now - m_lastGlideUs) / 1000.0, 0.0, 64.0) };
    m_lastGlideUs = now;

    // Something else moved the view (the playhead turning the page, a zoom…): it wins
    if (m_glided[0] != m_session.scrollX || m_glided[1] != m_session.scrollY)
    {
        stopGliding();
        return;
    }

    constexpr double Rate { 0.998 }; // What's left of the speed after a millisecond (as AKTheme::ScrollDecelerationRate)
    double target[2] { m_session.scrollX, m_session.scrollY };
    bool gliding { false };

    for (int i = 0; i < 2; i++)
    {
        Axis &a { m_axes[i] };

        if (a.phase == Axis::Phase::Wheel)
        {
            target[i] += (a.wheelTarget - target[i]) * (1.0 - std::exp(-dt / 40.0));

            if (std::abs(a.wheelTarget - target[i]) < 0.5)
            {
                target[i] = a.wheelTarget;
                a.phase = Axis::Phase::Idle;
            }
        }
        else if (a.phase == Axis::Phase::Momentum)
        {
            // v(t) = v0 * rate^t, integrated exactly over the step
            const double decay { std::pow(Rate, dt) };
            target[i] += a.vel * (1.0 - decay) / -std::log(Rate);
            a.vel *= decay;

            if (std::abs(a.vel) < 0.02)
                a.phase = Axis::Phase::Idle;
        }
    }

    m_session.setScroll(target[0], target[1]);

    for (int i = 0; i < 2; i++)
    {
        Axis &a { m_axes[i] };
        m_glided[i] = scroll(i);

        // Stopped by an end of the view
        if (std::abs(m_glided[i] - target[i]) > 0.01 && a.phase != Axis::Phase::Tracking)
        {
            a.phase = Axis::Phase::Idle;
            a.vel = 0.0;
        }

        gliding |= a.phase == Axis::Phase::Momentum || a.phase == Axis::Phase::Wheel;
    }

    if (!gliding)
        m_glider.pause();
}

void TracksArea::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    AKContainer::pointerScrollEvent(e);
    const bool wheel { e.source == CZPointerScrollEvent::Wheel || e.source == CZPointerScrollEvent::WheelLegacy };
    const bool finger { e.source == CZPointerScrollEvent::Finger };
    const double speed { wheel ? 4.0 : finger ? double(AKTheme::ScrollKineticSpeed) : 1.0 };
    const double dx { e.hasX ? double(e.axes.x()) * speed : 0.0 }, dy { e.hasY ? double(e.axes.y()) * speed : 0.0 };

    // Ctrl: zoom around the pointer
    if (Canvas::Ctrl())
    {
        stopGliding();

        if (dy != 0.0)
            m_session.setZoom(m_session.pxPerSecond * std::exp(-dy * 0.01), pointerX());

        return;
    }

    // Shift: a mouse wheel scrolls along the timeline
    if (wheel && Canvas::Shift() && !e.hasX)
    {
        if (e.hasY)
            scrollAxis(0, dy, e.source, false);

        return;
    }

    // Finger sources send 0 when the fingers are lifted
    if (e.hasX)
        scrollAxis(0, dx, e.source, finger && dx == 0.0);

    if (e.hasY)
        scrollAxis(1, dy, e.source, finger && dy == 0.0);
}

}
