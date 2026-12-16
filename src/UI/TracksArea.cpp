#include <CZ/Core/Events/CZPointerPinchBeginEvent.h>
#include <CZ/Core/Events/CZPointerPinchUpdateEvent.h>
#include <CZ/Marco/Roles/MHelpTag.h>
#include <UI/QuickHelp.h>
#include <CZ/skia/core/SkBitmap.h>
#include <CZ/Marco/MScreen.h>
#include <CZ/Marco/MApp.h>
#include <CZ/AK/AKTheme.h>
#include <UI/TracksArea.h>
#include <UI/Tools.h>
#include <CZ/AK/AKApp.h>
#include <CZ/AK/AKScene.h>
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


static void StyleText(AKText &text, float size, SkColor color, Weight weight = Weight::Regular) noexcept
{
    text.setFontSize(size);
    text.setTextColor(CZAdaptiveColor(color));
    text.setFontStyle(SkFontStyle(int(weight), SkFontStyle::kNormal_Width, SkFontStyle::kUpright_Slant));
    text.setPassive();
}

/* ------------------------------------------ ResizeGrip ----------------------------------------- */

ResizeGrip::ResizeGrip(AKNode *parent) noexcept : AKCanvas(parent)
{
    setCursor(CZCursorShape::ResizeRow);
}

void ResizeGrip::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    if (e.pressed && doubleClick() && onDoubleClick)
    {
        m_dragging = false;
        onDoubleClick();
        return;
    }

    if (!e.pressed && !m_dragging)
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
    AKCanvas::pointerMoveEvent(e);

    if (m_dragging && onDrag)
        onDrag(AKApp::Get()->pointer().pos().y() - m_startY);
}

/* ------------------------------------------ StackArrow ----------------------------------------- */

StackArrow::StackArrow(Session &session, uint64_t trackId, AKNode *parent) noexcept :
    AKCanvas(parent), m_session(session), m_id(trackId)
{
    layout().setFlexShrink(0.f);
    layout().setHeightPercent(100.f);
    layout().setWidth(0.f);
    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        const Track *t { m_session.project.track(m_id) };

        if (!t || !m_session.project.stackMain(*t))
            return { "Subtrack", "A track of the track stack above it." };

        return { t->folder() ? "Folder Stack" : "Summing Stack",
                 "Click to show or hide the stack's subtracks. Option-click: every stack's." };
    });
    sync();
}

void StackArrow::sync() noexcept
{
    const Project &p { m_session.project };
    const Track *t { p.track(m_id) };
    const float width { !t ? 0.f : p.stackMain(*t) ? 16.f : t->stack ? 26.f : 0.f };

    if (layout().width().value != width)
        layout().setWidth(width);

    if (t && p.stackMain(*t))
        setInputRegion(nullptr);
    else
        setPassive();
    redraw();
}

void StackArrow::draw(SkCanvas &c, const SkSize &s)
{
    const Track *t { m_session.project.track(m_id) };

    if (!t)
        return;

    // A subtrack: a thin line in its stack's color, where the arrow would be
    if (!m_session.project.stackMain(*t))
    {
        if (const Track *main { m_session.project.track(t->stack) })
            FillRect(c, SkRect::MakeXYWH(7.f, 0.f, 2.f, s.height()), SkColorSetA(ColorsFull[main->color % ColorCount], 0xA0));
        return;
    }

    const float cx { s.width() * 0.5f + 1.f }, cy { s.height() * 0.5f };
    SkPathBuilder tri;

    if (t->stackOpen)
    {
        tri.moveTo(cx - 4.5f, cy - 2.5f);
        tri.lineTo(cx + 4.5f, cy - 2.5f);
        tri.lineTo(cx, cy + 3.5f);
    }
    else
    {
        tri.moveTo(cx - 2.5f, cy - 4.5f);
        tri.lineTo(cx + 3.5f, cy);
        tri.lineTo(cx - 2.5f, cy + 4.5f);
    }

    tri.close();
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(TextSecondary);
    c.drawPath(tri.detach(), p);
}

void StackArrow::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (!e.pressed || e.button != BTN_LEFT)
        return;

    const Track *t { m_session.project.track(m_id) };

    if (!t || !m_session.project.stackMain(*t))
        return;

    const bool open { !t->stackOpen };
    const uint64_t id { m_id };
    const bool all { AKCanvas::Alt() };
    Session *s { &m_session };
    // Later: the headers are rebuilt (this one too)
    m_session.later([s, id, open, all]{ s->project.setStackOpen(id, open, all); });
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
    layout().setPadding(YGEdgeLeft, GrooveStrip::Width); // The groove strip's column

    m_numberBox.layout().setWidth(24.f);
    m_numberBox.layout().setFlexShrink(0.f);
    m_numberBox.layout().setJustifyContent(YGJustifyCenter);
    m_numberBox.setPassive();
    StyleText(m_number, 11.f, Text);

    m_icon.layout().setWidth(40.f);
    m_icon.layout().setHeight(30.f);
    m_icon.layout().setMargin(YGEdgeLeft, 4.f);
    m_icon.layout().setMargin(YGEdgeRight, 10.f);

    m_column.layout().setFlex(1.f);
    m_column.layout().setMinWidth(0.f);
    m_column.layout().setGap(YGGutterRow, 6.f);
    m_nameRow.layout().setAlignItems(YGAlignCenter);
    m_nameRow.layout().setGap(YGGutterColumn, 6.f);
    m_nameRow.layout().setHeight(16.f);
    StyleText(m_name, 12.5f, Text);
    m_name.setTruncates(true);
    m_name.layout().setHeight(16.f);
    m_name.layout().setFlex(1.f);
    m_name.layout().setMinWidth(0.f);
    m_nameEdit.layout().setFlex(1.f);
    m_nameEdit.layout().setMinWidth(0.f);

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

    // The Track Flex button (blue while on); Shift-click: every audio track
    m_flex.layout().setWidth(22.f);
    m_flex.layout().setHeight(16.f);
    m_flex.layout().setMargin(YGEdgeLeft, 5.f);
    m_flex.setRadius(3.f);
    m_flex.onClick.subscribe(this, [this]{
        Project &p { m_session.project };
        const Track *t { p.track(m_id) };

        if (!t)
            return;

        std::vector<uint64_t> ids { m_id };

        if (AKCanvas::Shift())
        {
            ids.clear();

            for (const Track &x : p.tracks())
                if (x.kind == Track::Kind::Audio)
                    ids.push_back(x.id);
        }

        p.setTrackFlex(ids, !t->flexActive());
    });
    QuickHelp::Set(&m_flex, "Track Flex", "Turns Flex on or off for the track: its audio is stretched with the Flex mode beside its name (or its notes' "
                                          "pitch edited, with Flex Pitch). Shift-click: every audio track.");

    m_separator.setPassive();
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
    CZ::MHelpTag::Set(&m_mute, "Mute", "M");
    CZ::MHelpTag::Set(&m_solo, "Solo", "S");
    QuickHelp::Set(&m_record, "Record Enable", "Arms the track: Record records its input on it (on an instrument track, what you play on a MIDI keyboard). It blinks while armed and stays red while recording. "
                                               "With no track armed, the selected one records (its R shows a red letter). Option-click arms only this track.");
    QuickHelp::Set(&m_monitor, "Input Monitoring", "Lets you hear the track's input through its channel strip (with its plug-ins), whether or not it's armed. On an instrument track: MIDI keyboards play it even when it isn't selected.");
    QuickHelp::Set(&m_volume, "Volume", "The track's volume, with its level inside. Drag to change it; double-click or Option-click to go back to 0 dB.");
    QuickHelp::Set(&m_pan, "Pan", "Where the track sits between the left and right speakers. Drag up or down; double-click to center it.");
    QuickHelp::Set(&m_grip, "Track Height", "Drag to change the height of the track. With Shift, every track's. Double-click to go back to the default height "
                                          "(every selected track's, when this one is selected).");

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
    m_grip.onDrag = [this](float dy){ m_session.project.setTrackHeight(m_id, m_gripStartHeight + dy, AKCanvas::Shift()); };
    m_grip.onDoubleClick = [this]{
        Project &p { m_session.project };

        if (!p.trackSelected(m_id))
            return p.setTrackHeight(m_id, DefaultTrackHeight);

        for (uint64_t id : p.selectedTrackIds())
            p.setTrackHeight(id, DefaultTrackHeight);
    };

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
        if (AKCanvas::Alt())
            for (const uint64_t other : p.recordEnabledTracks())
                if (other != m_id)
                    p.setTrackRecordEnabled(other, false);

        p.setTrackRecordEnabled(m_id, AKCanvas::Alt() ? true : !t->recordEnabled);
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

    const bool selected { m_session.project.trackSelected(m_id) };
    const float height { m_session.project.laneHeight(*t) };
    layout().setHeight(height);
    setVisible(height > 0.f); // A subtrack of a closed stack
    m_stackArrow.sync();
    m_autoRow.setVisible(m_session.project.autoView());
    m_autoRow.redraw();
    const bool flex { m_session.project.flexView() && t->kind == Track::Kind::Audio && !m_session.project.stackMain(*t) };
    m_flex.setVisible(flex);
    m_flex.setColors(selected ? HeaderButtonSel : HeaderButton, Accent);
    m_flex.setOn(t->flexActive());
    m_flexMenu.setVisible(flex && !m_renaming);
    m_flexMenu.redraw();
    setColor(CZAdaptiveColor(selected ? HeaderSelected : Header));
    m_number.setText(std::to_string(m_session.project.trackIndex(m_id) + 1));
    m_icon.setColor(ColorsFull[t->color % ColorCount]);
    m_icon.setKind(TrackIcon::KindOf(*t, m_session.project.stackMain(*t)));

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
    m_flexMenu.setVisible(false);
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
    {
        if (e.button != BTN_LEFT || !m_pressed)
            return;

        m_pressed = false;

        if (scene() && scene()->pointerGrab() == this)
            scene()->setPointerGrab(nullptr);

        // Last: moving it rebuilds the headers (this one too)
        if (m_dragging)
        {
            m_dragging = false;
            onReorder(AKApp::Get()->pointer().pos().y(), true);
        }
        else if (std::exchange(m_selectOnRelease, false))
            m_session.project.selectTrack(m_id); // A click (not a drag) on one of several selected: only it

        return;
    }

    // Shift: the tracks from the selected one to this one; ⌃: this one in or out of the selection
    if (e.button == BTN_LEFT && AKCanvas::Shift())
    {
        m_session.project.selectTrackRange(m_id);
        return;
    }

    if (e.button == BTN_LEFT && AKCanvas::Ctrl())
    {
        m_session.project.toggleTrackSelected(m_id);
        return;
    }

    // One of several selected: they stay selected, to be dragged together (a click selects only it)
    const bool several { m_session.project.trackSelected(m_id) && m_session.project.selectedTrackIds().size() > 1 };
    m_selectOnRelease = false;

    if (!several)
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

    // Taken by its name, icon, number or an empty spot (not a control): it can be dragged
    const AKNode *pressed { scene() ? scene()->pointerFocus() : nullptr };
    const bool free { pressed == this || pressed == &m_icon || pressed == &m_numberBox || pressed == &m_number || pressed == &m_name ||
                      pressed == &m_column || pressed == &m_controls || pressed == &m_nameRow };

    if (free && !m_renaming && onReorder && scene())
    {
        m_pressed = true;
        m_dragging = false;
        m_pressY = p.y();
        m_selectOnRelease = several && e.button == BTN_LEFT;
        scene()->setPointerGrab(this);
    }
}

