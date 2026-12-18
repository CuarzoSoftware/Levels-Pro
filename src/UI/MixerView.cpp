#include <CZ/Marco/Roles/MHelpTag.h>
#include <UI/QuickHelp.h>
#include <linux/input-event-codes.h>
#include <UI/MixerView.h>
#include <CZ/Core/CZTime.h>
#include <CZ/AK/AKApp.h>
#include <CZ/AK/AKScene.h>
#include <cstring>
#include <CZ/Core/Events/CZLayoutEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <CZ/Core/Events/CZPointerLeaveEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace CZ;

namespace LV
{

// Selects the track of a strip's part that was clicked. Not in the Inspector's strips: the track it
// shows is chosen in the Tracks area or the Mixer, clicking in it doesn't change it
static void SelectFromStrip(const AKNode *node, Session &session, uint64_t id)
{
    for (const AKNode *n = node; n; n = n->parent())
        if (const auto *strip { dynamic_cast<const ChannelStrip*>(n) })
        {
            if (strip->inInspector())
                return;

            break;
        }

    // One of several selected: they stay so (a fader or a button then changes them all)
    if (!session.project.trackSelected(id))
        session.project.selectTrack(id);
}

using namespace Theme;

// The arrow of a slot's menu, centered at (cx, cy)
static void DrawChevron(SkCanvas &c, float cx, float cy, SkColor color, float w = 2.5f, float h = 1.25f, float stroke = 1.2f)
{
    SkPaint pen;
    pen.setAntiAlias(true);
    pen.setStyle(SkPaint::kStroke_Style);
    pen.setStrokeWidth(stroke);
    pen.setStrokeCap(SkPaint::kRound_Cap);
    pen.setStrokeJoin(SkPaint::kRound_Join);
    pen.setColor(color);
    SkPathBuilder path;
    path.moveTo(cx - w, cy - h);
    path.lineTo(cx, cy + h);
    path.lineTo(cx + w, cy - h);
    c.drawPath(path.detach(), pen);
}

static std::string FormatDb(float db) noexcept
{
    if (db <= MinGainDb + 0.5f)
        return "-∞";

    char buf[16];
    snprintf(buf, sizeof(buf), "%.1f", std::abs(db) < 0.05f ? 0.0 : double(db));
    return buf;
}

/* ------------------------------------------- ValueBox ------------------------------------------ */

ValueBox::ValueBox(AKNode *parent) noexcept : AKCanvas(parent)
{
    layout().setWidth(29.f);
    layout().setHeight(19.f);
    layout().setFlexShrink(0.f);
}

void ValueBox::setText(const std::string &text, SkColor color) noexcept
{
    if (m_text == text && m_color == color)
        return;

    m_text = text;
    m_color = color;
    redraw();
}

void ValueBox::draw(SkCanvas &c, const SkSize &s)
{
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), Theme::ValueBox);
    setOpaque();
    const SkFont font { Font(10.f) };
    DrawText(c, m_text, s.width() * 0.5f, CenterBaseline(font, 0.f, s.height()), font, m_color, Align::Center);
}

void ValueBox::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (e.button == BTN_LEFT && e.pressed)
        onClick.notify();
}

/* ------------------------------------------ StripLabel ----------------------------------------- */

StripLabel::StripLabel(Session &session, uint64_t trackId, AKNode *parent) noexcept :
    AKCanvas(parent), m_session(session), m_id(trackId)
{
    layout().setHeight(25.f);
    layout().setFlexShrink(0.f);
    layout().setAlignSelf(YGAlignStretch);

    m_edit.setVisible(false);
    m_edit.layout().setPositionType(YGPositionTypeAbsolute);
    m_edit.layout().setPosition(YGEdgeLeft, 2.f);
    m_edit.layout().setPosition(YGEdgeRight, 2.f);
    m_edit.layout().setPosition(YGEdgeTop, 2.f);
    m_edit.layout().setHeight(21.f);
    m_edit.onSubmit.subscribe(this, [this](const std::string &){ endRename(true); });
    m_edit.onCancel.subscribe(this, [this]{ endRename(false); });
    m_edit.editor.onEditingFinished.subscribe(this, [this]{ endRename(true); }); // A click elsewhere
    m_session.onEndEditing.subscribe(this, [this]{ endRename(true); });

    if (trackId == 0)
        setPassive(); // Stereo Out's name can't change: the strip gets the clicks
}

void StripLabel::set(const std::string &text, SkColor color) noexcept
{
    if (m_text == text && m_color == color)
        return;

    m_text = text;
    m_color = color;
    redraw();
}

void StripLabel::draw(SkCanvas &c, const SkSize &s)
{
    FillRect(c, SkRect::MakeWH(s.width(), s.height()), m_color);

    if (SkColorGetA(m_color) == 0xFF)
        setOpaque();

    if (m_renaming)
        return;

    const SkFont font { Font(11.f) };
    DrawText(c, Elide(m_text, font, s.width() - 6.f), s.width() * 0.5f, CenterBaseline(font, 0.f, s.height()), font, Text, Align::Center);
}

void StripLabel::rename() noexcept
{
    const Track *t { m_session.project.track(m_id) };

    if (!t || m_renaming)
        return;

    m_renaming = true;
    m_edit.setVisible(true);
    m_edit.setText(t->name);
    m_edit.editor.selectAll();
    m_edit.focus();
    redraw();
}

void StripLabel::endRename(bool apply) noexcept
{
    if (!m_renaming)
        return;

    m_renaming = false;
    const std::string name { m_edit.text() };
    m_edit.editor.setKeyboardFocus(false);
    m_edit.setVisible(false);
    redraw();

    if (apply && !name.empty())
        m_session.project.renameTrack(m_id, name);
}

void StripLabel::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (!e.pressed || m_id == 0 || m_renaming)
        return;

    // Shift or ⌃: the strip picks the range, or this one in or out (see ChannelStrip)
    if (e.button == BTN_LEFT && (AKCanvas::Shift() || AKCanvas::Ctrl()))
        return;

    SelectFromStrip(this, m_session, m_id);

    if (e.button == BTN_RIGHT)
        m_session.ask("track-menu", &e);
    else if (e.button == BTN_LEFT && doubleClick())
        rename();
}

/* ------------------------------------------ SendSlots ------------------------------------------ */

SendSlots::Row::Row(AKNode *parent) noexcept : AKContainer(YGFlexDirectionRow, false, parent)
{
    setPassive();
    layout().setGap(YGGutterColumn, 1.f);
    layout().setFlexShrink(0.f);
    plate.layout().setFlexGrow(1.f);
    plate.layout().setFlexShrink(1.f);
    knob.layout().setWidth(KnobWidth);
    knob.layout().setHeight(RowHeight);
}

SendSlots::SendSlots(Session &session, uint64_t trackId, AKNode *parent, bool placeholderText) noexcept :
    AKContainer(YGFlexDirectionColumn, false, parent), m_session(session), m_id(trackId), m_placeholderText(placeholderText)
{
    layout().setFlexShrink(0.f);
    layout().setGap(YGGutterRow, Gap);
    layout().setMargin(YGEdgeBottom, 8.f);

    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        if (m_id == 0)
            return {};

        const auto *list { sends() };
        const int row { rowAt(pointerPos().y()) };

        if (!list || row >= int(list->size()))
            return { "Sends", "Click to send a copy of the channel's audio to a bus (an aux plays it: reverbs, delays, "
                              "parallel effects). A bus no aux plays yet gets one." };

        const Send &s { (*list)[size_t(row)] };
        const Track *aux { m_session.project.busReceiver(s.bus) };
        static const char *Modes[] { "before the fader", "after the fader, before the pan", "after the fader and the pan" };
        const std::string title { "Send to Bus " + std::to_string(s.bus + 1) + (aux ? " → " + aux->name : "") };

        if (onKnob(pointerPos().x()))
            return { title, FormatDb(s.levelDb) + " dB. Drag up or down for the level sent (Shift: finer); "
                            "double-click or Option-click: 0 dB. Pressing it shows its aux in the Inspector, at the right of the track." };

        if (onArrow(pointerPos().x()))
            return { title, "Click to choose its bus, where it's taken from (before or after the fader), or to remove it." };

        return { title, FormatDb(s.levelDb) + " dB, " + Modes[int(s.mode)] + (s.bypass ? ", bypassed" : "") +
                        ". Click to " + (s.bypass ? "turn it back on" : "bypass it") + ". Click its arrow (or right-click) "
                        "for its bus, position, or to remove it." };
    });

    sync();
}

const std::vector<Send> *SendSlots::sends() noexcept
{
    const Track *t { m_session.project.track(m_id) };
    return t ? &t->sends : nullptr;
}

int SendSlots::Rows(Project &project) noexcept
{
    size_t most { 0 };

    for (const auto *list : { &project.tracks(), &project.auxes() })
        for (const Track &t : *list)
            most = std::max(most, t.sends.size());

    return int(most) + 1;
}

