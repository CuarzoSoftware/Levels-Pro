#include <UI/NewTrackDialog.h>
#include <UI/QuickHelp.h>
#include <Audio/Instrument.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkRRect.h>
#include <linux/input-event-codes.h>
#include <algorithm>

using namespace CZ;
using namespace LV::Theme;

namespace LV
{

static constexpr SkColor CardFill      { 0xFF464646 };
static constexpr SkColor CardSelected  { 0xFF4A4A4A };
static constexpr SkColor MidiGreen     { 0xFF2F9B47 };
static constexpr SkColor AudioBlue     { 0xFF1E73D6 };
static constexpr SkColor DetailsFill   { 0xFF333333 };
static constexpr SkColor ButtonFill    { 0xFF5A5A5A };
static constexpr SkColor DefaultButton { 0xFF2F7BEA };

static constexpr float CardHeight { 168.f }, DetailsTop { 214.f }, FooterHeight { 50.f };

NewTrackView::NewTrackView(AKNode *parent) noexcept : Canvas(parent)
{
    layout().setFlex(1.f);
    QuickHelp::Set(this, "Create New Track", "Choose the kind of track, its details and how many to create.");
}

NewTrackView::Rects NewTrackView::rects(const SkSize &s) const noexcept
{
    Rects r;
    const float gap { 16.f }, cardWidth { (s.width() - 3.f * gap) * 0.5f };
    r.midi = SkRect::MakeXYWH(gap, 16.f, cardWidth, CardHeight);
    r.audio = SkRect::MakeXYWH(gap * 2.f + cardWidth, 16.f, cardWidth, CardHeight);
    r.midiOption = SkRect::MakeXYWH(r.midi.left() + 14.f, r.midi.top() + 110.f, r.midi.width() - 28.f, 22.f);
    r.audioOption = SkRect::MakeXYWH(r.audio.left() + 14.f, r.audio.top() + 110.f, r.audio.width() - 28.f, 22.f);
    r.popup = SkRect::MakeXYWH(16.f, DetailsTop + 48.f, s.width() * 0.5f - 24.f, 24.f);
    r.library = SkRect::MakeXYWH(16.f, DetailsTop + 82.f, 120.f, 18.f);
    r.mono = SkRect::MakeXYWH(16.f, DetailsTop + 48.f, 74.f, 24.f);
    r.stereo = SkRect::MakeXYWH(16.f + 74.f, DetailsTop + 48.f, 74.f, 24.f);

    const float footerY { s.height() - FooterHeight + 13.f };
    r.create = SkRect::MakeXYWH(s.width() - 16.f - 80.f, footerY, 80.f, 24.f);
    r.cancel = SkRect::MakeXYWH(r.create.left() - 10.f - 80.f, footerY, 80.f, 24.f);
    r.count = SkRect::MakeXYWH(s.width() * 0.5f - 10.f, footerY, 40.f, 24.f);
    r.minus = SkRect::MakeXYWH(r.count.right() + 6.f, footerY, 24.f, 24.f);
    r.plus = SkRect::MakeXYWH(r.minus.right() + 2.f, footerY, 24.f, 24.f);
    return r;
}

std::string NewTrackView::instrumentName() const
{
    if (choice.clap)
        return choice.clap->name;

    return choice.patch;
}

static void DrawNoteGlyph(SkCanvas &c, float cx, float cy)
{
    // ♪ (two eighth notes beamed, as Logic's MIDI icon)
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(SK_ColorWHITE);
    c.drawOval(SkRect::MakeXYWH(cx - 10.f, cy + 3.f, 8.f, 6.f), p);
    c.drawOval(SkRect::MakeXYWH(cx + 2.f, cy + 1.f, 8.f, 6.f), p);
    c.drawRect(SkRect::MakeXYWH(cx - 3.6f, cy - 9.f, 1.8f, 15.f), p);
    c.drawRect(SkRect::MakeXYWH(cx + 8.4f, cy - 11.f, 1.8f, 15.f), p);
    SkPathBuilder beam;
    beam.moveTo(cx - 3.6f, cy - 9.f);
    beam.lineTo(cx + 10.2f, cy - 11.f);
    beam.lineTo(cx + 10.2f, cy - 7.f);
    beam.lineTo(cx - 3.6f, cy - 5.f);
    beam.close();
    c.drawPath(beam.detach(), p);
}

static void DrawWaveGlyph(SkCanvas &c, float cx, float cy)
{
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(SK_ColorWHITE);
    p.setStrokeWidth(2.f);
    p.setStrokeCap(SkPaint::kRound_Cap);
    static constexpr float Heights[] { 4.f, 9.f, 14.f, 20.f, 14.f, 9.f, 4.f };

    for (int i = 0; i < 7; i++)
    {
        const float x { cx + float(i - 3) * 4.f };
        c.drawLine(x, cy - Heights[i] * 0.5f, x, cy + Heights[i] * 0.5f, p);
    }
}

static void DrawCheck(SkCanvas &c, const SkRect &box, bool on, const std::string &label)
{
    const SkRect square { SkRect::MakeXYWH(box.left(), box.centerY() - 7.f, 14.f, 14.f) };
    FillRRect(c, square, 3.f, on ? DefaultButton : 0xFF5C5C5C);

    if (on)
    {
        SkPaint p;
        p.setAntiAlias(true);
        p.setColor(SK_ColorWHITE);
        p.setStyle(SkPaint::kStroke_Style);
        p.setStrokeWidth(1.8f);
        p.setStrokeCap(SkPaint::kRound_Cap);
        p.setStrokeJoin(SkPaint::kRound_Join);
        SkPathBuilder tick;
        tick.moveTo(square.left() + 3.5f, square.centerY());
        tick.lineTo(square.left() + 6.f, square.centerY() + 3.f);
        tick.lineTo(square.right() - 3.f, square.top() + 3.5f);
        c.drawPath(tick.detach(), p);
    }

    const SkFont font { Font(12.f) };
    DrawText(c, label, square.right() + 7.f, CenterBaseline(font, box.top(), box.height()), font, Text);
}

void NewTrackView::draw(SkCanvas &c, const SkSize &s)
{
    const Rects r { rects(s) };
    const SkFont title { Font(15.f, Weight::Semibold) }, option { Font(12.f) }, label { Font(12.f) }, bold { Font(12.f, Weight::Semibold) };

    // The cards: the chosen one framed in its color
    for (const bool midi : { true, false })
    {
        const SkRect card { midi ? r.midi : r.audio };
        const bool chosen { choice.instrument == midi };
        const SkColor color { midi ? MidiGreen : AudioBlue };
        FillRRect(c, card, 9.f, chosen ? CardSelected : CardFill);

        if (chosen)
        {
            SkPaint edge;
            edge.setAntiAlias(true);
            edge.setStyle(SkPaint::kStroke_Style);
            edge.setStrokeWidth(2.f);
            edge.setColor(color);
            c.drawRRect(SkRRect::MakeRectXY(card.makeInset(1.f, 1.f), 8.f, 8.f), edge);
        }

        SkPaint circle;
        circle.setAntiAlias(true);
        circle.setColor(color);
        const float cx { card.centerX() }, cy { card.top() + 40.f };
        c.drawCircle(cx, cy, 23.f, circle);

        if (midi)
            DrawNoteGlyph(c, cx, cy);
        else
            DrawWaveGlyph(c, cx, cy);

        DrawText(c, midi ? "MIDI" : "Audio", cx, card.top() + 92.f, title, Text, Align::Center);

        const SkRect opt { midi ? r.midiOption : r.audioOption };
        DrawPlate(c, opt, chosen ? color : ButtonFill, 5.f);
        DrawText(c, midi ? "Software Instrument" : "Mic or Line", opt.centerX(), CenterBaseline(option, opt.top(), opt.height()), option, Text, Align::Center);

        if (midi)
        {
            const SkRect other { opt.makeOffset(0.f, 28.f) };
            FillRRect(c, other, 5.f, 0xFF3E3E3E);
            DrawText(c, "External MIDI", other.centerX(), CenterBaseline(option, other.top(), other.height()), option, GlyphDisabled, Align::Center);
        }
    }

    // Details of the kind chosen
    FillRect(c, SkRect::MakeLTRB(0.f, DetailsTop, s.width(), s.height() - FooterHeight), DetailsFill);
    DrawText(c, "Details", 16.f, DetailsTop + 22.f, bold, TextSecondary);

    if (choice.instrument)
    {
        DrawText(c, "Instrument:", 16.f, DetailsTop + 42.f, label, Text);
        DrawPlate(c, r.popup, 0xFF505050, 5.f);
        DrawText(c, Elide(instrumentName(), option, r.popup.width() - 36.f), r.popup.left() + 9.f, CenterBaseline(option, r.popup.top(), r.popup.height()), option, Text);

        // The popup's arrows on a blue square, as macOS draws them
        const SkRect arrows { SkRect::MakeXYWH(r.popup.right() - 21.f, r.popup.top() + 3.f, 18.f, r.popup.height() - 6.f) };
        FillRRect(c, arrows, 4.f, DefaultButton);
        SkPaint pen;
        pen.setAntiAlias(true);
        pen.setStyle(SkPaint::kStroke_Style);
        pen.setStrokeWidth(1.4f);
        pen.setStrokeCap(SkPaint::kRound_Cap);
        pen.setColor(SK_ColorWHITE);
        const float ax { arrows.centerX() }, ay { arrows.centerY() };
        c.drawLine(ax - 3.f, ay - 1.5f, ax, ay - 4.5f, pen);
        c.drawLine(ax, ay - 4.5f, ax + 3.f, ay - 1.5f, pen);
        c.drawLine(ax - 3.f, ay + 1.5f, ax, ay + 4.5f, pen);
        c.drawLine(ax, ay + 4.5f, ax + 3.f, ay + 1.5f, pen);

        DrawCheck(c, r.library, choice.openLibrary, "Open Library");
        DrawText(c, "Audio Output:", s.width() * 0.5f + 8.f, DetailsTop + 42.f, label, Text);
        DrawText(c, "Stereo Out", s.width() * 0.5f + 8.f, DetailsTop + 66.f, option, TextSecondary);
    }
    else
    {
        DrawText(c, "Format:", 16.f, DetailsTop + 42.f, label, Text);
        DrawPlate(c, r.mono, choice.stereo ? ButtonFill : DefaultButton, 5.f, false, true);
        DrawPlate(c, r.stereo, choice.stereo ? DefaultButton : ButtonFill, 5.f, true, false);
        DrawText(c, "Mono", r.mono.centerX(), CenterBaseline(option, r.mono.top(), r.mono.height()), option, Text, Align::Center);
        DrawText(c, "Stereo", r.stereo.centerX(), CenterBaseline(option, r.stereo.top(), r.stereo.height()), option, Text, Align::Center);
        DrawText(c, "Audio Output:", s.width() * 0.5f + 8.f, DetailsTop + 42.f, label, Text);
        DrawText(c, "Stereo Out", s.width() * 0.5f + 8.f, DetailsTop + 66.f, option, TextSecondary);
    }

    // Footer: how many, Cancel and Create
    FillRect(c, SkRect::MakeXYWH(0.f, s.height() - FooterHeight, s.width(), 1.f), Divider);
    DrawText(c, "Number of tracks to create:", r.count.left() - 10.f, CenterBaseline(label, r.count.top(), r.count.height()), label, Text, Align::Right);
    FillRRect(c, r.count, 4.f, 0xFF262626);
    DrawText(c, std::to_string(choice.count), r.count.centerX(), CenterBaseline(bold, r.count.top(), r.count.height()), bold, Text, Align::Center);

    for (const auto &[rect, text] : { std::pair { r.minus, "−" }, std::pair { r.plus, "+" } })
    {
        DrawPlate(c, rect, ButtonFill, 4.f);
        DrawText(c, text, rect.centerX(), CenterBaseline(bold, rect.top(), rect.height()), bold, Text, Align::Center);
    }

    DrawPlate(c, r.cancel, ButtonFill, 5.f);
    DrawText(c, "Cancel", r.cancel.centerX(), CenterBaseline(option, r.cancel.top(), r.cancel.height()), option, Text, Align::Center);
    DrawPlate(c, r.create, DefaultButton, 5.f);
    DrawText(c, "Create", r.create.centerX(), CenterBaseline(bold, r.create.top(), r.create.height()), bold, Text, Align::Center);
}

void NewTrackView::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);

    if (!e.pressed || e.button != BTN_LEFT)
        return;

    const SkPoint p { pointerPos() };
    const Rects r { rects(size()) };
    const auto in = [&p](const SkRect &rect){ return rect.contains(p.x(), p.y()); };

    if (in(r.midi))
    {
        choice.instrument = true;

        // A double click on the card creates it right away
        if (doubleClick() && onCreate)
            onCreate();
    }
    else if (in(r.audio))
    {
        choice.instrument = false;

        if (doubleClick() && onCreate)
            onCreate();
    }
    else if (in(r.create))
    {
        if (onCreate)
            onCreate();
        return;
    }
    else if (in(r.cancel))
    {
        if (onCancel)
            onCancel();
        return;
    }
    else if (in(r.minus))
        choice.count = std::max(1, choice.count - 1);
    else if (in(r.plus))
        choice.count = std::min(32, choice.count + 1);
    else if (choice.instrument && in(r.library))
        choice.openLibrary = !choice.openLibrary;
    else if (!choice.instrument && in(r.mono))
        choice.stereo = false;
    else if (!choice.instrument && in(r.stereo))
        choice.stereo = true;
    else if (choice.instrument && in(r.popup) && showMenu)
    {
        // The built-in patches by category, then the CLAP instruments installed
        std::vector<MenuItem> items;
        std::string category;

        for (const Patch &patch : BuiltinPatches())
        {
            if (patch.category != category)
            {
                if (!category.empty())
                    items.push_back({});

                category = patch.category;
                items.push_back({ category, {}, false });
            }

            items.push_back({ "    " + patch.name, [this, name = patch.name]{
                choice.patch = name;
                choice.clap.reset();
                redraw();
            }, true, !choice.clap && choice.patch == patch.name });
        }

        if (!instruments.empty())
        {
            items.push_back({});
            items.push_back({ "CLAP Instruments", {}, false });

            for (const PluginInfo &info : instruments)
                items.push_back({ "    " + info.name, [this, info]{
                    choice.clap = info;
                    choice.patch.clear();
                    redraw();
                }, true, choice.clap && choice.clap->id == info.id });
        }

        showMenu(items, r.popup);
        return;
    }

    redraw();
}

