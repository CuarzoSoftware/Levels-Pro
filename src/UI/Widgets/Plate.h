#ifndef LV_PLATE_H
#define LV_PLATE_H

#include <CZ/AK/Nodes/AKCanvas.h>
#include <CZ/AK/Nodes/AKRoundSolidColor.h>
#include <CZ/AK/Nodes/AKText.h>
#include <functional>
#include <string>

namespace LV
{

/**
 * @brief A small drawing (an icon, a knob) in a node of its own, baked: drawn again only when
 *        setDraw() gives it another drawing. It takes no input (its owner handles the pointer).
 */
class Icon final : public CZ::AKCanvas
{
public:
    using Draw = std::function<void(SkCanvas &c, const SkSize &size)>;
    explicit Icon(CZ::AKNode *parent = nullptr) noexcept;
    void setDraw(Draw draw) noexcept { m_draw = std::move(draw); redraw(); }

protected:
    void draw(SkCanvas &c, const SkSize &size) override { if (m_draw) m_draw(c, size); }

private:
    Draw m_draw;
};

/**
 * @brief A flat slot of the mixer (an insert, a send, an input…): a rounded rect with a label,
 *        centered and cut with an ellipsis, and room at its ends for an icon each (left(), right()).
 *        An icon can take the label's place, between them (center(), see setCenterShown()).
 *
 * It takes no input by default: the slots handle the pointer for their rows.
 */
class SlotPlate : public CZ::AKRoundSolidColor
{
public:
    explicit SlotPlate(float height, CZ::AKNode *parent = nullptr) noexcept;

    void setFill(SkColor fill) noexcept { setBackgroundColor(fill); }
    void setText(const std::string &text, SkColor color) noexcept;

    /// The room taken at the left and the right by the icons (shown only when not 0): the label is
    /// centered between them.
    void setInsets(float left, float right) noexcept;

    Icon &left() noexcept { return m_left; }
    Icon &right() noexcept { return m_right; }

    /// Shows center() instead of the label (between the insets), or the label back.
    void setCenterShown(bool shown) noexcept;
    Icon &center() noexcept { return m_center; }

    SkSize size() const noexcept { return SkSize::Make(worldRect().width(), worldRect().height()); }

private:
    CZ::AKText m_label;
    Icon m_left, m_right, m_center;
    float m_insetLeft { -1.f }, m_insetRight { -1.f };
    bool m_centerShown { false };
};

}

#endif