void SendSlots::update() noexcept
{
    const Track *t { m_session.project.track(m_id) };

    if (!t)
        return;

    std::vector<float> levels;

    for (const Send &send : t->sends)
    {
        const AutoTarget target { AutoTarget::Kind::Send, send.id };
        levels.push_back(m_session.autoPlays(*t, target) ? m_session.autoValueNow(*t, target) : DbToFader(send.levelDb));
    }

    // Only those drawn with a level are compared (an empty slot draws none)
    std::erase_if(levels, [](float v){ return v <= 0.f; });
    std::vector<float> shown { m_shownLevels };
    std::erase_if(shown, [](float v){ return v <= 0.f; });

    if (levels != shown)
        updateRows();
}

void SendSlots::sync() noexcept
{
    layout().setHeight(float(Rows(m_session.project)) * (RowHeight + Gap) - Gap);
    updateRows();
}

void SendSlots::layoutEvent(const CZLayoutEvent &e)
{
    AKContainer::layoutEvent(e);

    // The texts are shortened to fit
    if (e.changes.has(CZLayoutChangeSize))
        updateRows();
}

bool SendSlots::onKnob(float x) const noexcept
{
    return x >= float(worldRect().width()) - KnobWidth;
}

bool SendSlots::onArrow(float x) const noexcept
{
    const float buttonEnd { float(worldRect().width()) - KnobWidth - 1.f };
    return x >= buttonEnd - ArrowWidth && x < buttonEnd;
}

void SendSlots::setHovered(int row) noexcept
{
    if (row == m_hovered)
        return;

    m_hovered = row;
    updateRows();
}

void SendSlots::updateRows() noexcept
{
    const Track *track { m_session.project.track(m_id) };
    const auto *list { sends() };
    size_t count { 0 };

    // A folder stack's main track (a VCA) and Stereo Out have no sends: just the room, so the strips line up
    if (track && !track->folder() && list)
        count = list->empty() ? 1 : list->size() + 1;

    while (m_rows.size() > count)
        m_rows.pop_back();

    while (m_rows.size() < count)
        m_rows.push_back(std::make_unique<Row>(this));

    m_shownLevels.clear();

    if (count == 0)
        return;

    // No sends yet: an empty slot (saying "Sends" where there's no label column: the Inspector),
    // and an empty circle of its color where the knob goes
    if (list->empty())
    {
        Row &row { *m_rows.front() };
        row.plate.setFill(InsertEmpty);
        row.plate.setInsets(0.f, 0.f);
        row.plate.setText(m_placeholderText ? "Sends" : "", PlaceholderText);
        row.knob.setDraw([](SkCanvas &c, const SkSize &s) {
            SkPaint paint;
            paint.setAntiAlias(true);
            paint.setColor(InsertEmpty);
            c.drawCircle(s.width() * 0.5f, s.height() * 0.5f, 7.5f, paint);
        });
        return;
    }

    const SkFont font { Font(9.5f, Weight::Medium) };
    const float buttonWidth { float(worldRect().width()) - KnobWidth - 1.f };

    for (size_t i = 0; i <= list->size(); i++)
    {
        Row &row { *m_rows[i] };

        // The empty slot below the sends, to add another
        if (i == list->size())
        {
            row.plate.setFill(InsertEmpty);
            row.plate.setInsets(0.f, 0.f);
            row.plate.setText("", 0);
            row.knob.setDraw(nullptr);
            break;
        }

        // The send's button: blue, gray while bypassed; its knob at the right, outside it
        const Send &send { (*list)[i] };
        row.plate.setFill(send.bypass ? InsertBypassed : InsertOn);

        // While its knob is dragged, the level (like Logic's). Hovered: room for its menu's arrow
        const bool arrow { m_hovered == int(i) && !m_dragging };
        const float room { buttonWidth - (arrow ? ArrowWidth + 3.f : 6.f) };
        std::string text { m_dragging == send.id ? FormatDb(send.levelDb) + " dB" : "Bus " + std::to_string(send.bus + 1) };

        if (TextWidth(text, font) > room)
            text = m_dragging == send.id ? FormatDb(send.levelDb) : "B" + std::to_string(send.bus + 1);

        const SkColor color { send.bypass ? TextSecondary : Text };
        row.plate.setText(text, color);
        row.plate.setInsets(0.f, arrow ? ArrowWidth : 0.f);

        if (arrow)
            row.plate.right().setDraw([color](SkCanvas &c, const SkSize &s) {
                DrawChevron(c, s.width() * 0.5f, s.height() * 0.5f, color);
            });

        // The level knob, like Logic's: a wide dark band with the level on it in green (what
        // automation plays, else the level), around a light disc
        const AutoTarget target { AutoTarget::Kind::Send, send.id };
        const float pos { m_session.autoPlays(*track, target) ? m_session.autoValueNow(*track, target) : DbToFader(send.levelDb) };
        m_shownLevels.push_back(pos);
        row.knob.setDraw([pos, bypass = send.bypass](SkCanvas &c, const SkSize &s) {
            const SkPoint centre { s.width() * 0.5f, s.height() * 0.5f - 0.5f };
            const float r { 7.5f }, band { 2.6f };
            SkPaint paint;
            paint.setAntiAlias(true);
            paint.setColor(0xFF2B2B2B);
            c.drawCircle(centre, r, paint);

            // From the bottom left, the fader's law (0 dB at three quarters)
            if (pos > 0.f)
            {
                const float mid { r - band * 0.5f };
                paint.setStyle(SkPaint::kStroke_Style);
                paint.setStrokeWidth(band);
                paint.setColor(bypass ? 0xFF7A7A7A : MeterGreen);
                c.drawArc(SkRect::MakeXYWH(centre.x() - mid, centre.y() - mid, mid * 2.f, mid * 2.f), 135.f, 270.f * pos, false, paint);
                paint.setStyle(SkPaint::kFill_Style);
            }

            paint.setColor(0xFF949494);
            c.drawCircle(centre, r - band - 0.3f, paint);
        });
    }
}

void SendSlots::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKContainer::pointerButtonEvent(e);

    if (const Track *ft { m_session.project.track(m_id) }; ft && ft->folder())
        return; // A folder stack's main track: a VCA, no audio of its own

    const auto *list { sends() };

    if (e.button != BTN_LEFT && e.button != BTN_RIGHT)
        return;

    if (!e.pressed)
    {
        if (m_dragging)
        {
            m_session.touchControl(m_id, { AutoTarget::Kind::Send, m_dragging }, false);
            m_dragging = 0;
            grabPointer(false);
            updateRows();
        }
        return;
    }

    if (!list || m_id == 0)
        return;

    const SkPoint p { pointerPos() };
    const int row { rowAt(p.y()) };

    if (row < 0 || row > int(list->size()))
        return;

    SelectFromStrip(this, m_session, m_id);
    const bool empty { row == int(list->size()) };
    const uint64_t sendId { empty ? 0 : (*list)[size_t(row)].id };

    if (!empty && e.button == BTN_LEFT)
    {
        const Send &send { (*list)[size_t(row)] };

        // The knob: shows the aux it feeds in the Inspector, at the right of the track (like
        // Logic's), and is dragged, or back to 0 dB with a double click or an Option click
        if (onKnob(p.x()))
        {
            if (!m_session.shownSend(m_id, sendId))
                m_session.toggleShownSend(m_id, sendId);

            if (m_doubleClick.press() || AKCanvas::Alt())
            {
                m_session.project.setSendLevel(m_id, sendId, 0.f);
                return;
            }

            m_dragging = sendId;
            m_dragStartY = AKApp::Get()->pointer().pos().y();
            m_dragStartPos = DbToFader(send.levelDb);

            // Automation writes meanwhile (from what it plays: the level takes it)
            if (const Track *t { m_session.project.track(m_id) })
            {
                const AutoTarget target { AutoTarget::Kind::Send, sendId };
                const bool plays { m_session.autoPlays(*t, target) };
                const float now { m_session.autoValueNow(*t, target) };
                m_session.touchControl(m_id, target, true);

                if (plays)
                    m_dragStartPos = now;
            }

            grabPointer(true);
            updateRows();
            return;
        }

        // The button bypasses it (or turns it back on); its arrow opens the menu
        if (!onArrow(p.x()))
        {
            m_session.project.setSendBypass(m_id, sendId, !send.bypass);
            return;
        }
    }

    // The menu (a click on a send's arrow, a right click on a send, a click on the empty slot), below the row
    if (empty && p.x() >= float(worldRect().width()) - KnobWidth - 1.f && !list->empty())
        return; // Beside the empty slot: nothing there

    m_session.sendTarget = { m_id, sendId };
    SkIRect rect { worldRect() };
    rect.fTop += int(float(row) * (RowHeight + Gap));
    rect.fBottom = rect.fTop + int(RowHeight);
    m_session.menuBelow = rect;
    m_session.ask("send-menu", &e);
}

void SendSlots::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKContainer::pointerMoveEvent(e);

    if (!m_dragging)
    {
        // Over a send's button (not its knob): its arrow shows
        const auto *list { sends() };
        const SkPoint p { pointerPos() };
        const int row { rowAt(p.y()) };
        const bool onButton { list && m_id != 0 && p.y() >= 0.f && row < int(list->size()) && !onKnob(p.x())
                              && p.y() - float(row) * (RowHeight + Gap) < RowHeight };
        setHovered(onButton ? row : -1);
        return;
    }

    const float dy { m_dragStartY - AKApp::Get()->pointer().pos().y() };
    const float pos { std::clamp(m_dragStartPos + dy / (AKCanvas::Shift() ? 600.f : 150.f), 0.f, 1.f) };
    m_session.project.setSendLevel(m_id, m_dragging, FaderToDb(pos));
}