void TrackHeader::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKSolidColor::pointerMoveEvent(e);

    if (!m_pressed)
        return;

    const float y { AKApp::Get()->pointer().pos().y() };

    if (!m_dragging && std::abs(y - m_pressY) < 4.f)
        return;

    m_dragging = true;
    onReorder(y, false);
}

/* -------------------------------------------- Ruler -------------------------------------------- */

Ruler::Ruler(Session &session, AKNode *parent) noexcept : AKCanvas(parent), m_session(session)
{
    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        if (pointerPos().y() < RulerUpperHeight)
            return { "Cycle Area", "Click to turn the cycle on or off. Drag to set the range that repeats, or drag its ends to change it. (C, ⌃U sets it to the selected regions)" };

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
    setOpaque();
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

    // Bars where the time map puts them (tempo and signature changes), sized by the first one in view
    const double rate { double(p.sampleRate()) };
    const TimeMap &map { p.timeMap() };
    const int64_t firstBar { std::max<int64_t>(0, p.barAtFrame(m_session.xToFrame(0.0))) };
    const auto pxBetween { [&](double a, double b){ return (b - a) / rate * m_session.pxPerSecond; } };
    const double pxPerBar { pxBetween(map.barFrame(firstBar), map.barFrame(firstBar + 1)) };

    // A number every so many bars, so they never touch
    int every { 1 };

    while (pxPerBar * every < 52.0)
        every *= 2;

    const SkFont font { Font(11.f) };

    for (int64_t b = firstBar; ; b++)
    {
        const double barStart { map.barFrame(b) };
        const float x { float(std::round(m_session.frameToX(int64_t(std::llround(barStart))))) };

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

        int num, den;
        map.signatureOf(b, num, den);
        const double barTick { double(map.barTick(b)) }, beatTicks { double(Ppq * 4 / den) };
        const double pxPerBeat { pxBetween(barStart, map.frameAt(barTick + beatTicks)) };

        if (pxPerBeat < 7.0)
            continue;

        const int divisions { pxPerBeat / 4.0 >= 6.0 ? 4 : 1 };

        for (int i = 1; i < num * divisions; i++)
        {
            const float tx { float(std::round(m_session.frameToX(int64_t(std::llround(map.frameAt(barTick + double(i) * beatTicks / divisions)))))) };
            const bool onBeat { i % divisions == 0 };
            FillRect(c, SkRect::MakeXYWH(tx, s.height() - (onBeat ? 6.f : 3.f), 1.f, onBeat ? 6.f : 3.f), onBeat ? RulerTickBeat : RulerTickDiv);
        }
    }
}

void Ruler::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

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
    AKCanvas::pointerMoveEvent(e);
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
static void DrawLoopPointer(SkCanvas &c, float size)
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

Workspace::Overlay::Overlay(Workspace &workspace) noexcept : AKCanvas(&workspace), workspace(workspace)
{
    setPassive(); // The workspace gets the pointer
    layout().setPositionType(YGPositionTypeAbsolute);
    layout().setPosition(YGEdgeLeft, 0.f);
    layout().setPosition(YGEdgeTop, 0.f);
    layout().setWidthPercent(100.f);
    layout().setHeightPercent(100.f);
}

void Workspace::Overlay::draw(SkCanvas &c, const SkSize &size)
{
    drawn = workspace.overlayActive();

    if (drawn)
        workspace.drawOverlay(c, size);
    else
        setInvisible(); // Nothing over the tiles: the scene skips it
}

void Workspace::redraw() noexcept
{
    invalidate();
    m_overlay.redraw();
}

void Workspace::viewChanged() noexcept
{
    if (m_session.pxPerSecond != m_tilesZoom)
        redraw();
    else if (overlayActive() || m_overlay.drawn)
        m_overlay.redraw();

    setOrigin(m_session.scrollX, m_session.scrollY);
}

bool Workspace::overlayActive() const noexcept
{
    return !m_session.takes().empty() || !m_dropPreview.empty() || !m_session.marquee.empty() ||
           m_toolDrag != ToolDrag::None || m_helpTag.has_value() || m_autoDrag != AutoDrag::None ||
           !m_flexGhost.empty() || m_flexDrag != FlexDrag::None;
}

void Workspace::drawTile(SkCanvas &c, const SkRect &rect)
{
    // The content is drawn as the view would show it scrolled to the tile
    const double sx { m_session.scrollX }, sy { m_session.scrollY };
    m_session.scrollX = rect.x();
    m_session.scrollY = rect.y();
    m_tilesZoom = m_session.pxPerSecond;
    c.save();
    c.translate(rect.x(), rect.y());
    drawContent(c, SkSize::Make(rect.width(), rect.height()));
    c.restore();
    m_session.scrollX = sx;
    m_session.scrollY = sy;
}

