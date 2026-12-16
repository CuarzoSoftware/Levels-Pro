#ifndef LV_TILELAYER_H
#define LV_TILELAYER_H

#include <CZ/AK/Nodes/AKRenderable.h>
#include <CZ/Ream/RSurface.h>
#include <CZ/skia/core/SkCanvas.h>
#include <cstdint>
#include <map>
#include <memory>

namespace LV
{

/**
 * @brief A large scrollable content, drawn with Skia in tiles kept on the GPU.
 *
 * The content (in points, from 0, 0) is cut into tiles of TileSize points. Each is drawn once by
 * drawTile() into its own surface and composited by Ream at the scroll origin: scrolling only moves
 * the tiles, drawing just those that come into view. invalidate() drops them when the content
 * changes. What changes every frame belongs in a node over it, not in the tiles.
 */
class TileLayer : public CZ::AKRenderable
{
public:
    static constexpr int TileSize { 512 }; ///< Points

    explicit TileLayer(CZ::AKNode *parent = nullptr) noexcept;

    /// The content's point shown at the node's top left corner.
    void setOrigin(double x, double y) noexcept;
    double originX() const noexcept { return m_originX; }
    double originY() const noexcept { return m_originY; }

    /// Every tile is drawn again (those in view, on the next frame).
    void invalidate() noexcept;

    /// How many tiles were drawn since it was made (tests).
    uint64_t tilesDrawn() const noexcept { return m_tilesDrawn; }

    /// The node's size, in points.
    SkSize size() const noexcept { return SkSize::Make(SkIntToScalar(worldRect().width()), SkIntToScalar(worldRect().height())); }

    /* As AKCanvas's */
    SkPoint pointerPos() const noexcept;
    void grabPointer(bool grab) noexcept;
    bool doubleClick() noexcept;
    static bool Ctrl() noexcept;
    static bool Shift() noexcept;
    static bool Alt() noexcept;

protected:
    /// Draws the content in @p rect (content points): the canvas is set so content coordinates go
    /// on it as they are. Called while the scene renders, for the tiles coming into view. It must
    /// paint every pixel opaque: the layer tells the scene it is (nothing under it is drawn).
    virtual void drawTile(SkCanvas &canvas, const SkRect &rect) = 0;

    void onSceneBegin() override;
    void renderEvent(const CZ::AKRenderEvent &event) override;

private:
    struct Tile
    {
        std::shared_ptr<CZ::RSurface> surface;
    };

    /// The tiles in view: columns [c0, c1) and rows [r0, r1).
    void visibleTiles(int64_t &c0, int64_t &c1, int64_t &r0, int64_t &r1) const noexcept;
    /// The origin rounded to whole pixels, split in whole points and the rest.
    void snappedOrigin(int64_t &x, int64_t &y, float &fx, float &fy) const noexcept;

    std::map<std::pair<int64_t, int64_t>, Tile> m_tiles; ///< By (column, row)
    double m_originX { 0.0 }, m_originY { 0.0 };
    int m_tileScale { 0 };
    uint64_t m_tilesDrawn { 0 };
    uint64_t m_lastPressMs { 0 };
};

}

#endif