void SendSlots::pointerLeaveEvent(const CZPointerLeaveEvent &e)
{
    AKContainer::pointerLeaveEvent(e);
    setHovered(-1);
}

/* ------------------------------------------- IOSlot -------------------------------------------- */

IOSlot::IOSlot(Session &session, uint64_t trackId, bool input, AKNode *parent) noexcept :
    SlotPlate(Height, parent), m_session(session), m_id(trackId), m_input(input)
{
    setInputRegion(nullptr);
    layout().setFlexShrink(0.f);
    layout().setMargin(YGEdgeBottom, input ? 4.f : 8.f);

    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        if (m_id == 0)
            return m_input ? HelpText {} : HelpText { "Output", "Stereo Out plays through the audio interface's outputs 1-2." };

        const Track *t { m_session.project.track(m_id) };

        if (m_input && t && t->instrumentTrack())
            return { t->instrument.instance ? t->instrument.name + (t->instrument.patch.empty() ? "" : ": " + t->instrument.patch) : "Instrument",
                     "The software instrument that plays the track's MIDI regions. Click to open its controls; click its arrow (or right-click) to choose another sound or a CLAP instrument." };

        if (m_input && t && pointerPos().x() < FormatWidth)
            return { "Format", std::string("The channel is ") + (t->stereo ? "stereo" : "mono") +
                ". Click to make it " + (t->stereo ? "mono (both sides of what it plays are summed)." : "stereo.") };

        if (m_input)
            return { "Input", t && t->aux() ? "The bus this aux plays. Click to choose another one, or an input of the audio interface."
                                            : "What the track would record: an input of the audio interface or a bus. Click to choose. (Recording isn't there yet.)" };

        return { "Output", "Where the channel's audio goes: Stereo Out, an output of the audio interface, or a bus. "
                           "Choosing a bus no aux plays yet adds one, playing it." };
    });

    sync();
}

void IOSlot::layoutEvent(const CZLayoutEvent &e)
{
    SlotPlate::layoutEvent(e);

    // The text is shortened to fit
    if (worldRect().width() != m_width)
        sync();
}

void IOSlot::sync() noexcept
{
    m_width = worldRect().width();
    const auto empty = [this]{
        setFill(SK_ColorTRANSPARENT);
        setText("", 0);
        setInsets(0.f, 0.f);
    };

    if (const Track *ft { m_session.project.track(m_id) }; ft && ft->folder())
        return empty(); // A folder stack's main track: a VCA, no audio of its own

    Project &project { m_session.project };
    std::string text;
    bool none { false };

    if (m_id == 0)
    {
        // Stereo Out: no input, its output is the interface's first pair
        if (m_input)
            return empty();

        text = "Output 1-2";
    }
    else if (const Track *t { project.track(m_id) }; t && m_input && t->instrumentTrack())
    {
        // A software instrument track: its instrument, as a plug-in slot, with the arrow of its menu
        const InstrumentSlot &slot { t->instrument };
        const bool missing { !slot.instance && slot.type == Instrument::Type::Clap && !slot.clapId.empty() };
        setFill(slot.instance || missing ? (missing ? InsertMissing : InsertOn) : InsertEmpty);
        setText(slot.instance || missing ? (slot.patch.empty() ? slot.name : slot.patch) : "", Text);
        setInsets(0.f, 13.f);
        right().setDraw([](SkCanvas &c, const SkSize &s) { DrawChevron(c, s.width() * 0.5f, s.height() * 0.5f, TextSecondary); });
        return;
    }
    else if (const Track *t { project.track(m_id) })
    {
        const Route route { m_input ? t->input : t->output };
        text = Project::RouteName(route, m_input, t->stereo);
        none = route.kind == Route::None;
    }
    else
        return empty();

    setFill(IOSlotFill);
    float textLeft { 0.f };

    if (m_input && m_id != 0)
    {
        // The format button: ○ mono, ⚭ stereo
        const bool stereo { project.track(m_id)->stereo };
        textLeft = FormatWidth + 2.f;
        setInsets(textLeft, 0.f);
        left().setDraw([stereo](SkCanvas &c, const SkSize &s) {
            SkPaint pen;
            pen.setAntiAlias(true);
            pen.setStyle(SkPaint::kStroke_Style);
            pen.setStrokeWidth(1.2f);
            pen.setColor(TextSecondary);
            const float cx { FormatWidth * 0.5f + 1.f }, cy { s.height() * 0.5f }, r { 3.6f };

            if (stereo)
            {
                c.drawCircle(cx - 2.4f, cy, r, pen);
                c.drawCircle(cx + 2.4f, cy, r, pen);
            }
            else
                c.drawCircle(cx, cy, r, pen);

            FillRect(c, SkRect::MakeXYWH(FormatWidth + 1.f, 2.f, 1.f, s.height() - 4.f), IOSlotDivider);
        });
    }
    else
        setInsets(0.f, 0.f);

    // Narrow strips: "In 1-2", "Out 3-4"
    const SkFont font { Font(9.5f, Weight::Medium) };

    if (TextWidth(text, font) > float(m_width) - textLeft - 6.f)
        for (const auto &[from, to] : { std::pair { "Input ", "In " }, std::pair { "Output ", "Out " } })
            if (text.starts_with(from))
                text = to + text.substr(strlen(from));

    setText(text, none || m_id == 0 ? TextSecondary : Text);
}

void IOSlot::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    SlotPlate::pointerButtonEvent(e);

    if (const Track *ft { m_session.project.track(m_id) }; ft && ft->folder())
        return; // A folder stack's main track: a VCA, no audio of its own


    if (!e.pressed || m_id == 0 || (e.button != BTN_LEFT && e.button != BTN_RIGHT))
        return;

    Project &project { m_session.project };
    const Track *t { project.track(m_id) };

    if (!t)
        return;

    SelectFromStrip(this, m_session, m_id);

    if (m_input && t->instrumentTrack())
    {
        // The name opens the instrument's window; the arrow (or a right click, or an empty slot) its menu
        m_session.instrumentTarget = { m_id };

        if (e.button == BTN_LEFT && t->instrument.instance && pointerPos().x() < size().width() - 14.f)
            m_session.ask("instrument-open", &e);
        else
        {
            m_session.menuBelow = worldRect();
            m_session.ask("instrument-menu", &e);
        }

        return;
    }

    if (m_input && e.button == BTN_LEFT && pointerPos().x() < FormatWidth)
    {
        project.setTrackStereo(m_id, !t->stereo);
        return;
    }

    m_session.ioTarget = { m_id, m_input };
    m_session.menuBelow = worldRect();
    m_session.ask("io-menu", &e);
}

/* ----------------------------------------- ChannelStrip ---------------------------------------- */

/* ----------------------------------------- InsertSlots ----------------------------------------- */

InsertSlots::InsertSlots(Session &session, uint64_t trackId, AKNode *parent, bool placeholderText, float width) noexcept :
    AKContainer(YGFlexDirectionColumn, false, parent), m_session(session), m_id(trackId), m_placeholderText(placeholderText)
{
    layout().setGap(YGGutterRow, Gap);
    layout().setWidth(width);
    layout().setFlexShrink(0.f);
    layout().setMargin(YGEdgeBottom, 8.f);

    // Over the slots (put back on top as slots are added, see updateRows())
    m_overlay.layout().setPositionType(YGPositionTypeAbsolute);
    m_overlay.layout().setPosition(YGEdgeLeft, 0.f);
    m_overlay.layout().setPosition(YGEdgeTop, 0.f);
    m_overlay.layout().setWidthPercent(100.f);
    m_overlay.layout().setHeightPercent(100.f);

    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        const auto *slots { m_session.project.plugins(m_id) };
        const int row { int(pointerPos().y() / (RowHeight + Gap)) };

        if (m_hoverPart == Part::Insert)
            return { "Insert Audio FX", "Click the line to add a CLAP effect right there, between the others." };

        if (!slots || row >= int(slots->size()))
            return { "Audio FX", "Click the empty slot to add a CLAP effect. Effects process the audio in order, before the fader. "
                                 "Drag an effect up or down to change the order." };

        const PluginSlot &slot { (*slots)[size_t(row)] };

        if (!slot.instance)
            return { slot.name, "This plug-in couldn't be loaded. Its settings are kept in the project, for when it's installed again." };

        return { slot.name, std::string(slot.bypass ? "Bypassed. " : "") +
                            "Click to open its controls. The power button at its left bypasses it; the arrow at its right (or a right click) shows its menu, "
                            "to replace or remove it. Drag it up or down to change the order: effects process the audio from top to bottom." };
    });

    sync();
}