Workspace::Workspace(Session &session, AKNode *parent) noexcept : TileLayer(parent), m_session(session)
{
    setOrigin(m_session.scrollX, m_session.scrollY);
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

    // Its take lanes, right below its lane
    const int takes { p.takeLanes(t) };
    const float takeHeight { p.takeLaneHeight(t) }, takesBottom { top + lane.height + float(takes) * takeHeight };

    if (takes > 0 && y >= top + lane.height && y < takesBottom)
    {
        lane.take = std::clamp(int(std::floor((y - top - lane.height) / takeHeight)), 0, takes - 1);
        lane.top = top + lane.height + float(lane.take) * takeHeight;
        lane.height = takeHeight;
        return true;
    }

    // Its automation sub-lanes, below them
    const int subs { p.autoView() && t.autoSubLanesOpen ? int(t.autoSubLanes.size()) : 0 };

    if (y < top + lane.height)
        lane.sub = -1;
    else
        lane.sub = std::clamp(int(std::floor((y - takesBottom) / lane.height)), 0, std::max(0, subs - 1));

    if (subs == 0)
        lane.sub = -1;

    lane.top = lane.sub < 0 ? top : takesBottom + float(lane.sub) * lane.height;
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
    const SkColor base { r.drummer ? Theme::DrummerRegion : ColorsRegion[(r.color >= 0 ? r.color : track.color) % ColorCount] }, pale { Pale(base) };
    const bool muted { track.mute || r.muted };

    SkPaint fill;
    fill.setAntiAlias(true);
    // A muted region is gray (its track muted: grayish)
    const SkColor mutedColor { r.muted ? 0xFF5A5A5A : Mix(0xFF4A4A4A, base, 0.6f) };
    fill.setColor(muted ? mutedColor : base);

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
                 repetition ? Mix(base, Theme::Workspace, 0.5f) : muted ? mutedColor : base);

    if (r.selected && !repetition)
        FillRect(c, SkRect::MakeLTRB(rect.left(), rect.top(), rect.right(), rect.top() + RegionNameStrip), pale);

    // The waveform: for each column of pixels, the lowest and highest sample that falls in it
    const float waveTop { rect.top() + RegionNameStrip }, waveBottom { rect.bottom() - 2.f };
    const float amp { (waveBottom - waveTop) * 0.5f };
    const int first { int(std::floor(std::max(x0d, 0.0))) }, last { int(std::ceil(std::min(x1d, double(width)))) };

    if (r.drummer && content && waveBottom - waveTop > 4.f && last > first)
        drawDrummer(c, track, r, x0d, x1d, waveTop, waveBottom, muted || repetition);
    else if (r.midi && content && waveBottom - waveTop > 4.f && last > first)
        drawNotes(c, track, r, x0d, x1d, waveTop, waveBottom, muted || repetition ? Mix(pale, fill.getColor(), 0.55f) : pale);
    else if (r.takeFolder() && content && amp > 2.f && last > first)
        drawComp(c, r, waveTop, waveBottom, muted ? Mix(pale, fill.getColor(), 0.55f) : pale, width);
    else if (r.source && content && amp > 2.f && last > first)
    {
        // From the cache: where the source's frame 0 is, or for a reversed region, where its
        // last shown frame mirrors to
        const double framesPerPx { double(m_session.project.sampleRate()) / m_session.pxPerSecond };
        const double origin { r.reverse ? x0d + double(r.offset + r.length) / framesPerPx : x0d - double(r.offset) / framesPerPx };
        SkColor ink { muted || repetition ? Mix(pale, fill.getColor(), 0.55f) : pale };

        // Flex Pitch shown: faded, under its notes
        if (track.flexMode == FlexMode::Pitch && flexShown(track) && !r.reverse)
            ink = Mix(ink, fill.getColor(), 0.3f);

        // Flexed: as it plays (TracksFlex.cpp)
        if (!drawFlexWave(c, track, r, x0d, waveTop, waveBottom, ink, width))
            m_waves.draw(c, r.source, origin, r.reverse, r.offset, r.offset + r.length, waveTop, waveBottom, ink, framesPerPx);
    }

    if (content && !repetition)
        drawFades(c, r, rect, x0d, x1d);

    // The Flex view: its transients and flex markers, or its Flex Pitch notes
    if (content && !repetition && r.source && !r.midi && !r.takeFolder() && !r.reverse && amp > 4.f && last > first && flexShown(track))
        drawFlex(c, track, r, x0d, waveTop, waveBottom, pale, width);

    // Name (a muted region's after a dot, as in Logic). A take folder's after its disclosure
    // triangle, with what plays, and its Take Folder menu's button at its end
    // From the region's own ends, not where the view cuts it: drawn in tiles (see TileLayer), each
    // would put them at its own edges
    const SkRect whole { SkRect::MakeLTRB(float(std::max(x0d, -1e7)), rect.top(), float(std::min(x1d, 1e7)), rect.bottom()) };

    if (!repetition && whole.width() > 24.f)
    {
        const SkFont font { Font(10.5f, Weight::Medium) };
        const SkColor ink { r.selected || r.drummer ? 0xFF10202E : 0xFFFFFCF2 };
        float tx { whole.left() + 5.f }, right { whole.right() - 4.f };

        if (r.takeFolder())
        {
            const FolderStrip strip { folderStrip(whole) };
            const SkRect &tri { strip.triangle };
            SkPathBuilder arrow;
            const float cx { tri.centerX() }, cy { tri.centerY() };

            if (r.takesOpen)
            {
                arrow.moveTo(cx - 4.f, cy - 2.f);
                arrow.lineTo(cx + 4.f, cy - 2.f);
                arrow.lineTo(cx, cy + 3.f);
            }
            else
            {
                arrow.moveTo(cx - 2.f, cy - 4.f);
                arrow.lineTo(cx + 3.f, cy);
                arrow.lineTo(cx - 2.f, cy + 4.f);
            }

            arrow.close();
            SkPaint p;
            p.setAntiAlias(true);
            p.setColor(ink);
            c.drawPath(arrow.detach(), p);
            tx = tri.right() + 2.f;

            if (!strip.menu.isEmpty())
            {
                // The menu's button: a little box with an arrow down
                const SkRect &m { strip.menu };
                SkPaint box;
                box.setAntiAlias(true);
                box.setColor(SkColorSetA(ink, 0x38));
                c.drawRRect(SkRRect::MakeRectXY(m.makeInset(1.f, 3.f), 3.f, 3.f), box);
                SkPathBuilder down;
                down.moveTo(m.centerX() - 3.5f, m.centerY() - 1.5f);
                down.lineTo(m.centerX() + 3.5f, m.centerY() - 1.5f);
                down.lineTo(m.centerX(), m.centerY() + 2.5f);
                down.close();
                c.drawPath(down.detach(), p);
                right = m.left() - 3.f;
            }
        }

        const std::string shown { r.shownName() };
        const std::string name { r.muted ? "• " + shown : shown };

        if (right - tx > 8.f)
            DrawText(c, Elide(name, font, right - tx), tx, CenterBaseline(font, rect.top(), RegionNameStrip), font, ink);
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

void Workspace::drawNotes(SkCanvas &c, const Track &track, const Region &r, double x0, double x1, float top, float bottom, SkColor color)
{
    if (r.notes.empty())
        return;

    // Where they're played (Logic's): matching the groove track, quantized, transposed, their gate time
    const Project &p { m_session.project };
    const std::vector<Note> notes { p.playedNotes(track, r, &m_paintGroove) };

    // The pitches the region uses fill its height (a narrow range isn't stretched past a few rows each)
    int lo { 127 }, hi { 0 };

    for (const Note &n : notes)
    {
        lo = std::min(lo, int(n.pitch));
        hi = std::max(hi, int(n.pitch));
    }

    const int span { std::max(hi - lo + 1, 12) };
    const int below { (span - (hi - lo + 1)) / 2 };
    lo -= below;
    const float row { (bottom - top) / float(span) };
    const float thick { std::clamp(row * 0.8f, 1.5f, 4.f) };
    const double pxPerFrame { m_session.pxPerSecond / double(p.sampleRate()) };
    const double width { size().width() };
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(color);

    for (const Note &n : notes)
    {
        // Frames from the region's start: what's before or after it isn't played, nor drawn
        const int64_t start { p.contentFrame(r, n.start) - r.offset }, end { p.contentFrame(r, n.end()) - r.offset };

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

void Workspace::drawDrummer(SkCanvas &c, const Track &track, const Region &r, double x0, double x1, float top, float bottom, bool faded)
{
    if (r.notes.empty())
        return;

    // Like Logic's: a row per group of the kit (cymbals on top, then hi-hat and ride, toms, kick
    // and snare), a tick per hit as loud as it's played, and the fills in their own color
    const Project &p { m_session.project };
    const std::vector<Note> notes { p.playedNotes(track, r, &m_paintGroove) };
    const float rows { 4.f }, row { (bottom - top) / rows };
    const double pxPerFrame { m_session.pxPerSecond / double(p.sampleRate()) };
    const double width { size().width() };
    const SkColor ink { faded ? Mix(Theme::DrummerInk, Theme::DrummerRegion, 0.45f) : Theme::DrummerInk };
    const SkColor fillInk { faded ? Mix(Theme::DrummerFill, Theme::DrummerRegion, 0.45f) : Theme::DrummerFill };

    // The rows' lines, faint
    for (int i = 1; i < int(rows); i++)
        FillRect(c, SkRect::MakeXYWH(float(std::max(x0, -4.0)), top + row * float(i), float(std::min(x1, width + 4.0) - std::max(x0, -4.0)), 1.f),
                 SkColorSetA(Theme::DrummerInk, 0x1C));

    SkPaint paint;
    paint.setAntiAlias(true);

    for (const Note &n : notes)
    {
        const int64_t start { p.contentFrame(r, n.start) - r.offset };

        if (start < 0 || start >= int64_t(double(x1 - x0) / pxPerFrame) + 1)
            continue;

        const double nx { x0 + double(start) * pxPerFrame };

        if (nx < -2.0 || nx > width + 2.0)
            continue;

        int index { 3 };

        switch (PieceOfNote(n.pitch))
        {
        case KitPiece::Cymbals:   index = 0; break;
        case KitPiece::HiHat:
        case KitPiece::Ride:      index = 1; break;
        case KitPiece::Toms:      index = 2; break;
        default:                  index = 3; break;
        }

        // As high as it's loud, from the bottom of its row
        const float h { std::max(2.f, (row - 2.f) * (0.35f + 0.65f * float(n.velocity) / 127.f)) };
        const float rowBottom { top + row * float(index + 1) - 1.f };
        paint.setColor(n.fill ? fillInk : ink);
        c.drawRect(SkRect::MakeXYWH(float(nx), rowBottom - h, 1.5f, h), paint);
    }
}

void Workspace::setDropPreview(std::vector<DropRegion> regions) noexcept
{
    if (regions.empty() && m_dropPreview.empty())
        return;

    m_dropPreview = std::move(regions);
    redrawOverlay();
}

void Workspace::drawDropPreview(SkCanvas &c, float width)
{
    if (m_dropPreview.empty())
        return;

    const Project &p { m_session.project };
    const int count { int(p.tracks().size()) };
    const float newHeight { p.autoView() ? std::max(DefaultTrackHeight, AutoLaneMinHeight) : DefaultTrackHeight };
    const SkFont font { Font(11.f, Weight::Medium) };
    int newRows { 0 };

    for (const DropRegion &d : m_dropPreview)
        newRows = std::max(newRows, d.track - count + 1);

    // The new tracks: their lanes, faintly
    for (int k = 0; k < newRows; k++)
    {
        const float y { float(p.trackTop(count) - m_session.scrollY) + float(k) * newHeight };
        FillRect(c, SkRect::MakeLTRB(0.f, y, width, y + newHeight), 0x18FFFFFF);
        FillRect(c, SkRect::MakeLTRB(0.f, y + newHeight - 1.f, width, y + newHeight), 0x30FFFFFF);
    }

    for (const DropRegion &d : m_dropPreview)
    {
        const bool onTrack { d.track < count };
        const float laneY { onTrack ? float(p.trackTop(d.track) - m_session.scrollY)
                                    : float(p.trackTop(count) - m_session.scrollY) + float(d.track - count) * newHeight };
        const float laneHeight { onTrack ? p.laneHeight(p.tracks()[size_t(d.track)]) : newHeight };
        const double x0d { m_session.frameToX(d.start) }, x1d { m_session.frameToX(d.start + d.length) };

        if (x1d < 0.0 || x0d > width)
            continue;

        // The region to come, without its content: its color, see-through, its name strip and an outline
        const float x0 { float(std::max(x0d, -8.0)) }, x1 { float(std::min(x1d, double(width) + 8.0)) };
        const SkRect rect { SkRect::MakeLTRB(x0, laneY + 1.f, std::max(x1, x0 + 4.f), laneY + laneHeight - 2.f) };
        const SkRRect rr { SkRRect::MakeRectXY(rect, 4.f, 4.f) };
        c.save();
        c.clipRRect(rr, true);
        SkPaint fill;
        fill.setColor(SkColorSetA(d.color, 0x70));
        c.drawPaint(fill);
        FillRect(c, SkRect::MakeLTRB(rect.left(), rect.top(), rect.right(), rect.top() + RegionNameStrip), SkColorSetA(Pale(d.color), 0xD0));
        DrawText(c, Elide(d.name, font, rect.width() - 10.f), rect.left() + 5.f, CenterBaseline(font, rect.top(), RegionNameStrip), font, 0xFF1A1A1A);
        c.restore();

        SkPaint edge;
        edge.setAntiAlias(true);
        edge.setStyle(SkPaint::kStroke_Style);
        edge.setStrokeWidth(1.5f);
        edge.setColor(0xE6FFFFFF);
        c.drawRRect(SkRRect::MakeRectXY(rect.makeInset(0.75f, 0.75f), 4.f, 4.f), edge);
    }
}

void Workspace::drawTake(SkCanvas &c, const Session::Take &take, float laneY, float laneHeight, float width)
{
    // Cycle recording: the pass recorded last stays until the one going on covers it (like Logic's)
    if (int64_t pStart, pSkip, pLength; m_session.previousPass(take, pStart, pSkip, pLength))
        drawTakePass(c, take, laneY, laneHeight, width, pStart, pSkip, pLength, pStart + pLength, false);

    // In cycle mode, the pass going on: from the cycle's start, the frames recorded before it skipped
    int64_t skip { 0 };
    const int64_t start { m_session.passStart(take, skip) };
    // MIDI gone round the cycle: the whole cycle (its passes are merged)
    const int64_t end { std::max({ start + take.frames() - skip, m_session.playhead(),
                                   take.midi && m_session.cycleWrapped() ? m_session.project.state().cycleEnd : INT64_MIN }) };
    drawTakePass(c, take, laneY, laneHeight, width, start, skip, take.frames() - skip, end, true);
}

void Workspace::drawTakePass(SkCanvas &c, const Session::Take &take, float laneY, float laneHeight, float width,
                             int64_t start, int64_t skip, int64_t frames, int64_t end, bool live)
{
    const double x0d { m_session.frameToX(start) }, x1d { m_session.frameToX(end) };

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
    const float amp { (waveBottom - waveTop) * 0.5f };
    const double framesPerPx { double(m_session.project.sampleRate()) / m_session.pxPerSecond };
    const int first { int(std::floor(std::max(x0d, 0.0))) }, last { int(std::ceil(std::min(m_session.frameToX(start + frames), double(width)))) };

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
            // Gone round the cycle: the notes of every pass, where they play (those held across its end, to it)
            const int64_t noteEnd { n.end < 0 ? (now < n.start ? end : now) : n.end < n.start ? end : n.end };
            const float nx0 { float(m_session.frameToX(n.start)) }, nx1 { float(m_session.frameToX(noteEnd)) };

            if (nx1 < 0.f || nx0 > width)
                continue;

            const float y { waveBottom - (float(n.pitch - lo) + 0.5f) * row };
            const SkRect note { SkRect::MakeLTRB(std::max(nx0, -4.f), y - thick * 0.5f, std::max(nx1, nx0 + 1.5f), y + thick * 0.5f) };
            c.drawRRect(SkRRect::MakeRectXY(note, thick * 0.3f, thick * 0.3f), dash);
        }
    }
    else if (amp > 2.f && last > first && take.audio && !take.audio->peaks.empty())
    {
        // From the cache: tiles of what's recorded, only the last one drawn again as it grows.
        // The take's frame 0 is skip frames before the pass's start
        class TakeData final : public WaveCache::Data
        {
        public:
            explicit TakeData(const std::shared_ptr<Session::TakeAudio> &a) noexcept : peaks { a->peaks }
            {
                owner = a;
                frames = std::min(a->samples.frames(), int64_t(a->peaks.size()) * Session::TakeBlock);
            }

            void peak(int64_t start, int64_t end, float &min, float &max) const noexcept override
            {
                const size_t b0 { size_t(start / Session::TakeBlock) };
                // Every block the frames touch (rounded down, columns would skip parts of blocks)
                const size_t b1 { std::min(peaks.size(), std::max(b0 + 1, size_t((end + Session::TakeBlock - 1) / Session::TakeBlock))) };
                min = max = 0.f;

                for (size_t b = b0; b < b1; b++)
                {
                    min = std::min(min, peaks[b].first);
                    max = std::max(max, peaks[b].second);
                }
            }

            const std::vector<std::pair<float, float>> &peaks;
        };

        m_waves.draw(c, TakeData { take.audio }, x0d - double(skip) / framesPerPx, false, skip, skip + frames,
                     waveTop, waveBottom, pale, framesPerPx);
    }

    if (rect.width() > 24.f)
    {
        const SkFont font { Font(10.5f, Weight::Medium) };
        const float tx { std::max(rect.left(), 0.f) + 5.f };
        DrawText(c, Elide(live ? "Recording" : "Last Pass", font, rect.right() - tx - 4.f), tx, CenterBaseline(font, rect.top(), RegionNameStrip), font, 0xFFFFFCF2);
    }

    c.restore();
    SkPaint border;
    border.setAntiAlias(true);
    border.setStyle(SkPaint::kStroke_Style);
    border.setStrokeWidth(1.f);
    border.setColor(RecordRed);
    c.drawRRect(SkRRect::MakeRectXY(rect.makeInset(0.5f, 0.5f), 4.f, 4.f), border);
}

void Workspace::drawStackOverview(SkCanvas &c, const Track &main, float laneY, float laneHeight, float width)
{
    const Project &p { m_session.project };
    const auto subs { p.subtracks(main.id) };

    if (subs.empty())
        return;

    // One box from the first region to the end of the last
    int64_t from { INT64_MAX }, to { INT64_MIN };

    for (const uint64_t id : subs)
        if (const Track *t { p.track(id) })
            for (const Region &r : t->regions)
            {
                from = std::min(from, r.position);
                to = std::max(to, p.soundingEnd(*t, r));
            }

    if (from >= to)
        return;

    const float x0 { float(m_session.frameToX(from)) }, x1 { float(m_session.frameToX(to)) };

    if (x1 < 0.f || x0 > width)
        return;

    const SkRect box { SkRect::MakeLTRB(x0, laneY + 1.f, std::max(x1, x0 + 2.f), laneY + laneHeight - 2.f) };
    FillRRect(c, box, 4.f, SkColorSetA(ColorsRegion[main.color % ColorCount], 0x50));
    c.save();
    c.clipRect(box);
    const float band { (box.height() - 4.f) / float(subs.size()) };

    for (size_t k = 0; k < subs.size(); k++)
    {
        const Track *t { p.track(subs[k]) };

        if (!t)
            continue;

        const float top { box.top() + 2.f + float(k) * band };

        for (const Region &r : t->regions)
        {
            const float rx0 { float(m_session.frameToX(r.position)) }, rx1 { float(m_session.frameToX(p.soundingEnd(*t, r))) };

            if (rx1 < 0.f || rx0 > width)
                continue;

            const SkColor color { r.muted ? 0xFF5A5A5A : ColorsRegion[(r.color >= 0 ? r.color : t->color) % ColorCount] };
            FillRRect(c, SkRect::MakeLTRB(rx0, top + 0.5f, std::max(rx1, rx0 + 1.f), top + std::max(1.f, band - 1.f)), std::min(2.f, band * 0.3f), color);
        }
    }

    c.restore();
}

void Workspace::drawContent(SkCanvas &c, const SkSize &s)
{
    const Project &p { m_session.project };
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), Theme::Workspace);
    const auto &tracks { p.tracks() };

    // The groove track's hits, which the tracks matching it play at: worked out once for all their notes
    m_paintGroove = std::any_of(tracks.begin(), tracks.end(), [&p](const Track &t){ return p.matchesGroove(t); })
        ? p.groove() : Project::Groove {};

    // The selected tracks' lanes, a touch lighter
    for (const uint64_t id : p.selectedTrackIds())
        if (const int sel { p.trackIndex(id) }; sel >= 0 && p.laneHeight(tracks[size_t(sel)]) > 0.f)
            FillRect(c, SkRect::MakeXYWH(0.f, float(p.trackTop(sel) - m_session.scrollY), s.width(), p.laneHeight(tracks[size_t(sel)]) - 1.f), WorkspaceSelected);

    // Grid: bars, beats and divisions, as the zoom lets them fit (where the time map puts them)
    {
        const double rate { double(p.sampleRate()) };
        const TimeMap &map { p.timeMap() };
        const auto pxBetween { [&](double a, double b){ return (b - a) / rate * m_session.pxPerSecond; } };
        const int64_t firstBar { std::max<int64_t>(0, p.barAtFrame(m_session.xToFrame(0.0))) };
        const double pxPerBar { pxBetween(map.barFrame(firstBar), map.barFrame(firstBar + 1)) };
        int every { 1 };

        while (pxPerBar * every < 9.0)
            every *= 2;

        for (int64_t b = firstBar - firstBar % every; ; b += every)
        {
            const double barStart { map.barFrame(b) };
            const float x { float(std::round(m_session.frameToX(int64_t(std::llround(barStart))))) };

            if (x > s.width())
                break;

            FillRect(c, SkRect::MakeXYWH(x, 0.f, 1.f, s.height()), GridBar);

            int num, den;
            map.signatureOf(b, num, den);
            const double barTick { double(map.barTick(b)) }, beatTicks { double(Ppq * 4 / den) };
            const double pxPerBeat { pxBetween(barStart, map.frameAt(barTick + beatTicks)) };

            if (every > 1 || pxPerBeat < 9.0)
                continue;

            const int divisions { pxPerBeat / 4.0 >= 9.0 ? 4 : 1 };

            for (int i = 1; i < num * divisions; i++)
            {
                const float tx { float(std::round(m_session.frameToX(int64_t(std::llround(map.frameAt(barTick + double(i) * beatTicks / divisions)))))) };
                FillRect(c, SkRect::MakeXYWH(tx, 0.f, 1.f, s.height()), i % divisions == 0 ? GridBeat : GridDiv);
            }
        }
    }

    // Each track's top, added up as they go (trackTop() adds them up from the first)
    double top { -m_session.scrollY };

    for (size_t i = 0; i < tracks.size(); i++)
    {
        const float h { p.laneHeight(tracks[i]) };
        const float y { float(top) };
        top += p.trackSpan(tracks[i]);

        if (y > s.height())
            break;

        if (h <= 0.f || float(top) < 0.f)
            continue;

        FillRect(c, SkRect::MakeXYWH(0.f, y + h - 1.f, s.width(), 1.f), LaneSeparator);

        // A stack's main track: an overview of its subtracks' regions (Logic's), a band for each
        if (p.stackMain(tracks[i]) && y + h >= 0.f)
            drawStackOverview(c, tracks[i], y, h, s.width());

        // Its take lanes (open take folders)
        const float takesHeight { float(p.takeLanes(tracks[i])) * p.takeLaneHeight(tracks[i]) };

        if (takesHeight > 0.f && y + h <= s.height() && y + h + takesHeight >= 0.f)
            drawTakeLanes(c, tracks[i], y + h, s.width());

        // Its automation sub-lanes: darker, with their curves
        if (p.autoView() && tracks[i].autoSubLanesOpen)
            for (size_t k = 0; k < tracks[i].autoSubLanes.size(); k++)
            {
                const Lane lane { int(i), int(k), -1, y + h + takesHeight + float(k) * h, h };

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

    // The automation of the tracks' lanes, over their regions
    double autoTop { 0.0 };

    if (p.autoView())
        for (size_t i = 0; i < tracks.size(); i++)
        {
            const float h { p.laneHeight(tracks[i]) };
            const float y { float(autoTop - m_session.scrollY) };
            autoTop += p.trackSpan(tracks[i]);

            if (y <= s.height() && y + h >= 0.f && !tracks[i].autoDisplayOff)
                drawAutomation(c, tracks[i], tracks[i].autoShown, { int(i), -1, -1, y, h }, s.width(), true);
        }

    // The cycle's ends, down the workspace
    if (const auto &st { p.state() }; st.cycle && st.cycleEnd > st.cycleStart)
        for (const int64_t f : { st.cycleStart, st.cycleEnd })
            FillRect(c, SkRect::MakeXYWH(float(std::round(m_session.frameToX(f))), 0.f, 1.f, s.height()), SkColorSetA(CycleYellow, 0x90));

    m_waves.trim();
}

void Workspace::drawOverlay(SkCanvas &c, const SkSize &s)
{
    const Project &p { m_session.project };
    const auto &tracks { p.tracks() };

    // What's being recorded
    for (const Session::Take &take : m_session.takes())
    {
        const int index { p.trackIndex(take.trackId) };

        if (index < 0 || take.start < 0)
            continue;

        const float h { p.laneHeight(tracks[size_t(index)]) };
        drawTake(c, take, float(p.trackTop(index) - m_session.scrollY), h, s.width());
    }

    drawDropPreview(c, s.width());

    drawToolOverlay(c, s);
    drawFlexOverlay(c, s);

    if (p.autoView())
        drawAutoHelpTag(c, s);

    m_waves.trim();
}

Workspace::Hit Workspace::hitTest(const SkPoint &p) noexcept
{
    Hit hit;
    hit.track = trackAt(p.y());
    auto &tracks { m_session.project.tracks() };

    if (hit.track < 0 || hit.track >= int(tracks.size()))
        return hit;

    const Track &track { tracks[size_t(hit.track)] };

    // Sub-lanes and take lanes have no regions
    if (Lane lane; laneAt(p.y(), lane) && (lane.sub >= 0 || lane.take >= 0))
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
        // name strip, the right one loops (not a take folder's: they don't loop)
        const double edge { std::min(6.0, (x1 - x0) / 4.0) };
        hit.part = p.x() - x0 < edge ? Part::Left : x1 - p.x() <= edge ? (upper && !r.takeFolder() ? Part::Loop : Part::Right) : Part::Body;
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

void Workspace::pointerButtonEvent(const CZPointerButtonEvent &event)
{
    TileLayer::pointerButtonEvent(event);

    // The right button with a tool of its own (Settings › General › Right Mouse Button: Is
    // Assignable to a Tool) does what the left one does, with the Right-click tool
    CZPointerButtonEvent e { event };
    using RightButton = Settings::RightButton;
    const RightButton right { m_session.settings.rightButton };

    if (e.button == BTN_RIGHT && ((e.pressed && right == RightButton::Tool) || (!e.pressed && m_rightAsLeft)))
    {
        m_rightAsLeft = e.pressed;
        e.button = BTN_LEFT;
    }
    else if (e.button == BTN_LEFT && e.pressed)
        m_rightAsLeft = false;

    if (e.pressed)
        m_session.onGrab.notify();
    Project &project { m_session.project };
    const SkPoint p { pointerPos() };

    if (!e.pressed)
    {
        if (e.button == BTN_LEFT)
        {
            if (m_compDrag != CompDrag::None)
                takeRelease();
            else if (m_flexDrag != FlexDrag::None)
                flexRelease();
            else if (m_toolDrag != ToolDrag::None)
                toolRelease();
            else if (m_autoDrag != AutoDrag::None)
                autoRelease();
            else
                endDrag();
        }

        return;
    }

    m_session.onEndEditing.notify();
    m_tool = e.button != BTN_LEFT ? Tool::Pointer : m_rightAsLeft ? m_session.rightTool : currentTool();

    // Take lanes: Quick Swipe Comping
    if (takePress(e, p))
        return;

    // A take folder's disclosure triangle and its menu, whatever the tool
    if (const Hit folderHit { hitTest(p) }; folderPress(e, p, folderHit, false))
        return;

    // Automation lanes take the presses, but on the regions' name strips (and of the tools that
    // edit regions)
    const bool automationTool { m_tool == Tool::Pointer || m_tool == Tool::Pencil || m_tool == Tool::Eraser ||
                                m_tool == Tool::AutoSelect || m_tool == Tool::AutoCurve };

    if (automationTool && autoPress(e, p))
        return;

    Hit hit { hitTest(p) };

    if (hit.track >= 0 && hit.track < int(project.tracks().size()))
        project.selectTrack(project.tracks()[size_t(hit.track)].id);

    const bool twice { e.button == BTN_LEFT && doubleClick() };
    const Track *laneTrack { hit.track >= 0 && hit.track < int(project.tracks().size()) ? &project.tracks()[size_t(hit.track)] : nullptr };
    m_session.focus = Session::Focus::Tracks;

    // Flex: markers and Flex Pitch's notes on the waveforms (TracksFlex.cpp)
    if (flexPress(e, p, twice))
    {
        redraw();
        return;
    }

    if (e.button == BTN_RIGHT)
    {
        m_session.workspaceTarget = { laneTrack ? laneTrack->id : 0, std::max<int64_t>(0, m_session.xToFrame(p.x())) };

        if (hit.regionId)
        {
            if (const Region *r { project.findRegion(hit.regionId) }; r && !r->selected)
                project.selectRegion(hit.regionId);
        }

        // Settings › General › Right Mouse Button: the Tool menu (its tool becomes the Left-click
        // one), the shortcut menu, or both in one
        if (right == RightButton::ToolMenu)
            m_session.ask("tool-menu-left", &e);
        else if (right == RightButton::ToolAndShortcutMenu)
            m_session.ask(hit.regionId ? "tool-region-menu" : "tool-workspace-menu", &e);
        else
            m_session.ask(hit.regionId ? "region-menu" : "workspace-menu", &e);

        return;
    }

    if (e.button != BTN_LEFT)
        return;

    // The tools (the Pointer's own work goes on below)
    if (toolPress(e, p, hit))
    {
        redraw();
        return;
    }

    hit = hitTest(p); // The Pointer in a marquee split the regions there

    if (!hit.regionId)
    {
        project.clearRegionSelection();

        // A double click on a software instrument track's lane: an empty MIDI region, a bar long, there
        if (twice && laneTrack && laneTrack->instrumentTrack())
        {
            const int64_t bar { project.barAtFrame(std::max<int64_t>(0, m_session.xToFrame(p.x()))) };
            const int64_t at { project.barFrame(bar) };
            project.addMidiRegion(laneTrack->id, at, project.barFrame(bar + 1) - at);
        }

        return;
    }

    const Region *r { project.findRegion(hit.regionId) };

    // A double click on a take folder opens or closes it
    if (twice && r && r->takeFolder() && hit.part == Part::Body && folderPress(e, p, hit, true))
        return;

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

    m_drag = r && r->locked && hit.part != Part::Loop ? Drag::None : Drag::Pending;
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
            const int64_t maxEnd { r->midi || (!r->source && !r->takeFolder()) ? INT64_MAX / 4 : grabbed->position + r->contentLength() - grabbed->offset };
            r->length = std::clamp(m_session.snapFrame(end + delta), grabbed->position + minLength, maxEnd) - grabbed->position;
        }
    }

    // Logic's help tag: where it goes, how long it is
    if (const Region *r { project.findRegion(m_grabbed) })
    {
        if (m_drag == Drag::Move)
            m_helpTag = TagInfo { m_copy ? "Copy Region" : "Move Region", { { "Position", barsText(r->position, false) }, { "Length", barsText(r->length, true) } } };
        else if (m_drag == Drag::Loop)
            m_helpTag = TagInfo { "Loop Region", { { "Position", barsText(r->position, false) },
                                                   { "Length", barsText(r->loop ? (r->loopSpan > 0 ? r->loopSpan : r->length) : r->length, true) } } };
        else
            m_helpTag = TagInfo { "Resize Region", { { "Position", barsText(r->position, false) }, { "Length", barsText(r->length, true) } } };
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
    m_helpTag.reset();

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
    TileLayer::pointerMoveEvent(e);
    const SkPoint p { pointerPos() };

    if (m_compDrag != CompDrag::None)
    {
        takeMove(p);
        return;
    }

    if (m_flexDrag != FlexDrag::None)
    {
        flexMove(p);
        return;
    }

    if (m_toolDrag != ToolDrag::None)
    {
        toolMove(p);
        return;
    }

    if (m_autoDrag != AutoDrag::None || (m_drag == Drag::None && m_session.project.autoView()))
    {
        autoMove(p);

        if (m_autoDrag != AutoDrag::None)
            return;
    }

    if (m_drag == Drag::None)
    {
        if (!updateFlexCursor(p))
            updateCursor(p);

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
    m_helpAt = p;
}

void Workspace::pointerLeaveEvent(const CZPointerLeaveEvent &e)
{
    TileLayer::pointerLeaveEvent(e);

    if (!m_flexGhost.empty())
    {
        m_flexGhost.clear();
        redrawOverlay();
    }

    if (m_drag == Drag::None && m_toolDrag == ToolDrag::None)
    {
        setCursor(CZCursorShape::Default);
        showLoopPointer(false);
        ClearCursorImage();
        m_toolCursorShown = false;

        if (m_helpTag)
        {
            m_helpTag.reset();
            redraw();
        }
    }
}

void Workspace::showLoopPointer(bool show) noexcept
{
    if (show == m_loopPointerShown)
        return;

    m_loopPointerShown = show;

    if (show)
        ShowCursorImage(LoopPointerImage, [](SkCanvas &c){ DrawLoopPointer(c, 24.f); }, { 12, 12 });
    else
        ClearCursorImage();
}

/* ----------------------------------------- GrooveStrip ----------------------------------------- */

GrooveStrip::GrooveStrip(Session &session, uint64_t trackId, AKNode *parent) noexcept :
    AKCanvas(parent), m_session(session), m_id(trackId)
{
    layout().setPositionType(YGPositionTypeAbsolute);
    layout().setPosition(YGEdgeLeft, 0.f);
    layout().setPosition(YGEdgeTop, 0.f);
    layout().setWidth(Width);
    layout().setHeightPercent(100.f);
    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & Project::Structure)
            redraw();
    });
    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        const Track *t { m_session.project.track(m_id) };
        const bool any { std::any_of(m_session.project.tracks().begin(), m_session.project.tracks().end(), [](const Track &x){ return x.groove; }) };

        if (t && t->groove)
            return { "Groove Track", "This track is the groove track: the tracks that match it play with its timing. Click the star to turn it off." };

        if (any)
            return { "Match Groove Track", t && t->kind == Track::Kind::Audio
                ? "When checked, this track's audio plays with the groove track's timing: Flex (turned on if it's off) moves its transients to the groove's hits."
                : "When checked, this track's MIDI regions play with the groove track's timing (their notes move to its hits)." };

        return { "Set Groove Track", "Click the star to make this track the groove track: other tracks can then match its timing." };
    });
}

