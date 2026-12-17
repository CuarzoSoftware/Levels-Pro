#ifndef LV_REGIONINSPECTOR_H
#define LV_REGIONINSPECTOR_H

#include <UI/Session.h>
#include <CZ/AK/Nodes/AKCanvas.h>
#include <functional>
#include <string>
#include <vector>

namespace LV
{

/**
 * @brief Logic's Region inspector, on top of the Inspector: the parameters of the selected regions.
 *
 * Its title bar shows the region's name (or how many are selected); a click on it folds it. Its
 * rows: checkboxes, values dragged up and down (a double click returns them to where they start)
 * and pop-up menus. With several regions selected a change goes for all of them: a drag moves each
 * one's value by as much (shown with "*" where they differ), a checkbox or a menu sets them all.
 *
 * MIDI regions: Mute, Loop, Quantize, Q-Swing, Transpose, Velocity, and under More Q-Strength,
 * Q-Range, Q-Flam, Dynamics, Gate Time, Delay. Audio regions: Mute, Loop, Gain, Reverse, Fade In,
 * its Curve, Fade Out, its Type and Curve, and under More Delay. On a track with Flex, Flex too
 * and, flexed, Quantize and Q-Swing (Q-Strength and Q-Range under More), with Flex Pitch's Pitch
 * Correction, Scale Quantize and Key. Audio regions also show their Tempo (Smart Tempo's, set by
 * dragging) and, with Flex, Flex & Follow. Then for both Color, Position, Length and Lock Time Position.
 */
class RegionInspector final : public CZ::AKCanvas
{
public:
    RegionInspector(Session &session, CZ::AKNode *parent) noexcept;

    /// Its height: the title bar, and its rows if it's open.
    float wantedHeight() const noexcept;

    /// Called when it wants another height.
    std::function<void()> onHeightChanged;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    struct Row
    {
        enum class Kind { Check, Number, Menu, More, Swatch } kind;
        std::string label;
        std::function<int64_t(const Region &)> get {};       ///< Its value (checks: 0 or 1; menus: the index)
        std::function<void(Region &, int64_t)> set {};
        std::function<std::string(const Region &)> text {};   ///< How the value reads
        int64_t min { 0 }, max { 0 }, reset { 0 };
        double perPoint { 1.0 };                               ///< Numbers: how much a point of dragging changes them
        std::vector<std::string> items {};                     ///< Menus
        /// Set through the project (instead of set): the regions, the value, whether it's an undo step
        std::function<void(const std::vector<uint64_t> &, int64_t, bool)> apply {};
    };

    void rebuild() noexcept;
    int rowAt(float y) const noexcept;
    std::vector<uint64_t> ids() const;
    const Region *first() const;

    Session &m_session;
    std::vector<Row> m_rows;
    bool m_open { true }, m_more { false }, m_midi { false };
    int m_count { 0 };            ///< Regions selected

    // A value being dragged
    int m_dragRow { -1 };
    float m_dragY { 0.f };
    bool m_dragged { false };
    std::vector<std::pair<uint64_t, int64_t>> m_origins; ///< Each region's value when it started
};

}

#endif
