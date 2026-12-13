#include <UI/Widgets/Plate.h>
#include <UI/Theme.h>

using namespace CZ;

namespace LV
{

static const SkRegion NoInput;

Icon::Icon(AKNode *parent) noexcept : Canvas(parent)
{
    setInputRegion(&NoInput);
    layout().setFlexShrink(0.f);
}

SlotPlate::SlotPlate(float height, AKNode *parent) noexcept :
    AKRoundSolidColor(SK_ColorTRANSPARENT, 3, parent),
    m_label("", this),
    m_left(this),
    m_right(this)
{
    setInputRegion(&NoInput);
    setStrokeWidth(0);
    layout().setHeight(height);
    layout().setFlexShrink(0.f);
    layout().setFlexDirection(YGFlexDirectionRow);
    layout().setJustifyContent(YGJustifyCenter);
    layout().setAlignItems(YGAlignCenter);

    m_label.setInputRegion(&NoInput);
    m_label.enableReplaceImageColor(true);
    m_label.setTruncates(true);
    m_label.layout().setFlexShrink(1.f);
    m_label.layout().setMinWidth(0.f);
    m_label.setFontFamilies({ SkString("Inter") });
    m_label.setFontStyle(SkFontStyle(int(Theme::Weight::Medium), SkFontStyle::kNormal_Width, SkFontStyle::kUpright_Slant));
    m_label.setFontSize(9.5f);

    for (Icon *icon : { &m_left, &m_right })
    {
        icon->layout().setPositionType(YGPositionTypeAbsolute);
        icon->layout().setPosition(YGEdgeTop, 0.f);
        icon->layout().setHeightPercent(100.f);
    }

    m_left.layout().setPosition(YGEdgeLeft, 0.f);
    m_right.layout().setPosition(YGEdgeRight, 0.f);
    setInsets(0.f, 0.f);
}

void SlotPlate::setText(const std::string &text, SkColor color) noexcept
{
    m_label.setText(text);
    m_label.setColor(color);
    m_label.setVisible(!text.empty());
}

void SlotPlate::setInsets(float left, float right) noexcept
{
    if (left == m_insetLeft && right == m_insetRight)
        return;

    m_insetLeft = left;
    m_insetRight = right;
    m_left.setVisible(left > 0.f);
    m_right.setVisible(right > 0.f);
    m_left.layout().setWidth(std::max(left, 1.f));
    m_right.layout().setWidth(std::max(right, 1.f));

    // The label keeps 3 points from the ends (or from the icons)
    layout().setPadding(YGEdgeLeft, left + 3.f);
    layout().setPadding(YGEdgeRight, right + 3.f);
}

}
