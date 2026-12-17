#ifndef LV_FLEXINSPECTOR_H
#define LV_FLEXINSPECTOR_H

#include <UI/Session.h>
#include <CZ/AK/Nodes/AKCanvas.h>
#include <functional>
#include <string>
#include <vector>

namespace LV
{

/**
 * @brief The Track inspector's Flex (Logic's): the selected audio track's Flex Mode and the
 *        parameters of its algorithm, under a title that folds it.
 *
 * Slicing: Fill Gaps, Decay, Slice Length. Rhythmic: Loop Length, Decay, Loop Offset. Monophonic:
 * Percussive. Polyphonic: Complex. Tempophone: Grain Size, Crossfade. Flex Pitch: Formant Track,
 * Formant Shift. Speed has none. Values are dragged up and down (a double click resets them).
 * Hidden unless an audio track is selected.
 */
class FlexInspector final : public CZ::AKCanvas
{
public:
    FlexInspector(Session &session, CZ::AKNode *parent) noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    struct Row
    {
        std::string label;
        bool check { false };                              ///< A checkbox (else a value; the first row: the mode's menu)
        std::function<float(const FlexParams &)> get {};
        std::function<void(FlexParams &, float)> set {};
        std::function<std::string(float)> text {};
        float min { 0.f }, max { 1.f }, reset { 0.f }, perPoint { 0.01f };
    };

    void rebuild() noexcept;
    const Track *track() const noexcept;
    int rowAt(float y) const noexcept;

    Session &m_session;
    std::vector<Row> m_rows;
    bool m_open { true };
    int m_dragRow { -1 };
    float m_dragY { 0.f }, m_dragFrom { 0.f };
    bool m_dragged { false };
};

}

#endif