static SkPath StarPath(float cx, float cy, float r)
{
    SkPathBuilder b;

    for (int i = 0; i < 10; i++)
    {
        const float a { -SK_ScalarPI / 2.f + float(i) * SK_ScalarPI / 5.f };
        const float rr { i % 2 == 0 ? r : r * 0.45f };
        const SkPoint q { cx + rr * std::cos(a), cy + rr * std::sin(a) };

        if (i == 0)
            b.moveTo(q);
        else
            b.lineTo(q);
    }

    b.close();
    return b.detach();
}

void GrooveStrip::draw(SkCanvas &c, const SkSize &s)
{
    const Project &p { m_session.project };
    const Track *t { p.track(m_id) };

    if (!t)
        return;

    const bool any { std::any_of(p.tracks().begin(), p.tracks().end(), [](const Track &x){ return x.groove; }) };
    const float cx { s.width() * 0.5f }, cy { std::round(s.height() * 0.5f) };
    SkPaint paint;
    paint.setAntiAlias(true);

    // A column of its own, a shade darker than the header (Logic's groove track column)
    if (any || m_hover)
        FillRect(c, SkRect::MakeWH(s.width(), s.height()), 0x22000000);

    FillRect(c, SkRect::MakeXYWH(s.width() - 1.f, 0.f, 1.f, s.height()), 0x30000000);

    // The groove track: a gold star. Without one, a gray star under the pointer: click to make it this one
    if (t->groove || (!any && m_hover && !t->aux()))
    {
        paint.setColor(t->groove ? 0xFFF2B53A : 0xFF8A8A8A);
        c.drawPath(StarPath(cx, cy, 5.5f), paint);
        return;
    }

    // Match Groove Track
    if (any && !t->aux())
    {
        const SkRect box { SkRect::MakeXYWH(std::round(cx - 5.5f), cy - 5.5f, 11.f, 11.f) };
        FillRRect(c, box, 2.5f, t->matchGroove ? Accent : 0xFF5A5A5A);

        if (t->matchGroove)
        {
            SkPathBuilder mark;
            mark.moveTo(box.left() + 2.5f, box.centerY());
            mark.lineTo(box.left() + 4.8f, box.bottom() - 2.8f);
            mark.lineTo(box.right() - 2.3f, box.top() + 2.6f);
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setStrokeWidth(1.6f);
            paint.setStrokeCap(SkPaint::kRound_Cap);
            paint.setColor(SK_ColorWHITE);
            c.drawPath(mark.detach(), paint);
        }
    }
}