int InsertSlots::Rows(Project &project) noexcept
{
    size_t most { project.state().masterPlugins.size() };

    for (const auto *list : { &project.tracks(), &project.auxes() })
        for (const Track &t : *list)
            most = std::max(most, t.plugins.size());

    return std::max(2, int(most) + 1);
}

void InsertSlots::sync() noexcept
{
    layout().setHeight(float(Rows(m_session.project)) * (RowHeight + Gap) - Gap);
    updateRows();
}

void InsertSlots::updateRows() noexcept
{
    const Track *ft { m_session.project.track(m_id) };
    const auto *slots { m_session.project.plugins(m_id) };

    // A folder stack's main track: a VCA, no audio of its own
    const size_t count { (ft && ft->folder()) || !slots ? 0 : slots->size() + 1 };

    while (m_rows.size() > count)
        m_rows.pop_back();

    if (m_rows.size() < count)
    {
        while (m_rows.size() < count)
            m_rows.push_back(std::make_unique<SlotPlate>(RowHeight, this));

        m_overlay.insertAfter(m_rows.back().get());
    }

    for (size_t i = 0; i < count; i++)
    {
        SlotPlate &plate { *m_rows[i] };

        // The empty slot after the last plug-in
        if (i == slots->size())
        {
            plate.setFill(InsertEmpty);
            plate.setText(m_placeholderText && slots->empty() ? "Audio FX" : "", PlaceholderText);
            plate.setInsets(0.f, 0.f);
            plate.setCenterShown(false);
            plate.setOpacity(1.f);
            break;
        }

        const PluginSlot &slot { (*slots)[i] };
        const bool on { slot.instance && !slot.bypass };
        plate.setFill(!slot.instance ? InsertMissing : slot.bypass ? InsertBypassed : InsertOn);
        plate.setText(slot.name, on ? Text : TextSecondary);

        // The one dragged stays where it was, faded, until it's dropped
        plate.setOpacity(m_dragging && slot.id == m_pressed ? 0.45f : 1.f);

        if (int(i) != m_hoverRow || m_hoverPart == Part::Insert || m_dragging)
        {
            plate.setInsets(0.f, 0.f);
            plate.setCenterShown(false);
            continue;
        }

        // Hovered: the power button and the arrow, each lit under the pointer, faders between them
        // in place of the name (a click there opens it)
        plate.setInsets(ButtonWidth + 1.f, ButtonWidth + 1.f);
        plate.setCenterShown(true);
        const bool litPower { m_hoverPart == Part::Bypass }, litArrow { m_hoverPart == Part::Replace },
                   litBody { m_hoverPart == Part::Body };

        plate.center().setDraw([litBody, on](SkCanvas &c, const SkSize &s) {
            if (litBody)
                FillRect(c, SkRect::MakeLTRB(0.f, 1.f, s.width(), s.height() - 1.f), 0x26FFFFFF);

            // Three faders, their caps at different heights (a mixer's: "settings")
            const SkColor color { on ? Text : TextSecondary };
            const float cx { s.width() * 0.5f }, cy { s.height() * 0.5f };
            const float caps[3] { 2.f, -2.5f, 0.5f };
            SkPaint paint;
            paint.setAntiAlias(true);

            for (int k = 0; k < 3; k++)
            {
                const float x { cx + float(k - 1) * 5.f };
                paint.setColor(SkColorSetA(color, 0x99));
                c.drawRect(SkRect::MakeLTRB(x - 0.5f, cy - 5.f, x + 0.5f, cy + 5.f), paint);
                paint.setColor(color);
                c.drawRoundRect(SkRect::MakeLTRB(x - 2.f, cy + caps[k] - 1.25f, x + 2.f, cy + caps[k] + 1.25f), 0.8f, 0.8f, paint);
            }
        });

        plate.left().setDraw([litPower, on](SkCanvas &c, const SkSize &s) {
            if (litPower)
                FillRect(c, SkRect::MakeLTRB(0.f, 1.f, ButtonWidth, s.height() - 1.f), 0x26FFFFFF);

            FillRect(c, SkRect::MakeXYWH(ButtonWidth, 3.f, 1.f, s.height() - 6.f), 0x40000000);

            // Power: an open ring and a bar, white while it's processing
            SkPaint stroke;
            stroke.setAntiAlias(true);
            stroke.setStyle(SkPaint::kStroke_Style);
            stroke.setStrokeWidth(1.3f);
            stroke.setStrokeCap(SkPaint::kRound_Cap);
            stroke.setColor(on ? Text : TextSecondary);
            const SkPoint power { ButtonWidth * 0.5f, s.height() * 0.5f };
            c.drawArc(SkRect::MakeLTRB(power.x() - 4.f, power.y() - 3.5f, power.x() + 4.f, power.y() + 4.5f), -55.f, 290.f, false, stroke);
            c.drawLine(power.x(), power.y() - 5.f, power.x(), power.y(), stroke);
        });

        plate.right().setDraw([litArrow](SkCanvas &c, const SkSize &s) {
            if (litArrow)
                FillRect(c, SkRect::MakeLTRB(1.f, 1.f, s.width(), s.height() - 1.f), 0x26FFFFFF);

            FillRect(c, SkRect::MakeXYWH(0.f, 3.f, 1.f, s.height() - 6.f), 0x40000000);
            DrawChevron(c, 1.f + ButtonWidth * 0.5f, s.height() * 0.5f, Text, 3.f, 1.5f, 1.3f);
        });
    }

    // The line (Logic's): where the plug-in dragged goes (blue, with a dot), or a faint one on the
    // edge hovered, where a click adds one
    const bool drop { m_dragging };
    const int line { count == 0 ? -1 : drop ? m_line : m_hoverPart == Part::Insert ? m_hoverRow : -1 };
    m_overlay.setVisible(line >= 0);

    if (line >= 0)
        m_overlay.setDraw([line, drop](SkCanvas &c, const SkSize &s) {
            // In the gap between the slots; atop the first one, inside the box (a dot whole)
            const float y { line == 0 ? (drop ? 2.5f : 1.f) : float(line) * (RowHeight + Gap) - Gap * 0.5f };
            SkPaint paint;
            paint.setAntiAlias(true);
            paint.setColor(drop ? InsertDropLine : InsertPointLine);
            c.drawRoundRect(SkRect::MakeLTRB(drop ? 1.f : 3.f, y - 1.f, s.width() - (drop ? 1.f : 3.f), y + 1.f), 1.f, 1.f, paint);

            if (drop)
                c.drawCircle(3.f, y, 2.5f, paint);
        });
}

size_t InsertSlots::dropIndexAt(float y) const noexcept
{
    const auto *slots { m_session.project.plugins(m_id) };

    if (!slots)
        return 0;

    // The nearest edge between slots
    const float edge { std::round((y + Gap * 0.5f) / (RowHeight + Gap)) };
    return size_t(std::clamp(edge, 0.f, float(slots->size())));
}

InsertSlots::Part InsertSlots::partAt(SkPoint p, int *row) const noexcept
{
    const auto *slots { m_session.project.plugins(m_id) };

    if (!slots || p.x() < 0.f || p.x() >= size().width() || p.y() < 0.f)
    {
        *row = -1;
        return Part::None;
    }

    // Near an edge between slots (or atop the first plug-in): a plug-in can be added there
    if (!slots->empty())
    {
        const size_t edge { dropIndexAt(p.y()) };
        const float y { edge == 0 ? 0.f : float(edge) * (RowHeight + Gap) - Gap * 0.5f };

        if (std::abs(p.y() - y) <= InsertReach)
        {
            *row = int(edge);
            return Part::Insert;
        }
    }

    *row = int(p.y() / (RowHeight + Gap));

    if (*row >= int(slots->size()) || p.y() - float(*row) * (RowHeight + Gap) > RowHeight)
        return Part::None;

    if (p.x() < ButtonWidth)
        return Part::Bypass;

    if (p.x() >= size().width() - ButtonWidth)
        return Part::Replace;

    return Part::Body;
}

void InsertSlots::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKContainer::pointerMoveEvent(e);
    const SkPoint p { pointerPos() };

    // A plug-in pressed: dragged once it moves a little
    if (m_pressed)
    {
        if (!m_dragging && SkPoint::Distance(p, m_pressPos) < DragDistance)
            return;

        if (!m_dragging)
        {
            m_dragging = true;
            setCursor(CZCursorShape::Grabbing);
        }

        // No line where it already is (before itself or the one after it)
        const auto *slots { m_session.project.plugins(m_id) };
        int line { int(dropIndexAt(p.y())) };

        if (slots)
            for (size_t i = 0; i < slots->size(); i++)
                if ((*slots)[i].id == m_pressed && (line == int(i) || line == int(i) + 1))
                    line = -1;

        if (line != m_line)
        {
            m_line = line;
            updateRows();
        }

        return;
    }

    int row;
    const Part part { partAt(p, &row) };

    if (part == Part::None)
        row = -1;

    if (row != m_hoverRow || part != m_hoverPart)
    {
        m_hoverRow = row;
        m_hoverPart = part;
        updateRows();
    }
}

void InsertSlots::pointerLeaveEvent(const CZPointerLeaveEvent &e)
{
    AKContainer::pointerLeaveEvent(e);

    if (m_hoverRow >= 0)
    {
        m_hoverRow = -1;
        m_hoverPart = Part::None;
        updateRows();
    }
}

