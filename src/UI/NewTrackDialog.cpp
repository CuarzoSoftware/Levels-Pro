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
static constexpr SkColor ButtonFill    { 0xFF5A5A5A };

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

/* ------------------------------------------- TrackCard ----------------------------------------- */

TrackCard::TrackCard(bool midi, AKNode *parent) noexcept : AKCanvas(parent), m_midi(midi)
{
    layout().setFlex(1.f);
    layout().setHeight(168.f);
}

void TrackCard::setChosen(bool chosen) noexcept
{
    if (m_chosen == chosen)
        return;

    m_chosen = chosen;
    redraw();
}

void TrackCard::draw(SkCanvas &c, const SkSize &s)
{
    const SkFont title { Font(15.f, Weight::Semibold) }, option { Font(12.f) };
    const SkRect card { SkRect::MakeSize(s) };
    const SkColor color { m_midi ? MidiGreen : AudioBlue };
    FillRRect(c, card, 9.f, m_chosen ? CardSelected : CardFill);

    if (m_chosen)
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

    if (m_midi)
        DrawNoteGlyph(c, cx, cy);
    else
        DrawWaveGlyph(c, cx, cy);

    DrawText(c, m_midi ? "MIDI" : "Audio", cx, card.top() + 92.f, title, Text, Align::Center);

    const SkRect opt { SkRect::MakeXYWH(14.f, 110.f, card.width() - 28.f, 22.f) };
    DrawPlate(c, opt, m_chosen ? color : ButtonFill, 5.f);
    DrawText(c, m_midi ? "Software Instrument" : "Mic or Line", opt.centerX(), CenterBaseline(option, opt.top(), opt.height()), option, Text, Align::Center);

    if (m_midi)
    {
        const SkRect other { opt.makeOffset(0.f, 28.f) };
        FillRRect(c, other, 5.f, 0xFF3E3E3E);
        DrawText(c, "External MIDI", other.centerX(), CenterBaseline(option, other.top(), other.height()), option, GlyphDisabled, Align::Center);
    }
}

void TrackCard::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (!e.pressed || e.button != BTN_LEFT)
        return;

    onChosen.notify();

    if (doubleClick())
        onDoubleClick.notify();
}

/* ---------------------------------------- NewTrackDialog --------------------------------------- */

NewTrackDialog::NewTrackDialog() noexcept : ToolWindow("Create New Track", 560, 430)
{
    setMinSize(SkISize::Make(520, 430));
    setKeyboardFocusable(true);
    QuickHelp::Set(&body, "Create New Track", "Choose the kind of track, its details and how many to create.");

    m_cards.layout().setPadding(YGEdgeAll, 16.f);
    m_cards.layout().setGap(YGGutterColumn, 16.f);
    m_cards.layout().setFlexShrink(0.f);

    for (TrackCard *card : { &m_midi, &m_audio })
    {
        card->onChosen.subscribe(this, [this, card]{ choose(card == &m_midi); });
        card->onDoubleClick.subscribe(this, [this]{ create(); }); // Right away
    }

    m_details.layout().setFlexDirection(YGFlexDirectionColumn);
    m_details.layout().setPadding(YGEdgeAll, 16.f);
    m_details.layout().setGap(YGGutterRow, 10.f);
    m_details.layout().setFlex(1.f);
    m_detailsTitle.setTextColor(TextSecondary);
    m_columns.layout().setGap(YGGutterColumn, 24.f);

    for (AKContainer *box : { &m_instrumentBox, &m_formatBox, &m_outputBox })
    {
        box->layout().setWidth(250.f);
        box->layout().setGap(YGGutterRow, 8.f);
        box->layout().setAlignItems(YGAlignFlexStart);
    }

    m_format.layout().setWidth(148.f);

    m_instrument.onChoice = [this](const std::pair<bool, std::string> &chosen){
        m_choice.clap.reset();
        m_choice.patch.clear();

        if (!chosen.first)
            m_choice.patch = chosen.second;
        else if (const auto it { std::find_if(m_instruments.begin(), m_instruments.end(), [&chosen](const PluginInfo &p){ return p.id == chosen.second; }) };
                 it != m_instruments.end())
            m_choice.clap = *it;
    };
    m_library.onToggled.subscribe(this, [this](bool on){ m_choice.openLibrary = on; });
    m_format.onSelected.subscribe(this, [this](size_t index){ m_choice.stereo = index == 1; });

    m_footerLine.layout().setHeight(1.f);
    m_footerLine.layout().setFlexShrink(0.f);
    m_footer.layout().setHeight(50.f);
    m_footer.layout().setFlexShrink(0.f);
    m_footer.layout().setAlignItems(YGAlignCenter);
    m_footer.layout().setPadding(YGEdgeHorizontal, 16.f);
    m_footer.layout().setGap(YGGutterColumn, 10.f);
    m_footerSpace.layout().setFlex(1.f);
    m_count.setFieldWidth(40.f);
    m_count.setDefaultValue(1);
    m_count.onSubmit.subscribe(this, [this]{ create(); });
    m_cancel.onClick.subscribe(this, [this](const CZPointerButtonEvent &){ setMapped(false); });
    m_create.onClick.subscribe(this, [this](const CZPointerButtonEvent &){ create(); });

    m_choice.patch = "Electric Piano";
    choose(true);
}

void NewTrackDialog::choose(bool instrument) noexcept
{
    m_choice.instrument = instrument;
    m_midi.setChosen(instrument);
    m_audio.setChosen(!instrument);
    m_instrumentBox.setVisible(instrument);
    m_formatBox.setVisible(!instrument);
}

void NewTrackDialog::listInstruments() noexcept
{
    // The built-in patches by category, then the CLAP instruments installed
    std::vector<Forms::Choice<std::pair<bool, std::string>>> choices;
    std::string category;

    for (const Patch &patch : BuiltinPatches())
    {
        choices.push_back({ patch.name, { false, patch.name }, true, patch.category != category, patch.category });
        category = patch.category;
    }

    for (const PluginInfo &info : m_instruments)
        choices.push_back({ info.name, { true, info.id }, true, &info == &m_instruments.front(), "CLAP Instruments" });

    m_instrument.setChoices(choices, { m_choice.clap.has_value(), m_choice.clap ? m_choice.clap->id : m_choice.patch });
}

void NewTrackDialog::open(const std::vector<PluginInfo> &plugins, std::function<void(const NewTrackChoice&)> onCreate) noexcept
{
    m_onCreate = std::move(onCreate);
    m_instruments.clear();

    for (const PluginInfo &info : plugins)
        if (info.instrument())
            m_instruments.push_back(info);

    listInstruments();
    m_count.setValue(1);
    present();
    setKeyboardFocus(true);
}

void NewTrackDialog::create() noexcept
{
    m_count.commit();
    m_choice.count = int(m_count.value());
    const NewTrackChoice choice { m_choice };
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
    else if (e.code == KEY_ESC && !typing())
        setMapped(false);
}

}