void GrooveStrip::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (!e.pressed || e.button != BTN_LEFT)
        return;

    Project &p { m_session.project };
    const Track *t { p.track(m_id) };

    if (!t || t->aux())
        return;

    const bool any { std::any_of(p.tracks().begin(), p.tracks().end(), [](const Track &x){ return x.groove; }) };

    if (t->groove)
        p.setGrooveTrack(0);
    else if (any)
        p.setMatchGroove(m_id, !t->matchGroove);
    else
        p.setGrooveTrack(m_id);
}

void GrooveStrip::pointerEnterEvent(const CZPointerEnterEvent &e)
{
    AKCanvas::pointerEnterEvent(e);
    m_hover = true;
    redraw();
}

void GrooveStrip::pointerLeaveEvent(const CZPointerLeaveEvent &e)
{
    AKCanvas::pointerLeaveEvent(e);
    m_hover = false;
    redraw();
}

/* ------------------------------------------ ToolButton ----------------------------------------- */

ToolButton::ToolButton(Session &session, ToolSlot slot, AKNode *parent) noexcept :
    AKCanvas(parent), m_session(session), m_slot(slot)
{
    layout().setWidth(38.f);
    layout().setHeight(20.f);
    m_session.onToolChanged.subscribe(this, [this]{ redraw(); });

    if (slot == ToolSlot::Command)
        QuickHelp::Set(this, "Control-click Tool", "The tool used while ⌃ is held when clicking in the Tracks area. Click to choose it.");
    else if (slot == ToolSlot::Right)
        QuickHelp::Set(this, "Right-click Tool", "The tool of the right mouse button in the Tracks area (Settings › General › Right Mouse Button: Is Assignable to a Tool). Click to choose it.");
    else
        QuickHelp::Set(this, "Left-click Tool", "The tool of the pointer in the Tracks area. Click to choose it, or press T over the tracks (T twice: the Pointer).");

    // Its tool's name and key (Logic's tooltip)
    CZ::MHelpTag::SetDynamic(this, [this]{
        const ToolInfo &info { Info(m_session.tool(m_slot)) };
        const char *which { m_slot == ToolSlot::Command ? "Control-click Tool: " : m_slot == ToolSlot::Right ? "Right-click Tool: " : "Left-click Tool: " };
        return std::pair { std::string(which) + info.name, std::string(info.key) };
    });
}