void InsertSlots::endDrag() noexcept
{
    if (m_pressed)
        grabPointer(false);

    const bool wasDragging { m_dragging };
    m_pressed = 0;
    m_dragging = false;
    m_line = -1;

    if (wasDragging)
        setCursor(CZCursorShape::Default);

    updateRows();
}

void InsertSlots::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKContainer::pointerButtonEvent(e);

    // A plug-in pressed: released where it was, it opens; dragged, it moves where the line is
    if (!e.pressed)
    {
        if (e.button != BTN_LEFT || !m_pressed)
            return;

        const uint64_t slotId { m_pressed };
        const bool dragged { m_dragging };
        const int line { m_line };
        endDrag();

        if (!dragged)
        {
            m_session.pluginTarget = { m_id, slotId };
            m_session.ask("plugin-open", &e);
        }
        else if (line >= 0)
            m_session.project.movePlugin(m_id, slotId, size_t(line)); // Remakes the rows

        return;
    }

    if (m_pressed)
        return; // Another button while one is dragged

    if (const Track *ft { m_session.project.track(m_id) }; ft && ft->folder())
        return; // A folder stack's main track: a VCA, no audio of its own

    const auto *slots { m_session.project.plugins(m_id) };

    if (!slots || (e.button != BTN_LEFT && e.button != BTN_RIGHT))
        return;

    if (m_id != 0)
        SelectFromStrip(this, m_session, m_id);

    int at;
    const Part part { partAt(pointerPos(), &at) };

    // The green line between two slots: one added there
    if (part == Part::Insert && e.button == BTN_LEFT)
    {
        m_session.pluginTarget = { m_id, 0, size_t(at) };
        m_session.ask("plugin-add", &e);
        return;
    }

    const int row { int(pointerPos().y() / (RowHeight + Gap)) };

    if (row < 0 || row > int(slots->size()))
        return;

    const bool empty { row == int(slots->size()) };
    m_session.pluginTarget = { m_id, empty ? 0 : (*slots)[size_t(row)].id };

    // Menus of a row's left click open under it, like a popup button's
    const auto below { [this](int row){
        const SkIRect all { worldRect() };
        const int top { all.top() + int(std::round(float(row) * (RowHeight + Gap))) };
        m_session.menuBelow = SkIRect::MakeLTRB(all.left(), top, all.right(), top + int(RowHeight));
    } };

    if (empty)
    {
        if (e.button == BTN_LEFT)
            below(row);

        m_session.ask("plugin-add", &e);
        return;
    }

    if (e.button == BTN_RIGHT)
    {
        m_session.ask("plugin-menu", &e);
        return;
    }

    switch (part)
    {
    case Part::Bypass:
        m_session.ask("plugin-bypass", &e);
        break;
    case Part::Replace:
        below(at);
        m_session.ask("plugin-menu", &e);
        break;
    default:
        // Opened when it's released without moving, else dragged (see pointerMoveEvent())
        m_pressed = m_session.pluginTarget.slotId;
        m_pressPos = pointerPos();
        grabPointer(true);
        return;
    }

    updateRows();
}

/* ----------------------------------------- ChannelStrip ---------------------------------------- */

/* ---------------------------------------- AutoModeSlot ----------------------------------------- */

AutoModeSlot::AutoModeSlot(Session &session, uint64_t trackId, AKNode *parent) noexcept :
    SlotPlate(Height, parent), m_session(session), m_id(trackId)
{
    sync();
    layout().setFlexShrink(0.f);
    layout().setMargin(YGEdgeBottom, 4.f);

    // Stereo Out has none: just the room, so the strips line up
    if (m_id != 0)
    {
        setInputRegion(nullptr);
        QuickHelp::Set(this, "Automation Mode", "How the channel's automation plays and records. Off: it's ignored. Read: it moves the controls. "
                                                "Touch: moving a control while playing records it, and letting go goes back to what was there. "
                                                "Latch: like Touch, but the last value stays until you stop. Write: records over everything as it plays.");
    }
}

void AutoModeSlot::sync() noexcept
{
    const Track *t { m_id ? m_session.project.track(m_id) : nullptr };

    // A folder stack's main track: a VCA, no audio of its own
    if (!t || t->folder())
    {
        setFill(SK_ColorTRANSPARENT);
        setText("", 0);
        return;
    }

    // Like the header's popup: the mode's color (Read: green text without automation, a green box with it)
    const bool any { std::any_of(t->automation.begin(), t->automation.end(), [](const AutoLane &l){ return !l.points.empty(); }) };
    SkColor fill { IOSlotFill }, text { Text };

    switch (t->autoMode)
    {
    case AutoMode::Off: text = TextSecondary; break;
    case AutoMode::Read:
        if (any)
            fill = AutoReadOn;
        else
            text = AutoReadText;
        break;
    case AutoMode::Touch: fill = AutoTouch; break;
    case AutoMode::Latch: fill = AutoLatch; break;
    case AutoMode::Write: fill = AutoWrite; break;
    }

    setFill(fill);
    setText(AutoModeName(t->autoMode), text);
}

void AutoModeSlot::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    SlotPlate::pointerButtonEvent(e);

    if (const Track *ft { m_session.project.track(m_id) }; ft && ft->folder())
        return; // A folder stack's main track: a VCA, no audio of its own


    if (!e.pressed || m_id == 0 || (e.button != BTN_LEFT && e.button != BTN_RIGHT))
        return;

    const Track *t { m_session.project.track(m_id) };

    if (!t)
        return;

    SelectFromStrip(this, m_session, m_id);
    std::vector<MenuItem> items;
    Session *s { &m_session };
    const uint64_t id { m_id };

    for (const AutoMode mode : { AutoMode::Off, AutoMode::Read, AutoMode::Touch, AutoMode::Latch, AutoMode::Write })
        items.push_back({ AutoModeName(mode), [s, id, mode]{ s->project.setAutoMode(id, mode); }, true, t->autoMode == mode });

    m_session.menuBelow = worldRect();

    if (m_session.showMenu)
        m_session.showMenu(items, &e);
}

/* ------------------------------------------ GroupSlot ------------------------------------------ */

GroupSlot::GroupSlot(Session &session, uint64_t trackId, AKNode *parent) noexcept :
    SlotPlate(Height, parent), m_session(session), m_id(trackId)
{
    sync();
    layout().setFlexShrink(0.f);
    layout().setMargin(YGEdgeBottom, 4.f);

    if (m_id != 0)
        setInputRegion(nullptr);

    if (m_id != 0)
        QuickHelp::Set(this, "Group", "The Mixer groups the channel is in: changing it changes the others (what's linked is in the group's settings, "
                                      "in the Inspector). Click to choose; Shift-click to put it in several. Hold G to change it alone.");
}

void GroupSlot::sync() noexcept
{
    const Track *t { m_id ? m_session.project.track(m_id) : nullptr };

    if (!t)
    {
        setFill(SK_ColorTRANSPARENT);
        setText("", 0);
        return;
    }

    setFill(IOSlotFill);
    std::string text;

    if (t->groups.size() == 1)
    {
        const Group *g { m_session.project.group(t->groups.front()) };
        text = g && !g->name.empty() ? g->name : "Group " + std::to_string(t->groups.front());
    }
    else
        for (const int id : t->groups)
            text += (text.empty() ? "" : ", ") + std::to_string(id);

    setText(text, m_session.project.groupsActive() ? Text : TextSecondary);
}

void GroupSlot::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    SlotPlate::pointerButtonEvent(e);

    if (!e.pressed || m_id == 0 || (e.button != BTN_LEFT && e.button != BTN_RIGHT))
        return;

    const Track *t { m_session.project.track(m_id) };

    if (!t)
        return;

    SelectFromStrip(this, m_session, m_id);
    std::vector<MenuItem> items;
    Session *s { &m_session };
    const uint64_t id { m_id };
    const bool shift { AKCanvas::Shift() };

    items.push_back({ "No Group", [s, id]{ s->project.setTrackGroup(id, 0, false); }, true, t->groups.empty() });
    items.push_back({});

    int next { 1 };

    for (const Group &g : m_session.project.groups())
    {
        const bool in { std::ranges::find(t->groups, g.id) != t->groups.end() };
        // Shift: in several groups (toggles it); otherwise only in this one
        items.push_back({ "Group " + std::to_string(g.id) + ": " + (g.name.empty() ? "(unnamed)" : g.name), [s, id, gid = g.id, in, shift]{
            if (shift)
                s->project.setTrackGroup(id, gid, !in);
            else
            {
                s->project.setTrackGroup(id, 0, false);
                s->project.setTrackGroup(id, gid, true);
            }
            s->showGroup(gid);
        }, true, in });

        if (g.id == next)
            next++;
    }

    if (next <= 64)
        items.push_back({ "Group " + std::to_string(next) + ": (new)", [s, id, shift]{
            const int gid { s->project.addGroup() };

            if (!gid)
                return;

            if (!shift)
                s->project.setTrackGroup(id, 0, false);

            s->project.setTrackGroup(id, gid, true);
            s->showGroup(gid);
        } });

    items.push_back({});
    items.push_back({ "Open Group Settings…", [s, gid = t->groups.empty() ? 0 : t->groups.front()]{ s->showGroup(gid); }, !t->groups.empty() });
    items.push_back({ "Groups Active", [s]{ s->project.setGroupsActive(!s->project.groupsActive()); }, true, m_session.project.groupsActive() });

    m_session.menuBelow = worldRect();

    if (m_session.showMenu)
        m_session.showMenu(items, &e);
}