/* ---------------------------------------- NewTrackDialog --------------------------------------- */

NewTrackDialog::NewTrackDialog() noexcept : ToolWindow("Create New Track", 560, 430)
{
    setMinSize(SkISize::Make(520, 430));
    setKeyboardFocusable(true);
    m_anchor.layout().setPositionType(YGPositionTypeAbsolute);
    m_anchor.layout().setWidth(1.f);
    m_anchor.layout().setHeight(1.f);
    m_view.choice.patch = "Electric Piano";
    m_view.onCreate = [this]{ create(); };
    m_view.onCancel = [this]{ setMapped(false); };

    m_timer.setCallback([this](CZTimer*){
        if (auto fn { std::move(m_pending) })
        {
            m_pending = {};
            fn();
        }
    });

    m_view.showMenu = [this](const std::vector<MenuItem> &items, const SkRect &below){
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

        // Below the popup, in the window's coordinates; on the next turn of the loop, after the press
        const SkIRect view { m_view.worldRect() };
        const SkIRect rect { SkIRect::MakeXYWH(view.x() - worldRect().x() + int(below.left()), view.y() - worldRect().y() + int(below.top()),
                                               int(below.width()), int(below.height())) };
        m_pending = [this, rect]{
            m_menu.popup(m_anchor);
            m_menu.setAnchorRect(rect);
        };
        m_timer.start(0);
    };
}

void NewTrackDialog::open(const std::vector<PluginInfo> &plugins, std::function<void(const NewTrackChoice&)> onCreate) noexcept
{
    m_onCreate = std::move(onCreate);
    m_view.instruments.clear();

    for (const PluginInfo &info : plugins)
        if (info.instrument())
            m_view.instruments.push_back(info);

    m_view.choice.count = 1;
    m_view.redraw();
    setMapped(true);
    setKeyboardFocus(true);
}

void NewTrackDialog::create() noexcept
{
    const NewTrackChoice choice { m_view.choice };
    setMapped(false);

    if (m_onCreate)
        m_onCreate(choice);
}

void NewTrackDialog::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    ToolWindow::keyboardKeyEvent(e);

    if (!e.isPressed)
        return;

    if (e.code == KEY_ENTER || e.code == KEY_KPENTER)
        create();
    else if (e.code == KEY_ESC)
        setMapped(false);
}

}
