#include <UI/Widgets/TileLayer.h>
#include <CZ/AK/Nodes/AKCanvas.h>
#include <CZ/AK/AKApp.h>
#include <CZ/AK/AKScene.h>
#include <CZ/AK/Events/AKRenderEvent.h>
#include <CZ/Core/CZMouseSettings.h>
#include <CZ/Core/CZTime.h>
#include <CZ/Ream/RPass.h>
#include <CZ/Ream/RPainter.h>
#include <CZ/Ream/RImage.h>
#include <cmath>

using namespace CZ;
using namespace LV;

TileLayer::TileLayer(AKNode *parent) noexcept : AKRenderable(RenderableHint::Image, parent) {}

void TileLayer::setOrigin(double x, double y) noexcept
{
    if (x == m_originX && y == m_originY)
        return;

    m_originX = x;
    m_originY = y;
    addDamage(AK_IRECT_INF);
}

void TileLayer::invalidate() noexcept
{
    m_tiles.clear();
    addDamage(AK_IRECT_INF);
}

void TileLayer::snappedOrigin(int64_t &x, int64_t &y, float &fx, float &fy) const noexcept
{
    // On whole pixels: the tiles are drawn 1:1, never resampled
    const double s { double(std::max(1, m_tileScale)) };
    const double ox { std::round(m_originX * s) / s }, oy { std::round(m_originY * s) / s };
    x = int64_t(std::floor(ox));
    y = int64_t(std::floor(oy));
    fx = float(ox - double(x));
    fy = float(oy - double(y));
}

void TileLayer::visibleTiles(int64_t &c0, int64_t &c1, int64_t &r0, int64_t &r1) const noexcept
{
    int64_t x, y;
    float fx, fy;
    snappedOrigin(x, y, fx, fy);
    const SkSize s { size() };
    const auto floorDiv { [](int64_t a){ return a >= 0 ? a / TileSize : -((-a + TileSize - 1) / TileSize); } };
    c0 = floorDiv(x);
    r0 = floorDiv(y);
    c1 = floorDiv(x + int64_t(std::ceil(s.width())) + 1) + 1;
    r1 = floorDiv(y + int64_t(std::ceil(s.height())) + 1) + 1;
}

void TileLayer::onSceneBegin()
{
    if (scale() != m_tileScale)
    {
        m_tileScale = scale();
        invalidate();
    }

    if (size().isEmpty())
        return;

    // The content covers it (what drawTile() draws must be opaque)
    opaqueRegion.setRect(SkIRect::MakeSize(worldRect().size()));

    int64_t c0, c1, r0, r1;
    visibleTiles(c0, c1, r0, r1);

    // Those out of view are dropped (a margin of one tile is kept, for scrolling back and forth)
    for (auto it = m_tiles.begin(); it != m_tiles.end(); )
    {
        const auto [c, r] { it->first };

        if (c < c0 - 1 || c >= c1 + 1 || r < r0 - 1 || r >= r1 + 1)
            it = m_tiles.erase(it);
        else
            it++;
    }

    // Those coming into view are drawn. A point larger than TileSize, so that whatever fraction
    // of a point the origin is at, a tile's image covers its whole place
    for (int64_t r = r0; r < r1; r++)
        for (int64_t c = c0; c < c1; c++)
        {
            Tile &tile { m_tiles[{ c, r }] };

            if (tile.surface)
                continue;

            tile.surface = RSurface::Make({ TileSize + 1, TileSize + 1 }, SkScalar(m_tileScale), true);

            if (!tile.surface)
                continue;

            auto pass { tile.surface->beginPass() };
            SkCanvas *canvas { pass ? pass->getCanvas() : nullptr };

            if (!canvas)
                continue;

            const SkRect rect { SkRect::MakeXYWH(float(c * TileSize), float(r * TileSize), TileSize + 1, TileSize + 1) };
            canvas->save();
            canvas->clear(SK_ColorTRANSPARENT);
            canvas->translate(-rect.x(), -rect.y());
            drawTile(*canvas, rect);
            canvas->restore();
            m_tilesDrawn++;
        }
}

void TileLayer::renderEvent(const AKRenderEvent &e)
{
    if (e.damage.isEmpty() || m_tiles.empty())
        return;

    auto *painter { e.pass->getPainter() };
    int64_t x, y, c0, c1, r0, r1;
    float fx, fy;
    snappedOrigin(x, y, fx, fy);
    visibleTiles(c0, c1, r0, r1);
    const float s { float(m_tileScale) };

    for (int64_t r = r0; r < r1; r++)
        for (int64_t c = c0; c < c1; c++)
        {
            const auto it { m_tiles.find({ c, r }) };

            if (it == m_tiles.end() || !it->second.surface)
                continue;

            // The tile's place, in whole points; the fraction of the origin is taken from the image
            RDrawImageInfo info {};
            info.image = it->second.surface->image();
            info.srcScale = 1.f;
            info.src = SkRect::MakeXYWH(fx * s, fy * s, TileSize * s, TileSize * s);
            info.dst = SkIRect::MakeXYWH(e.rect.x() + int(c * TileSize - x), e.rect.y() + int(r * TileSize - y), TileSize, TileSize);
            info.minFilter = info.magFilter = RImageFilter::Nearest;
            painter->drawImage(info, &e.damage);
        }
}

SkPoint TileLayer::pointerPos() const noexcept
{
    const SkPoint p { AKApp::Get()->pointer().pos() };
    return { p.x() - SkIntToScalar(worldRect().x()), p.y() - SkIntToScalar(worldRect().y()) };
}

void TileLayer::grabPointer(bool grab) noexcept
{
    if (!scene())
        return;

    if (grab)
        scene()->setPointerGrab(this);
    else if (scene()->pointerGrab() == this)
        scene()->setPointerGrab(nullptr);
}

bool TileLayer::doubleClick() noexcept
{
    const UInt64 now { CZTime::Ms() };
    const bool twice { now - m_lastPressMs < CZMouseSettings::DoubleClickMs() };
    m_lastPressMs = twice ? 0 : now;
    return twice;
}

bool TileLayer::Ctrl() noexcept { return AKCanvas::Ctrl(); }
bool TileLayer::Shift() noexcept { return AKCanvas::Shift(); }
bool TileLayer::Alt() noexcept { return AKCanvas::Alt(); }