/* ---------------------------------------- ChannelStrip ----------------------------------------- */

ChannelStrip::ChannelStrip(Session &session, uint64_t trackId, AKNode *parent, bool inInspector) noexcept :
    AKSolidColor(Strip, parent),
    m_session(session),
    m_id(trackId),
    m_inInspector(inInspector)
{
    const bool master { trackId == 0 };
    layout().setFlexShrink(0.f);

    for (AKNode *slot : std::initializer_list<AKNode*> { &m_inputSlot, &m_inserts, &m_sends, &m_outputSlot, &m_groupSlot, &m_autoSlot })
    {
        if (inInspector)
        {
            // As wide as the Inspector lets it be (it's resizable)
            slot->layout().setWidthAuto();
            slot->layout().setAlignSelf(YGAlignStretch);
            slot->layout().setMargin(YGEdgeHorizontal, 5.f);
        }
        else
            slot->layout().setWidth(StripWidth - 10.f);
    }

    if (!inInspector)
        layout().setWidth(StripWidth);
    layout().setAlignItems(YGAlignCenter);
    layout().setPadding(YGEdgeTop, 6.f);
    layout().setJustifyContent(YGJustifyFlexEnd); // Taller strips: the room goes above the controls

    m_icon.layout().setWidth(34.f);
    m_icon.layout().setHeight(24.f);
    m_panBox.layout().setHeight(38.f);
    m_panBox.layout().setMargin(YGEdgeTop, 8.f);
    m_pan.setVisible(!master);
    m_values.layout().setGap(YGGutterColumn, 2.f);
    m_values.layout().setMargin(YGEdgeTop, 8.f);
    m_faderRow.layout().setHeight(FaderHeight);
    m_faderRow.layout().setFlexShrink(0.f);
    m_faderRow.layout().setMargin(YGEdgeTop, 6.f);
    m_faderRow.layout().setGap(YGGutterColumn, 2.f);
    m_fader.layout().setHeightPercent(100.f);
    m_meter.layout().setHeightPercent(100.f);
    m_recButtons.layout().setGap(YGGutterColumn, 5.5f);
    m_recButtons.layout().setMargin(YGEdgeTop, 8.f);
    m_recButtons.layout().setHeight(17.f);
    m_buttons.layout().setGap(YGGutterColumn, 5.5f);
    m_buttons.layout().setMargin(YGEdgeVertical, 6.f);

    for (Button *b : { &m_mute, &m_solo, &m_record, &m_monitor })
    {
        b->layout().setWidth(26.f);
        b->layout().setHeight(17.f);
    }

    m_record.setVisible(false);
    m_monitor.setVisible(false);
    m_monitor.setColors(StripButton, MonitorOn);

    m_mute.setColors(StripButton, MuteOn);
    m_solo.setColors(StripButton, SoloOn);
    m_solo.setVisible(!master);

    m_separator.setPassive();
    m_separator.layout().setPositionType(YGPositionTypeAbsolute);
    m_separator.layout().setPosition(YGEdgeRight, 0.f);
    m_separator.layout().setPosition(YGEdgeTop, 0.f);
    m_separator.layout().setWidth(1.f);
    m_separator.layout().setHeightPercent(100.f);
    m_separator.setVisible(!master);

    Project &project { m_session.project };

    if (master)
    {
        m_fader.onValueChanged.subscribe(this, [&project](float pos){ project.setMasterGain(FaderToDb(pos)); });
        m_fader.onReset.subscribe(this, [&project]{ project.setMasterGain(0.f); });
        m_mute.onClick.subscribe(this, [this, &project]{
            project.masterParams->mute.store(!project.masterParams->mute.load());
            sync();
        });
    }
    else
    {
        m_fader.onValueChanged.subscribe(this, [this, &project](float pos){ project.setTrackGain(m_id, FaderToDb(pos)); });
        m_fader.onReset.subscribe(this, [this, &project]{ project.setTrackGain(m_id, 0.f); });
        m_pan.onValueChanged.subscribe(this, [this, &project](float pan){ project.setTrackPan(m_id, pan); });
        m_fader.onTouch.subscribe(this, [this](bool down){ m_session.touchControl(m_id, { AutoTarget::Kind::Volume }, down); });
        m_pan.onTouch.subscribe(this, [this](bool down){ m_session.touchControl(m_id, { AutoTarget::Kind::Pan }, down); });
        m_mute.onClick.subscribe(this, [this, &project]{
            if (const Track *t { project.track(m_id) })
                project.setTrackMute(m_id, !t->mute);
        });
        m_solo.onClick.subscribe(this, [this, &project]{
            if (const Track *t { project.track(m_id) })
                project.setTrackSolo(m_id, !t->solo);
        });
        m_record.onClick.subscribe(this, [this, &project]{
            const Track *t { project.track(m_id) };

            if (!t)
                return;

            // Option-click: only this track (as in Logic)
            if (AKCanvas::Alt())
                for (const uint64_t other : project.recordEnabledTracks())
                    if (other != m_id)
                        project.setTrackRecordEnabled(other, false);

            project.setTrackRecordEnabled(m_id, AKCanvas::Alt() ? true : !t->recordEnabled);
        });
        m_monitor.onClick.subscribe(this, [this, &project]{
            if (const Track *t { project.track(m_id) })
                project.setTrackInputMonitoring(m_id, !t->inputMonitoring);
        });
    }

    const Track *track { m_session.project.track(trackId) };
    const bool aux { track && track->aux() };
    QuickHelp::Set(this, master ? "Stereo Out" : aux ? "Aux" : "Channel Strip",
        master ? "The output: what's sent to it goes through its inserts and fader to the audio interface's outputs 1-2."
        : aux ? "A channel playing a bus: what the channels send to that bus (effect returns, submixes). Click to select it."
              : "The track's mixing controls. Click to select the track.");
    QuickHelp::Set(&m_pan, "Pan", "Where the track sits between the left and right speakers. Drag up or down; double-click to center it.");
    QuickHelp::Set(&m_gainBox, "Volume", "The fader's level, in decibels.");
    QuickHelp::Set(&m_peakBox, "Peak", "The highest level reached since it was cleared. Red: it went over 0 dB and may distort. Click to clear it.");
    QuickHelp::Set(&m_fader, "Volume Fader", "Drag to change the volume (Shift for fine changes); double-click or Option-click to go back to 0 dB.");
    QuickHelp::Set(&m_meter, "Level Meter", "The level of the left and right channels. Green is safe, yellow is loud.");
    QuickHelp::Set(&m_mute, "Mute", master ? "Silences the output." : "Silences the track. (M)");
    QuickHelp::Set(&m_solo, "Solo", "Plays only the soloed tracks. (S)");

    // The keys act on the selected track (Stereo Out's mute has none)
    if (!master)
    {
        CZ::MHelpTag::Set(&m_mute, "Mute", "M");
        CZ::MHelpTag::Set(&m_solo, "Solo", "S");
    }
    QuickHelp::Set(&m_record, "Record Enable", "Arms the track: Record records its input on it (on an instrument track, what you play on a MIDI keyboard). Option-click arms only this track.");
    QuickHelp::Set(&m_monitor, "Input Monitoring", "Lets you hear the track's input through this channel strip, whether or not it's armed. On an instrument track: MIDI keyboards play it even when it isn't selected.");
    QuickHelp::Set(&m_label, master ? "Stereo Out" : aux ? "Aux Name" : "Track Name",
        master ? "The output channel." : "The channel's name, on its color. Double-click to rename it.");

    // A click on the peak box clears it
    m_peakBox.onClick.subscribe(this, [this]{
        if (auto p { params() })
            m_session.level(p).maxDb = -120.f;
    });

    sync();
}

std::shared_ptr<ChannelParams> ChannelStrip::params() noexcept
{
    if (m_id == 0)
        return m_session.project.masterParams;

    const Track *t { m_session.project.track(m_id) };
    return t ? t->params : nullptr;
}

float ChannelStrip::ContentHeight(Project &project) noexcept
{
    // Padding, input slot, inserts, sends, output slot, icon, pan, values, fader, M/S, name
    // (each with its margins). Keep in step with the constructor
    const float inserts { float(InsertSlots::Rows(project)) * (InsertSlots::RowHeight + InsertSlots::Gap) - InsertSlots::Gap };
    const float sends { float(SendSlots::Rows(project)) * (SendSlots::RowHeight + SendSlots::Gap) - SendSlots::Gap };
    return 6.f + (IOSlot::Height + 4.f) + (inserts + 8.f) + (sends + 8.f) + (IOSlot::Height + 8.f) + (GroupSlot::Height + 4.f) + (AutoModeSlot::Height + 4.f) + 24.f + (8.f + 38.f) +
           (8.f + 19.f) + (6.f + FaderHeight) + (8.f + 17.f) + (6.f + 17.f + 6.f) + 25.f;
}

