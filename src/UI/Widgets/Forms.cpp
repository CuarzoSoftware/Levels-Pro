#include <UI/Widgets/Forms.h>
#include <CZ/AK/AKDraw.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkRRect.h>
#include <cmath>

using namespace CZ;
using namespace LV::Theme;

namespace LV::Forms
{

static constexpr SkColor BarFill { 0xFF2E2E2E }, TabSelected { 0xFF4C4C4C }, GlyphSelected { 0xFF4FA3FF };

/* ------------------------------------------- Controls ------------------------------------------ */

Label::Label(const std::string &text, Kind kind, AKNode *parent) noexcept : AKText(text, parent)
{
    setPassive();
    setFontSize(kind == Kind::Note ? 11.f : 12.f);
    setTextColor(kind == Kind::Note || kind == Kind::Value ? TextSecondary : Text);

    if (kind == Kind::Title)
        setFontStyle(SkFontStyle(int(Weight::Semibold), SkFontStyle::kNormal_Width, SkFontStyle::kUpright_Slant));

    if (kind == Kind::Note)
        setWraps(true);
}

Row::Row(const std::string &label, float labelWidth, AKNode *parent) noexcept :
    AKContainer(YGFlexDirectionRow, false, parent),
    m_label(label, Label::Kind::Normal, &m_labelBox)
{
    layout().setAlignItems(YGAlignCenter);
    layout().setGap(YGGutterColumn, 10.f);
    layout().setMinHeight(24.f);
    layout().setFlexShrink(0.f);
    m_labelBox.layout().setWidth(labelWidth);
    m_labelBox.layout().setFlexShrink(0.f);
    m_labelBox.layout().setJustifyContent(YGJustifyFlexEnd);
    controls.layout().setAlignItems(YGAlignCenter);
    controls.layout().setGap(YGGutterColumn, 8.f);
    controls.layout().setFlex(1.f);
    controls.layout().setMinWidth(0.f);
}

Pane::Pane(AKNode *parent) noexcept : AKContainer(YGFlexDirectionColumn, false, parent)
{
    layout().setPadding(YGEdgeHorizontal, 24.f);
    layout().setPadding(YGEdgeVertical, 20.f);
    layout().setGap(YGGutterRow, 10.f);
    layout().setFlex(1.f);
}

CheckBox::CheckBox(const std::string &text, AKNode *parent) noexcept : AKCheckBox(text, false, parent)
{
    label.setFontSize(12.f);
}

Button::Button(const std::string &text, bool isDefault, AKNode *parent) noexcept : AKButton(text, parent)
{
    setStyle(isDefault ? Style::Accent : Style::Secondary);
    textNode().setFontSize(12.f);
    layout().setWidth(84.f);
    layout().setHeight(24.f);
    layout().setFlexShrink(0.f);
}

/* -------------------------------------------- Glyphs ------------------------------------------- */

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

// Smart Tempo's and Metronome's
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

/* -------------------------------------------- PaneBar ------------------------------------------ */

PaneBar::Tab::Icon::Icon(Glyph glyph, AKNode *parent) noexcept : AKCanvas(parent), m_glyph(glyph)
{
    setPassive();
    layout().setWidth(28.f);
    layout().setHeight(24.f);
}

void PaneBar::Tab::Icon::draw(SkCanvas &c, const SkSize &s)
{
    const float cx { s.width() * 0.5f }, cy { s.height() * 0.5f };

    switch (m_glyph)
    {
    case Glyph::Switch:     DrawSwitchGlyph(c, cx, cy, color); break;
    case Glyph::Speaker:    DrawSpeaker(c, cx, cy, color); break;
    case Glyph::Record:     AKDraw::FillCircle(c, cx, cy, 9.f, RecordRed); break;
    case Glyph::MidiPlug:   DrawMidiPlug(c, cx, cy, color); break;
    case Glyph::Automation: DrawAutomationGlyph(c, cx, cy, color); break;
    case Glyph::Metronome:  DrawMetronome(c, cx, cy, color); break;
    }
}

PaneBar::Tab::Tab(const Item &item, AKNode *parent) noexcept :
    AKPressable(CZBorderRadius::Make(6), parent),
    m_icon(item.glyph, this),
    m_title(item.title, Label::Kind::Note, this)
{
    layout().setFlexDirection(YGFlexDirectionColumn);
    layout().setAlignItems(YGAlignCenter);
    layout().setJustifyContent(YGJustifyCenter);
    layout().setGap(YGGutterRow, 4.f);
    layout().setPadding(YGEdgeHorizontal, 10.f);
    layout().setMinWidth(72.f);
    layout().setHeight(52.f);
    m_title.setWraps(false);
}

void PaneBar::Tab::setSelected(bool selected) noexcept
{
    m_selected = selected;
    m_icon.color = selected ? GlyphSelected : Theme::Glyph;
    m_icon.redraw();
    m_title.setTextColor(selected ? Text : TextSecondary);
    updateState();
}

void PaneBar::Tab::updateState() noexcept
{
    if (m_selected)
        setBackgroundColor(TabSelected);
    else
        AKPressable::updateState();
}

PaneBar::PaneBar(const std::vector<Item> &items, AKNode *parent) noexcept : AKSolidColor(BarFill, parent)
{
    layout().setFlexDirection(YGFlexDirectionRow);
    layout().setAlignItems(YGAlignCenter);
    layout().setJustifyContent(YGJustifyCenter);
    layout().setGap(YGGutterColumn, 6.f);
    layout().setHeight(64.f);
    layout().setFlexShrink(0.f);

    for (size_t i = 0; i < items.size(); i++)
    {
        auto &tab { m_tabs.emplace_back(std::make_unique<Tab>(items[i], this)) };
        tab->onClick.subscribe(this, [this, i](const CZPointerButtonEvent &){
            if (onSelect)
                onSelect(i);
        });
    }
}

void PaneBar::select(size_t index) noexcept
{
    for (size_t i = 0; i < m_tabs.size(); i++)
        m_tabs[i]->setSelected(i == index);
}

}
