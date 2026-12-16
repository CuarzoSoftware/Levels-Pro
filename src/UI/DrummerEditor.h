#ifndef LV_DRUMMEREDITOR_H
#define LV_DRUMMEREDITOR_H

#include <UI/Session.h>
#include <CZ/AK/Nodes/AKCanvas.h>

namespace LV
{

/**
 * @brief The Drummer Editor (Logic's), a tab of the editor pane: how the drummer plays the selected
 *        Drummer region.
 *
 * [ (MS) Mason ⌄    | Loud          | Kit            | Fills (o) 🔒 | Details          ]
 * [ Rock            |   .   .  (o)  | ● Hi-Hat ==o== |              | Feel  Pull ─o─ Push]
 * [ Plays it big…   | Simple Complex| ● Ride   ─o─── | Swing (o) 🔒 | Ghost Notes ──o── ]
 * [ Preset [Verse⌄] |   .   .   .   | ● Kick & Snare | [8th][16th]  | Hi-Hat Closed─o─Open]
 * [ Regenerate  Convert to MIDI     | Soft          | ● Toms …     |              | [x] Half-time     ]
 *
 * Like Logic's:
 * - The drummer's card: their name (a menu of every drummer, by genre), genre and style, the
 *   region's preset (a menu of theirs and the user's, and Save Preset…).
 * - The XY pad: simple (left) to complex (right), soft (bottom) to loud (top).
 * - The kit: each piece on or off (its round button), and which of its patterns (the slider).
 * - Fills and Swing knobs, each with a padlock (presets and drummers don't change them), and
 *   whether the swing is on the 8ths or the 16ths.
 * - Details: Feel (pull behind the beat, push ahead), Ghost Notes, Hi-Hat (closed to open), Half-time.
 * - Regenerate plays another take of the same settings; Convert to MIDI makes it a MIDI region.
 *
 * A drag is one undo step; the region's notes are generated again as it goes.
 */
class DrummerEditor final : public CZ::AKCanvas
{
public:
    DrummerEditor(Session &session, CZ::AKNode *parent) noexcept;

    Session &session;

    /// The region shown: the first selected Drummer region (or the last one shown, still there).
    const Region *region() const noexcept;
    void updateRegion() noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;

private:
    enum class Part { None, Drummer, Preset, Regenerate, Convert, Pad, PieceOn, PiecePattern, Fills, FillsLock, Swing, SwingLock,
                      Swing8, Swing16, Feel, Ghost, HiHat, HalfTime };

    struct Layout
    {
        SkRect card, drummer, preset, regenerate, convert;
        SkRect pad;
        SkRect kit, pieceOn[5], pieceSlider[5];
        SkRect fills, fillsLock, swing, swingLock, swing8, swing16;
        SkRect details, feel, ghost, hiHat, halfTime;
        float width { 0.f }; // Of all of it (wider than the pane: it scrolls)
    };

    Layout layoutFor(const SkSize &size) const noexcept;
    Part partAt(const SkPoint &p, int &index) const noexcept;

    /// Changes the region's settings: @p undo false while a drag goes on (its press pushed one).
    void edit(const std::function<void(DrummerParams &)> &change, bool undo = true) noexcept;
    void dragTo(const SkPoint &p) noexcept;
    void showDrummerMenu(const CZ::CZPointerButtonEvent &e) noexcept;
    void showPresetMenu(const CZ::CZPointerButtonEvent &e) noexcept;

    uint64_t m_regionId { 0 };
    float m_scrollX { 0.f };

    Part m_drag { Part::None };
    int m_dragIndex { 0 };
    SkPoint m_dragStart;
    float m_dragValue { 0.f }; // A knob's value when the drag began
};

}

#endif