void ChannelStrip::sync() noexcept
{
    m_inserts.sync();
    m_sends.sync();
    m_inputSlot.sync();
    m_outputSlot.sync();
    m_groupSlot.sync();
    m_autoSlot.sync();

    Project &project { m_session.project };

    if (m_id == 0)
    {
        m_icon.setColor(ColorsFull[8]);
        m_fader.setValue(DbToFader(project.state().masterGainDb));
        m_gainBox.setText(FormatDb(project.state().masterGainDb), Text);
        m_mute.setOn(project.masterParams->mute.load());
        m_label.set("Stereo Out", MasterLabel);
        return;
    }

    const Track *t { project.track(m_id) };

    if (!t)
        return;

    const bool selected { project.trackSelected(m_id) };
    setColor(CZAdaptiveColor(selected && !m_inInspector ? StripSelected : Strip));
    m_icon.setColor(ColorsFull[t->color % ColorCount]);
    m_icon.setKind(TrackIcon::KindOf(*t, project.stackMain(*t)));
    m_pan.setValue(t->pan);
    m_fader.setValue(DbToFader(t->gainDb));
    m_gainBox.setText(FormatDb(t->gainDb), Text);
    m_mute.setOn(t->mute);
    m_solo.setOn(t->solo);
    m_record.setVisible(t->canRecord());
    m_monitor.setVisible(t->canRecord());
    m_monitor.setOn(t->inputMonitoring);
    m_label.set(t->name, ColorsRegion[t->color % ColorCount]);
    updateLevel();
}

ChannelStrip::Rows ChannelStrip::rows() const noexcept
{
    const auto middle = [](const AKNode &n, float height){ return float(n.worldRect().y()) + height * 0.5f; };
    return {
        .input   = middle(m_inputSlot, IOSlot::Height - 1.f),
        .inserts = middle(m_inserts, InsertSlots::RowHeight - 1.f),
        .sends   = middle(m_sends, SendSlots::RowHeight - 1.f),
        .output  = middle(m_outputSlot, IOSlot::Height - 1.f),
        .group   = middle(m_groupSlot, GroupSlot::Height - 1.f),
        .automation = middle(m_autoSlot, AutoModeSlot::Height - 1.f),
        .pan     = middle(m_panBox, float(m_panBox.worldRect().height())),
        .values  = middle(m_values, float(m_values.worldRect().height())),
        .fader   = SkRect::Make(m_fader.worldRect()) };
}

void ChannelStrip::updateLevel() noexcept
{
    auto p { params() };

    if (!p)
        return;

    const Level &l { m_session.level(p) };
    m_meter.setLevels(l.db[0], l.db[1], l.hold[0], l.hold[1]);

    // What the automation plays moves the controls (like Logic's)
    if (const Track *t { m_id ? m_session.project.track(m_id) : nullptr })
    {
        using K = AutoTarget::Kind;

        if (m_session.autoPlays(*t, { K::Volume }))
        {
            const float v { m_session.autoValueNow(*t, { K::Volume }) };
            m_fader.setValue(v);
            m_gainBox.setText(FormatDb(FaderToDb(v)), Text);
        }
        else if (m_fader.value() != DbToFader(t->gainDb))
        {
            m_fader.setValue(DbToFader(t->gainDb));
            m_gainBox.setText(FormatDb(t->gainDb), Text);
        }

        m_pan.setValue(m_session.autoPlays(*t, { K::Pan }) ? m_session.autoValueNow(*t, { K::Pan }) * 2.f - 1.f : t->pan);
        m_mute.setOn(m_session.autoPlays(*t, { K::Mute }) ? m_session.autoValueNow(*t, { K::Mute }) >= 0.5f : t->mute);
        m_sends.update();
    }

    // The highest peak so far: red once it went over full scale
    if (l.maxDb <= -100.f)
        m_peakBox.setText("", PeakText);
    else
        m_peakBox.setText(FormatDb(l.maxDb), l.maxDb > 0.f ? ClipRed : PeakText);

    // R: blinks while armed, red while recording, a red letter on the track Record would record
    const Track *t { m_id ? m_session.project.track(m_id) : nullptr };

    if (!t || !t->canRecord())
        return;

    bool recordingHere { false };

    for (const auto &take : m_session.takes())
        recordingHere |= take.trackId == m_id;

    const bool focused { !t->recordEnabled && !recordingHere && m_session.focusedRecordTrack() == m_id &&
                         m_session.project.recordEnabledTracks().empty() };
    m_record.setColors(StripButton, RecordRed);
    m_record.setGlyphColors(focused ? RecordRed : Text, Text);
    m_record.setOn(recordingHere || (t->recordEnabled && (CZTime::Ms() / 400) % 2 == 0));
}

void ChannelStrip::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKSolidColor::pointerButtonEvent(e);

    if (!e.pressed)
    {
        if (e.button != BTN_LEFT || !m_pressed)
            return;

        m_pressed = false;

        if (scene() && scene()->pointerGrab() == this)
            scene()->setPointerGrab(nullptr);

        // Last: moving it remakes the strips (this one too)
        if (m_dragging)
        {
            m_dragging = false;
            onReorder(AKApp::Get()->pointer().pos().x(), true);
        }
        else if (std::exchange(m_selectOnRelease, false))
            m_session.project.selectTrack(m_id); // A click on one of several selected (not on a control): only it

        return;
    }

    if (m_id == 0)
        return;

    // On the strip itself (not a control): Shift selects the channels from the selected one to
    // this one, ⌃ puts this one in or out of the selection
    const AKNode *focus { scene() ? scene()->pointerFocus() : nullptr };

    if (e.button == BTN_LEFT && !m_inInspector && (AKCanvas::Shift() || AKCanvas::Ctrl()) &&
        (focus == this || focus == &m_icon || focus == &m_label || focus == &m_panBox || focus == &m_values ||
         focus == &m_faderRow || focus == &m_buttons || focus == &m_recButtons))
    {
        if (AKCanvas::Shift())
            m_session.project.selectTrackRange(m_id);
        else
            m_session.project.toggleTrackSelected(m_id);

        return;
    }

    SelectFromStrip(this, m_session, m_id);

    // The Inspector's strip: a click on its icon chooses another one (Logic's)
    if (m_inInspector && e.button == BTN_LEFT && m_icon.worldRect().contains(int(AKApp::Get()->pointer().pos().x()), int(AKApp::Get()->pointer().pos().y())))
    {
        m_session.menuBelow = m_icon.worldRect();
        m_session.ask("track-icon-menu", &e);
        return;
    }

    // Presses reach the strip after the node pressed (its parents get them too): the slots and the
    // name have menus of their own
    const AKNode *pressed { scene() ? scene()->pointerFocus() : nullptr };

    // Taken by its name, icon or an empty spot: it can be dragged
    if (e.button == BTN_LEFT && onReorder && scene() && (pressed == this || pressed == &m_icon || pressed == &m_label || pressed == &m_panBox ||
                                                         pressed == &m_values || pressed == &m_faderRow || pressed == &m_buttons || pressed == &m_recButtons))
    {
        m_pressed = true;
        m_dragging = false;
        m_pressX = AKApp::Get()->pointer().pos().x();
        m_selectOnRelease = m_session.project.selectedTrackIds().size() > 1;
        scene()->setPointerGrab(this);
    }

    for (const AKNode *n : std::initializer_list<const AKNode*> { &m_inputSlot, &m_inserts, &m_sends, &m_outputSlot, &m_label })
        if (pressed == n)
            return;

    if (e.button == BTN_RIGHT)
        m_session.ask("track-menu", &e);
}

void ChannelStrip::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKSolidColor::pointerMoveEvent(e);

    if (!m_pressed)
        return;

    const float x { AKApp::Get()->pointer().pos().x() };

    if (!m_dragging && std::abs(x - m_pressX) < 4.f)
        return;

    m_dragging = true;
    onReorder(x, false);
}

/* ----------------------------------------- MixerLabels ----------------------------------------- */

MixerLabels::MixerLabels(const ChannelStrip &reference, AKNode *parent) noexcept : AKCanvas(parent), m_ref(reference)
{
    layout().setWidth(Width);
    layout().setFlexShrink(0.f);
    layout().setAlignSelf(YGAlignStretch);
    setPassive();
}