void ToolButton::draw(SkCanvas &c, const SkSize &s)
{
    FillRRect(c, SkRect::MakeWH(s.width(), s.height()), 4.f, m_hover ? PaneBarButtonHover : PaneBarButton);
    setOpaque(4.f);
    DrawToolIcon(c, m_session.tool(m_slot), SkRect::MakeXYWH(5.f, (s.height() - 16.f) * 0.5f, 16.f, 16.f));

    // The arrow: a menu
    SkPathBuilder arrow;
    const float ax { s.width() - 9.f }, ay { s.height() * 0.5f - 1.5f };
    arrow.moveTo(ax - 3.f, ay);
    arrow.lineTo(ax + 3.f, ay);
    arrow.lineTo(ax, ay + 3.5f);
    arrow.close();
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(0xFFD8D8D8);
    c.drawPath(arrow.detach(), p);
}

void ToolButton::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (!e.pressed || e.button != BTN_LEFT)
        return;

    m_session.menuBelow = worldRect();
    m_session.ask(m_slot == ToolSlot::Command ? "tool-menu-cmd" : m_slot == ToolSlot::Right ? "tool-menu-right" : "tool-menu-left", &e);
}

void ToolButton::pointerEnterEvent(const CZPointerEnterEvent &e)
{
    AKCanvas::pointerEnterEvent(e);
    m_hover = true;
    redraw();
}

void ToolButton::pointerLeaveEvent(const CZPointerLeaveEvent &e)
{
    AKCanvas::pointerLeaveEvent(e);
    m_hover = false;
    redraw();
}

/* ---------------------------------------- PlayheadMarker --------------------------------------- */

