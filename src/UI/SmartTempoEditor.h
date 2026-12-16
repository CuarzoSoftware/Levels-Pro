#ifndef LV_SMARTTEMPOEDITOR_H
#define LV_SMARTTEMPOEDITOR_H

#include <UI/Session.h>
#include <UI/WaveCache.h>
#include <CZ/AK/Nodes/AKCanvas.h>

namespace LV
{

/**
 * @brief The Smart Tempo Editor (Logic's), a tab of the editor pane: the beats Smart Tempo found in
 *        the selected audio region's file, over its waveform, and what can be done about them.
 *
 * [ inspector      | 1         2         3         4                 ]
 * [ Region name    | ▼1  .  .  .  ▼2  .  .  .  ▼3  .  .  .  ▼4       ]
 * [ Tempo 96.00    | ~~~~/\/\~~~~~/\/\~~~~~/\/\~~~~~/\/\~~~~~        ]
 * [ [x2]  [/2]     |  |  :  :  :  |  :  :  :  |  :  :  :  |          ]
 * [ Reset  Apply   |                                                  ]
 *
 * The whole file is shown, the part the region plays lighter. Downbeats are the bright lines, with
 * their bar numbers in the ruler; the other beats are dimmer. Like Logic's:
 * - The downbeat's handle (the flag of bar 1) dragged moves the bars along the audio: Set Downbeat.
 * - Any other beat dragged stretches the beats from the downbeat: the region's tempo changes.
 * - ×2 and ÷2 double or halve the tempo (a beat found twice as fast or slow).
 * - Reset goes back to what Smart Tempo found; Apply to Project sets the project's tempo to it.
 * - Right click: Set Downbeat Here, the same and the tempo commands.
 * Edits only change how the region is read (its tempo and downbeat, kept in the project), never
 * its file. Scroll moves along the file, ⌃ scroll zooms.
 */
class SmartTempoEditor final : public CZ::AKCanvas
{
public:
    static constexpr float InspectorWidth { 182.f }, RulerHeight { 40.f };
    SmartTempoEditor(Session &session, CZ::AKNode *parent) noexcept;

    Session &session;

    /// The region shown: the first selected audio region (with a file of its own), or the last one shown.
    const Region *region() const noexcept;
    void updateRegion() noexcept;

    /// Scrolls and zooms (the editor pane gives it its scroll events).
    void scroll(double dx, double dy, bool zoom) noexcept;

    /// Shows the region's whole file.
    void fit() noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void layoutEvent(const CZ::CZLayoutEvent &e) override;

private:
    enum class Part { None, Double, Halve, Reset, Apply, Downbeat, Beat };
    struct Layout { SkRect twice, half, reset, apply; };
    Layout layoutFor() const noexcept;

    /// The beats at the region's tempo: where beat 0 (its downbeat) is and how long a beat is (frames). False: none.
    bool beats(const Region &r, double &downbeat, double &beat) const noexcept;
    double frameToX(double frame) const noexcept { return double(InspectorWidth) + 1.0 + frame / m_framesPerPx - m_scrollX; }
    double xToFrame(double x) const noexcept { return (x - double(InspectorWidth) - 1.0 + m_scrollX) * m_framesPerPx; }
    /// The beat whose line is under @p p (its index from the downbeat), or false.
    bool beatAt(const SkPoint &p, int64_t &index) const noexcept;
    void showMenu(const CZ::CZPointerButtonEvent &e) noexcept;
    void setTempo(double bpm) noexcept;
    void applyToProject() noexcept;

    uint64_t m_regionId { 0 };
    double m_framesPerPx { 512.0 }, m_scrollX { 0.0 };
    bool m_fitPending { true };
    WaveCache m_waves;

    // Dragging a beat or the downbeat's handle
    Part m_drag { Part::None };
    int64_t m_dragBeat { 0 };
    bool m_dragPushed { false };
    double m_dragDownbeat { 0.0 }; // Where the downbeat was when the drag began (frames)
    int64_t m_playheadFrame { -1 };
};

}

#endif