void MixerLabels::draw(SkCanvas &c, const SkSize &s)
{
    const ChannelStrip::Rows rows { m_ref.rows() };
    const float top { float(worldRect().y()) }, right { s.width() - 6.f };
    const SkFont font { Font(11.f) };

    for (const auto &[name, y] : { std::pair { "Input", rows.input }, { "Audio FX", rows.inserts }, { "Sends", rows.sends },
                                   { "Output", rows.output }, { "Group", rows.group }, { "Automation", rows.automation }, { "Pan", rows.pan }, { "dB", rows.values } })
        DrawText(c, name, right, CenterBaseline(font, y - top - 8.f, 16.f), font, LabelText, Align::Right);

    // The faders' scale: gains above and below 0 dB (no signs, like Logic's), a tick at each
    static constexpr float Marks[] { 6.f, 3.f, 0.f, -3.f, -6.f, -10.f, -15.f, -20.f, -30.f, -40.f, MinGainDb };
    const SkFont small { Font(7.5f) };
    const float faderTop { rows.fader.top() - top };

    for (const float db : Marks)
    {
        const float y { std::round(faderTop + Fader::YForValue(DbToFader(db), rows.fader.height())) };
        const std::string text { db <= MinGainDb ? "∞" : std::to_string(int(std::abs(db))) };
        DrawText(c, text, right - 7.f, y + 2.5f, small, ScaleText, Align::Right);
        FillRect(c, SkRect::MakeXYWH(right - 5.f, y, 5.f, 1.f), db == 0.f ? Text : FaderTick);
    }
}

/* ------------------------------------------ MixerView ------------------------------------------ */

MixerView::MixerView(Session &session, AKNode *parent) noexcept :
    AKContainer(YGFlexDirectionColumn, true, parent),
    m_session(session)
{
    layout().setHeight(MixerHeight);
    layout().setFlexShrink(0.f);
    m_line.layout().setHeight(1.f);
    m_line.layout().setFlexShrink(0.f);
    m_bar.layout().setFlexDirection(YGFlexDirectionRow);
    m_bar.layout().setAlignItems(YGAlignCenter);
    m_bar.layout().setHeight(PaneBarHeight);
    m_bar.layout().setFlexShrink(0.f);
    m_bar.layout().setPadding(YGEdgeHorizontal, 12.f);
    m_title.setFontSize(11.5f);
    m_title.setTextColor(CZAdaptiveColor(TextSecondary));
    m_title.setPassive();
    m_barLine.layout().setHeight(1.f);
    m_barLine.layout().setFlexShrink(0.f);

    m_body.layout().setFlexDirection(YGFlexDirectionRow);
    m_body.layout().setFlex(1.f);
    m_body.layout().setMinHeight(0.f);
    m_clip.layout().setFlex(1.f);
    m_clip.layout().setMinWidth(0.f);
    m_list.layout().setPositionType(YGPositionTypeAbsolute);
    m_list.layout().setPosition(YGEdgeTop, 0.f);
    m_list.layout().setHeightPercent(100.f);
    m_masterDivider.layout().setWidth(1.f);
    m_masterDivider.layout().setFlexShrink(0.f);

    // The label column, at the left of the strips
    m_labelsDivider.layout().setWidth(1.f);
    m_labelsDivider.layout().setFlexShrink(0.f);
    m_labels.insertBefore(&m_clip);
    m_labelsDivider.insertBefore(&m_clip);

    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & Project::Structure)
            rebuild();

        // More insert or send rows: taller, if needed to show the strips whole
        if (changes & (Project::Structure | Project::Plugins | Project::Routing))
        {
            if (const float min { minHeight() }; !m_standalone && layout().height().value < min)
                layout().setHeight(min);

            m_labels.redraw(); // Rows moved
        }

        if (changes & (Project::Structure | Project::MixerCh | Project::Selection | Project::Plugins | Project::Routing | Project::Automation))
        {
            for (auto &s : m_strips)
                s->sync();

            m_master.sync();
        }
    });

    m_session.onTick.subscribe(this, [this]{
        if (!visible())
            return;

        for (auto &s : m_strips)
            s->updateLevel();

        m_master.updateLevel();
    });

    rebuild();
}

float MixerView::minHeight() noexcept
{
    return std::max(MixerMinHeight, std::ceil(ChannelStrip::ContentHeight(m_session.project)) + PaneBarHeight + 2.f);
}

void MixerView::setStandalone() noexcept
{
    m_standalone = true;
    m_line.setVisible(false);
    m_bar.setVisible(false);
    m_barLine.setVisible(false);
    layout().setHeightAuto();
    layout().setFlex(1.f);
    layout().setMinHeight(0.f);
}

void MixerView::rebuild() noexcept
{
    // The tracks, then the auxes
    std::vector<uint64_t> ids;

    for (const auto *list : { &m_session.project.tracks(), &m_session.project.auxes() })
        for (const Track &t : *list)
            ids.push_back(t.id);

    bool same { ids.size() == m_strips.size() };

    for (size_t i = 0; same && i < ids.size(); i++)
        same = m_strips[i]->trackId() == ids[i];

    if (same)
        return;

    m_strips.clear();

    for (uint64_t id : ids)
    {
        m_strips.emplace_back(std::make_unique<ChannelStrip>(m_session, id, &m_list));
        m_strips.back()->onReorder = [this, id](float x, bool done){
            if (done)
                endReorder(id, x);
            else
                showReorder(id, x);
        };
    }

    applyScroll();
}

int MixerView::reorderGap(uint64_t trackId, float x, int &from, int &count) const noexcept
{
    // Among the strips of its kind (tracks, or auxes): the gap closest to @p x (a position in the window)
    const Project &p { m_session.project };
    const Track *t { p.track(trackId) };
    const bool aux { t && t->aux() };
    const auto &list { aux ? p.auxes() : p.tracks() };
    const size_t first { aux ? p.tracks().size() : 0 };
    from = -1;
    count = int(list.size());
    int gap { 0 };

    for (int i = 0; i < count && first + size_t(i) < m_strips.size(); i++)
    {
        const SkIRect r { m_strips[first + size_t(i)]->worldRect() };

        if (list[size_t(i)].id == trackId)
            from = i;

        if (x > float(r.x()) + float(r.width()) * 0.5f)
            gap = i + 1;
    }

    return gap;
}

void MixerView::showReorder(uint64_t trackId, float x) noexcept
{
    int from, count;
    const int gap { reorderGap(trackId, x, from, count) };
    const Track *t { m_session.project.track(trackId) };

    if (from < 0 || !t)
        return;

    const bool aux { t->aux() };
    const size_t first { aux ? m_session.project.tracks().size() : 0 };
    const SkIRect body { m_body.worldRect() }, clip { m_clip.worldRect() };
    const SkIRect source { m_strips[first + size_t(from)]->worldRect() };

    // Near the ends of the strips: they scroll
    if (x < float(clip.x()) + 16.f)
        m_scroll -= 12.0;
    else if (x > float(clip.right()) - 16.f)
        m_scroll += 12.0;

    applyScroll();

    if (!m_reorder.visible())
        m_reorderGrab = x - float(source.x());

    // The line: at the left of the strip it goes before (the right of the last one)
    const bool stays { gap == from || gap == from + 1 };
    float lineX { 0.f };

    if (gap < count)
        lineX = float(m_strips[first + size_t(gap)]->worldRect().x() - body.x());
    else
        lineX = float(m_strips[first + size_t(count - 1)]->worldRect().right() - body.x());

    lineX = std::clamp(lineX, float(clip.x() - body.x()), float(clip.right() - body.x()) - 2.f);

    ReorderOverlay::Look look;
    look.vertical = true;
    look.left = SkRect::MakeXYWH(float(source.x() - body.x()), 0.f, float(source.width()), float(body.height()));
    look.left.intersect(SkRect::MakeXYWH(float(clip.x() - body.x()), 0.f, float(clip.width()), float(body.height())));
    look.ghost = SkRect::MakeXYWH(x - float(body.x()) - m_reorderGrab, 6.f, float(source.width()), float(body.height()) - 12.f);
    look.line = stays ? SkRect::MakeEmpty() : SkRect::MakeXYWH(lineX - 1.f, 0.f, 2.f, float(body.height()));
    look.color = ColorsFull[t->color % ColorCount];
    look.name = t->name;
    m_reorder.show(look);
}

void MixerView::endReorder(uint64_t trackId, float x) noexcept
{
    m_reorder.hide();
    int from, count;
    const int gap { reorderGap(trackId, x, from, count) };

    if (from < 0 || gap == from || gap == from + 1 || !m_session.later)
        return;

    // Out of the strip's own event (moving it remakes the strips)
    const int to { gap > from ? gap - 1 : gap };
    m_session.later([this, trackId, to]{ m_session.project.moveTrack(trackId, to); });
}

void MixerView::applyScroll() noexcept
{
    const double content { double(m_strips.size()) * StripWidth };
    m_scroll = std::clamp(m_scroll, 0.0, std::max(0.0, content - double(m_clip.worldRect().width())));
    m_list.layout().setPosition(YGEdgeLeft, float(-std::round(m_scroll)));
}

void MixerView::layoutEvent(const CZLayoutEvent &e)
{
    AKContainer::layoutEvent(e);
    m_labels.redraw();
    applyScroll();
}

void MixerView::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    AKContainer::pointerScrollEvent(e);
    const float speed { e.source == CZPointerScrollEvent::Wheel || e.source == CZPointerScrollEvent::WheelLegacy ? 4.f : 1.f };

    // Either axis: a mouse wheel scrolls the strips sideways
    const float d { e.hasX && e.axes.x() != 0.f ? e.axes.x() : e.hasY ? e.axes.y() : 0.f };
    m_scroll += double(d * speed);
    applyScroll();
}

}