PlayheadMarker::PlayheadMarker(AKNode *parent) noexcept : AKCanvas(parent)
{
    setPassive();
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
    m_headersParked.setVisible(false);
    m_barSpacer.setPassive();
    StyleText(m_zoomLabel, 11.5f, TextSecondary);

    // Show/Hide Automation (A), like the button in Logic's Tracks area menu bar
    m_autoButton.layout().setWidth(34.f);
    m_autoButton.layout().setHeight(20.f);
    m_autoButton.setColors(PaneBarButton, Accent);
    m_autoButton.setOn(m_session.project.autoView());
    m_autoButton.onClick.subscribe(this, [this]{ m_session.project.setAutoView(!m_session.project.autoView()); });

    // Show/Hide Flex (⌃F; Logic's ⌘F), beside it as in Logic
    m_flexButton.layout().setWidth(30.f);
    m_flexButton.layout().setHeight(20.f);
    m_flexButton.setColors(PaneBarButton, Accent);
    m_flexButton.setOn(m_session.project.flexView());
    m_flexButton.onClick.subscribe(this, [this]{ m_session.project.setFlexView(!m_session.project.flexView()); });

    // Catch (Logic's, at the left of its Tracks area's bar): the view follows the playhead
    m_catch.layout().setWidth(30.f);
    m_catch.layout().setHeight(20.f);
    m_catch.setColors(PaneBarButton, Accent);
    m_catch.setOn(m_session.catchTracks);
    m_catch.onClick.subscribe(this, [this]{ m_session.setCatch(false, !m_session.catchTracks); });
    m_session.onCatchChanged.subscribe(this, [this]{
        m_catch.setOn(m_session.catchTracks);
        m_caughtAt = -1; // Turned on: the playhead is shown right away
        updatePlayhead();
    });

    // The Right-click tool's menu, only when the right button is assignable to a tool
    const auto syncRightTool { [this]{ m_rightTool.setVisible(m_session.settings.rightButton == Settings::RightButton::Tool); } };
    syncRightTool();
    m_session.onSettingsChanged.subscribe(this, [syncRightTool]{ syncRightTool(); });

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
    m_headerSpacer.layout().setFlex(1.f);
    m_globalButton.layout().setWidth(32.f);
    m_globalButton.layout().setHeight(20.f);
    m_globalButton.setColors(HeaderToolbarButton, Accent);
    m_globalButton.setOn(m_session.project.globalTracksShown());
    m_globalButton.onClick.subscribe(this, [this]{ m_session.project.setGlobalTracksShown(!m_session.project.globalTracksShown()); });
    m_globalButton.onRightPress = [this](const CZPointerButtonEvent &e){
        const SkIRect r { m_globalButton.worldRect() };
        m_session.menuBelow = r;
        ShowGlobalTracksMenu(m_session, &e);
    };
    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Global | Project::Layout))
            m_globalButton.setOn(m_session.project.globalTracksShown());
    });
    QuickHelp::Set(&m_globalButton, "Global Tracks", "Shows or hides the global tracks over the tracks: Arrangement (the song's sections), "
                   "Marker, Signature (time and key) and Tempo. Right click chooses which are shown. (⌥G)");
    CZ::MHelpTag::Set(&m_globalButton, "Show/Hide Global Tracks", "⌥G");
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
        m_flexButton.setOn(m_session.project.flexView());

        if (changes & (Project::Structure | Project::MixerCh | Project::Selection | Project::Layout | Project::Routing | Project::Automation | Project::Plugins |
                       Project::Flex))
            syncHeaders();

        if (changes & (Project::Structure | Project::Regions | Project::Selection | Project::Tempo | Project::Cycle | Project::MixerCh | Project::Layout |
                       Project::Automation | Project::Plugins | Project::Flex | Project::FlexAudio))
            m_workspace.redraw();

        if (changes & (Project::Tempo | Project::Cycle))
            m_ruler.redraw();

        if (changes & (Project::Structure | Project::Layout))
            applyScroll();
    });

    m_session.onViewChanged.subscribe(this, [this]{
        applyScroll();
        m_snap.setOn(m_session.snap);
        // The ruler only shows the time: not on scrolling up or down
        if (m_session.scrollX != m_rulerX || m_session.pxPerSecond != m_rulerZoom)
        {
            m_rulerX = m_session.scrollX;
            m_rulerZoom = m_session.pxPerSecond;
            m_ruler.redraw();
        }

        m_workspace.viewChanged();
        updatePlayhead();
    });

    m_session.onTick.subscribe(this, [this]{
        updatePlayhead();

        // Those in the list (see updateVisibleHeaders())
        for (auto &h : m_headers)
            if (h->isSubchildOf(&m_headersList))
                h->updateLevel();

        for (auto &h : m_subHeaders)
            if (h->parent())
                h->update();

        // The recording grows
        m_playhead.setRecording(m_session.recording());

        // The recording grows (over the tiles), the automation being written too (and the values on
        // the curves move: in the tiles)
        const bool recording { m_session.recording() };

        if (!m_session.autoPasses().empty() || (m_session.project.autoView() && m_session.playing()))
            m_workspace.redraw();
        else if (recording || m_hadTakes)
            m_workspace.redrawOverlay();

        m_hadTakes = recording;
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

    /* Tools */

    m_session.onMarqueeChanged.subscribe(this, [this]{ m_workspace.redrawOverlay(); });
    m_regionName.setVisible(false);
    m_regionName.layout().setPositionType(YGPositionTypeAbsolute);
    m_regionName.layout().setHeight(20.f);
    m_regionName.onSubmit.subscribe(this, [this](const std::string &){ endRegionRename(true); });
    m_regionName.onCancel.subscribe(this, [this]{ endRegionRename(false); });
    m_session.onEndEditing.subscribe(this, [this]{ endRegionRename(true); });
    m_workspace.onRenameRegion = [this](uint64_t id, const SkRect &rect){
        const Region *r { m_session.project.findRegion(id) };

        if (!r)
            return;

        // Over its name strip, in the column's coordinates
        const SkIRect ws { m_workspace.worldRect() }, col { m_right.worldRect() };
        m_renamedRegion = id;
        m_regionName.layout().setPosition(YGEdgeLeft, rect.left() + float(ws.x() - col.x()));
        m_regionName.layout().setPosition(YGEdgeTop, rect.top() + float(ws.y() - col.y()) - 2.f);
        m_regionName.layout().setWidth(std::clamp(rect.width(), 120.f, 320.f));
        m_regionName.setVisible(true);
        m_regionName.setText(r->name);
        m_regionName.editor.selectAll();
        m_regionName.focus();
    };

    QuickHelp::Set(&m_autoButton, "Show/Hide Automation", "Shows the tracks' automation: curves on their lanes, a mode and a parameter in each header. (A)");
    QuickHelp::Set(&m_snap, "Snap", "When on, regions and the playhead snap to the grid: bars, beats or divisions, depending on the zoom. Hold Control while dragging to move freely. (⌃G)");
    QuickHelp::Set(&m_zoomOut, "Zoom Out", "Shows more of the timeline. Also ⌃←, Option-scroll, Control-scrolling sideways or pinching. (Control-scrolling up or down makes every track taller or shorter.)");
    QuickHelp::Set(&m_zoomIn, "Zoom In", "Shows the timeline in more detail. Also ⌃→, Option-scroll, Control-scrolling sideways or pinching. (Control-scrolling up or down makes every track taller or shorter.)");
    QuickHelp::Set(&m_add, "New Track", "Adds an audio track below the selected one. (⌃⌥A)");
    QuickHelp::Set(&m_catch, "Catch", "When on, the Tracks area follows the playhead: the page turns when it reaches the right end. Scrolling by hand while playing turns it off; starting playback or moving the playhead turns it on again (Settings › General › Catch). (`)");
    CZ::MHelpTag::Set(&m_catch, "Catch Playhead Position", "`");
    CZ::MHelpTag::Set(&m_autoButton, "Show/Hide Automation", "A");
    QuickHelp::Set(&m_flexButton, "Show/Hide Flex", "Shows Flex: each audio track's Flex button and Flex menu in its header, and on its regions the "
                   "transients and flex markers (Flex Time) or the notes (Flex Pitch). Click a waveform's upper half to make a flex marker, its lower "
                   "half to make three, then drag to stretch the audio. (⌃F)");
    CZ::MHelpTag::Set(&m_flexButton, "Show/Hide Flex", "⌃F");
    CZ::MHelpTag::Set(&m_snap, "Snap", "⌃G");
    CZ::MHelpTag::Set(&m_zoomOut, "Zoom Out", "⌃←");
    CZ::MHelpTag::Set(&m_zoomIn, "Zoom In", "⌃→");
    CZ::MHelpTag::Set(&m_add, "New Audio Track", "⌃⌥A");

    m_snap.setOn(m_session.snap);
    rebuildHeaders();
    applyScroll();
}

void TracksArea::endRegionRename(bool apply) noexcept
{
    if (!m_renamedRegion)
        return;

    const uint64_t id { std::exchange(m_renamedRegion, 0) };
    const std::string name { m_regionName.text() };
    m_regionName.editor.setKeyboardFocus(false);
    m_regionName.setVisible(false);

    if (apply)
        m_session.project.renameRegion(id, name);
}

void TracksArea::rebuildHeaders() noexcept
{
    const Project &p { m_session.project };
    std::vector<std::tuple<uint64_t, size_t, bool>> shown;

    for (const Track &t : p.tracks())
        shown.emplace_back(t.id, p.autoView() && t.autoSubLanesOpen ? t.autoSubLanes.size() : 0, p.takeLanes(t) > 0);

    // Only when tracks were added, removed or reordered, or sub-lanes shown or hidden (a rename
    // comes from inside a header)
    if (shown == m_headersShown)
        return;

    m_headersShown = shown;
    m_subHeaders.clear();
    m_takeHeaders.clear();
    m_headers.clear();
    m_headerScenes.clear();
    m_trackRows.clear();
    static const bool subScenes { getenv("LV_HEADER_SUBSCENES") != nullptr };

    for (const auto &[id, subs, takes] : shown)
    {
        // Experiment: each header in a sub-scene of its own, moved as one image while scrolling
        AKNode *row { &m_headersList };

        if (subScenes)
        {
            m_headerScenes.emplace_back(std::make_unique<AKSubScene>(&m_headersList));
            m_headerScenes.back()->layout().setFlexShrink(0.f);
            row = m_headerScenes.back().get();
        }

        m_headers.emplace_back(std::make_unique<TrackHeader>(m_session, id, row));
        m_headers.back()->onReorder = [this, id](float y, bool done){
            if (done)
                endReorder(id, y);
            else
                showReorder(id, y);
        };

        m_trackRows.push_back({ subScenes ? static_cast<AKNode*>(m_headerScenes.back().get()) : m_headers.back().get() });

        if (takes)
        {
            m_takeHeaders.emplace_back(std::make_unique<TakeLanesHeader>(m_session, id, &m_headersList));
            m_trackRows.back().push_back(m_takeHeaders.back().get());
        }

        for (size_t k = 0; k < subs; k++)
        {
            m_subHeaders.emplace_back(std::make_unique<AutoRow>(m_session, id, int(k), &m_headersList));
            m_trackRows.back().push_back(m_subHeaders.back().get());
        }
    }

    // All in the list for now: only those in view stay
    m_rowsFrom = 0;
    m_rowsTo = m_trackRows.size();
    updateVisibleHeaders();
}

void TracksArea::updateVisibleHeaders() noexcept
{
    const Project &p { m_session.project };
    const auto &tracks { p.tracks() };
    const size_t count { m_trackRows.size() };

    if (count != tracks.size())
        return;

    // The tracks in view, with a margin
    const double margin { 300.0 }, viewTop { m_session.scrollY - margin };
    const double viewBottom { m_session.scrollY + double(std::max(m_headersClip.worldRect().height(), 1)) + margin };
    size_t from { count }, to { count };
    double top { 0.0 }, fromTop { 0.0 };

    for (size_t i = 0; i < count; i++)
    {
        const double span { p.trackSpan(tracks[i]) };

        if (top >= viewBottom)
        {
            to = i;
            break;
        }

        if (from == count && top + span > viewTop)
        {
            from = i;
            fromTop = top;
        }

        top += span;
    }

    if (from == count)
        from = to = count;

    // And the one being edited or dragged (its name field, its fader…): it stays
    const AKNode *focus { scene() ? scene()->keyboardFocus() : nullptr };
    const AKNode *grab { scene() ? scene()->pointerGrab() : nullptr };

    for (size_t i = m_rowsFrom; i < m_rowsTo && i < count; i++)
        for (const AKNode *row : m_trackRows[i])
            if ((focus && (focus == row || focus->isSubchildOf(row))) || (grab && (grab == row || grab->isSubchildOf(row))))
            {
                if (i < from)
                    fromTop = p.trackTop(int(i));

                from = std::min(from, i);
                to = std::max(to, i + 1);
            }

    if (from != m_rowsFrom || to != m_rowsTo)
    {
        // Out: those no longer in range
        for (size_t i = m_rowsFrom; i < m_rowsTo && i < count; i++)
            if (i < from || i >= to)
                for (AKNode *row : m_trackRows[i])
                    row->setParent(&m_headersParked);

        const size_t keptFrom { std::max(from, m_rowsFrom) }, keptTo { std::min(to, m_rowsTo) };

        if (keptFrom >= keptTo)
        {
            // None kept: all of them, in order
            for (size_t i = from; i < to; i++)
                for (AKNode *row : m_trackRows[i])
                    row->setParent(&m_headersList);
        }
        else
        {
            // Those above the kept ones go before them, those below after them
            AKNode *first { m_trackRows[keptFrom].front() };

            for (size_t i = keptFrom; i-- > from; )
                for (auto it = m_trackRows[i].rbegin(); it != m_trackRows[i].rend(); it++)
                {
                    (*it)->insertBefore(first);
                    first = *it;
                }

            for (size_t i = keptTo; i < to; i++)
                for (AKNode *row : m_trackRows[i])
                    row->setParent(&m_headersList);
        }

        m_rowsFrom = from;
        m_rowsTo = to;
    }

    m_headersList.layout().setPosition(YGEdgeTop, float(std::round(fromTop) - std::round(m_session.scrollY)));
}


int TracksArea::reorderGap(float y) const noexcept
{
    // The gap between tracks closest to @p y (a height in the window): 0 above the first, the
    // count of tracks below the last
    const Project &p { m_session.project };
    const double content { double(y - float(m_headersClip.worldRect().y())) + m_session.scrollY };
    int gap { 0 };

    for (int i = 0; i < int(p.tracks().size()); i++)
        if (content > p.trackTop(i) + double(p.trackSpan(p.tracks()[size_t(i)])) * 0.5)
            gap = i + 1;

    return gap;
}

void TracksArea::showReorder(uint64_t trackId, float y) noexcept
{
    const Project &p { m_session.project };
    const int from { p.trackIndex(trackId) };

    if (from < 0)
        return;

    const Track &t { p.tracks()[size_t(from)] };
    const SkIRect area { worldRect() }, clip { m_headersClip.worldRect() }, left { m_left.worldRect() };
    const float top { float(clip.y() - area.y()) };
    const auto rowY { [&](int index){ return top + float(p.trackTop(index) - m_session.scrollY); } };

    // Near the top or bottom of the list: it scrolls
    if (y < float(clip.y()) + 16.f)
        m_session.setScroll(m_session.scrollX, m_session.scrollY - 12.0);
    else if (y > float(clip.bottom()) - 16.f)
        m_session.setScroll(m_session.scrollX, m_session.scrollY + 12.0);

    if (!m_reorder.visible())
        m_reorderGrab = y - (float(clip.y()) + float(p.trackTop(from) - m_session.scrollY)); // Where in it it was taken

    const int gap { reorderGap(y) };
    const auto ids { reorderIds(trackId) };
    const bool stays { ids.size() == 1 && !p.stackMain(t) && (gap == from || gap == from + 1) && p.stackAtGap(gap) == t.stack };
    const float lineY { std::clamp(rowY(gap), top, float(area.height()) - 2.f) };
    const float height { p.laneHeight(t) };

    ReorderOverlay::Look look;
    look.left = SkRect::MakeXYWH(0.f, rowY(from), float(area.width()), p.trackSpan(t));
    look.count = int(ids.size());

    for (const uint64_t id : ids)
        if (const int i { p.trackIndex(id) }; id != trackId && i >= 0)
            look.alsoLeft.push_back(SkRect::MakeXYWH(0.f, rowY(i), float(area.width()), p.trackSpan(p.tracks()[size_t(i)])));
    look.ghost = SkRect::MakeXYWH(float(left.x() - area.x()) + 4.f, y - float(area.y()) - m_reorderGrab, float(left.width()) - 8.f, height);
    look.line = stays ? SkRect::MakeEmpty() : SkRect::MakeXYWH(0.f, lineY - 1.f, float(area.width()), 2.f);
    look.color = ColorsFull[t.color % ColorCount];
    look.number = std::to_string(from + 1);
    look.name = t.name;
    m_reorder.show(look);
}

void TracksArea::endReorder(uint64_t trackId, float y) noexcept
{
    m_reorder.hide();
    const int gap { reorderGap(y) };

    if (m_session.project.trackIndex(trackId) < 0 || !m_session.later)
        return;

    // Out of the header's own event (moving them remakes the headers). The selected tracks, if it's one of them
    m_session.later([this, ids = reorderIds(trackId), gap]{ m_session.project.moveTracks(ids, gap); });
}

std::vector<uint64_t> TracksArea::reorderIds(uint64_t trackId) const
{
    const Project &p { m_session.project };

    if (!p.trackSelected(trackId))
        return { trackId };

    std::vector<uint64_t> ids;

    for (const uint64_t id : p.selectedTrackIds())
        if (p.trackIndex(id) >= 0)
            ids.push_back(id);

    return ids.empty() ? std::vector<uint64_t> { trackId } : ids;
}

void TracksArea::syncHeaders() noexcept
{
    for (auto &h : m_headers)
        h->sync();

    for (auto &h : m_takeHeaders)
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
    updateVisibleHeaders();
}

void TracksArea::updatePlayhead() noexcept
{
    const double width { double(m_right.worldRect().width()) };
    double x { m_session.frameToX(m_session.playhead()) };

    // Catch: while playing, the view turns the page when the playhead reaches its right end; moved
    // out of view (Go to Beginning, a click in the Piano Roll's ruler), the view goes to it
    const int64_t at { m_session.playhead() };
    const bool moved { std::exchange(m_caughtAt, at) != at };

    if (m_session.catchTracks && (m_session.playing() || moved) && width > 100.0 && (x > width - 24.0 || x < 0.0))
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
        {
            // Out of view, its header isn't in the list: scrolled to it first
            if (!h->isSubchildOf(&m_headersList))
            {
                const int index { m_session.project.trackIndex(h->trackId()) };
                m_session.setScroll(m_session.scrollX, m_session.project.trackTop(index));
                applyScroll();
            }

            h->rename();
        }
}

void TracksArea::layoutEvent(const CZLayoutEvent &e)
{
    AKContainer::layoutEvent(e);
    applyScroll();
    m_playheadX = -1e9;
    updatePlayhead();
}

void TracksArea::scaleTrackHeights(double delta) noexcept
{
    Project &p { m_session.project };
    const std::vector<Track> &tracks { p.tracks() };
    HeightScaling &h { m_heightScaling };
    const uint64_t now { CZTime::Us() };

    if (tracks.empty())
        return;

    // A new gesture (a pause, or the tracks changed): scales what the tracks are now
    bool fresh { now - h.lastUs > 400000 || h.base.size() != tracks.size() };

    for (size_t i = 0; !fresh && i < tracks.size(); i++)
        fresh = !h.base.contains(tracks[i].id);

    if (fresh)
    {
        h.base.clear();

        for (const Track &t : tracks)
            h.base[t.id] = t.height;

        h.factor = 1.0;
    }

    h.lastUs = now;

    // No further than where all are at their smallest or largest (so going back responds right away)
    float lo { MaxTrackHeight }, hi { MinTrackHeight };

    for (const auto &[id, height] : h.base)
    {
        lo = std::min(lo, height);
        hi = std::max(hi, height);
    }

    h.factor = std::clamp(h.factor * std::exp(-delta * 0.01), double(MinTrackHeight / hi), double(MaxTrackHeight / lo));

    // What's under the pointer stays there
    const double py { double(AKApp::Get()->pointer().pos().y() - SkIntToScalar(m_workspace.worldRect().y())) };
    const double contentY { py + m_session.scrollY };
    const int index { p.trackIndexAt(contentY) };
    const bool anchored { index >= 0 && index < int(tracks.size()) };
    const double frac { anchored ? (contentY - p.trackTop(index)) / std::max(1.0, double(p.trackSpan(tracks[size_t(index)]))) : 0.0 };

    std::map<uint64_t, float> heights;

    for (const auto &[id, height] : h.base)
        heights[id] = float(double(height) * h.factor);

    p.setTrackHeights(heights);

    if (anchored)
        m_session.setScroll(m_session.scrollX, p.trackTop(index) + frac * double(p.trackSpan(p.tracks()[size_t(index)])) - py);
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

bool TracksArea::event(const CZEvent &e) noexcept
{
    switch (e.type())
    {
    case CZEvent::Type::PointerPinchBegin:
        // More fingers are the desktop's gestures
        m_pinchScale = static_cast<const CZPointerPinchBeginEvent&>(e).fingers == 2 && pointerInside() ? 1.0 : 0.0;

        if (m_pinchScale > 0.0)
            stopGliding();

        return true;
    case CZEvent::Type::PointerPinchUpdate:
        if (const double scale { static_cast<const CZPointerPinchUpdateEvent&>(e).scale }; m_pinchScale > 0.0 && scale > 0.0)
        {
            m_session.setZoom(m_session.pxPerSecond * scale / m_pinchScale, pointerX());
            m_pinchScale = scale;
        }

        return true;
    case CZEvent::Type::PointerPinchEnd:
        m_pinchScale = 0.0;
        return true;
    default:
        return AKContainer::event(e);
    }
}

void TracksArea::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    AKContainer::pointerScrollEvent(e);
    const bool wheel { e.source == CZPointerScrollEvent::Wheel || e.source == CZPointerScrollEvent::WheelLegacy };
    const bool finger { e.source == CZPointerScrollEvent::Finger };
    const double speed { wheel ? 4.0 : finger ? double(AKTheme::ScrollKineticSpeed) : 1.0 };
    const double dx { e.hasX ? double(e.axes.x()) * speed : 0.0 }, dy { e.hasY ? double(e.axes.y()) * speed : 0.0 };

    // Ctrl: scrolling vertically makes every track taller or shorter, horizontally zooms around the pointer
    if (AKCanvas::Ctrl())
    {
        stopGliding();

        if (dy != 0.0 && std::abs(dy) >= std::abs(dx))
            scaleTrackHeights(dy);
        else if (dx != 0.0)
            m_session.setZoom(m_session.pxPerSecond * std::exp(-dx * 0.01), pointerX());

        return;
    }

    // Alt: a mouse wheel zooms around the pointer
    if (wheel && AKCanvas::Alt())
    {
        stopGliding();

        if (dy != 0.0)
            m_session.setZoom(m_session.pxPerSecond * std::exp(-dy * 0.01), pointerX());

        return;
    }

    // Shift: a mouse wheel scrolls along the timeline
    if (wheel && AKCanvas::Shift() && !e.hasX)
    {
        if (dy != 0.0 && m_session.playing())
            m_session.setCatch(false, false);

        if (e.hasY)
            scrollAxis(0, dy, e.source, false);

        return;
    }

    // Scrolled along the timeline by hand while playing: the view stops following the playhead
    if (dx != 0.0 && m_session.playing())
        m_session.setCatch(false, false);

    // Finger sources send 0 when the fingers are lifted
    if (e.hasX)
        scrollAxis(0, dx, e.source, finger && dx == 0.0);

    if (e.hasY)
        scrollAxis(1, dy, e.source, finger && dy == 0.0);
}

}
