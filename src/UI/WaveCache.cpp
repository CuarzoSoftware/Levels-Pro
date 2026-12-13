#include <UI/WaveCache.h>
#include <Audio/Source.h>
#include <CZ/skia/core/SkPaint.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkSurface.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>

using namespace LV;

size_t WaveCache::KeyHash::operator()(const Key &k) const noexcept
{
    uint64_t fpp, amp { 0 };
    std::memcpy(&fpp, &k.framesPerPx, sizeof(fpp));
    std::memcpy(&amp, &k.amp, sizeof(k.amp));
    size_t h { std::hash<const void*>{}(k.owner) };
    for (const uint64_t v : { fpp, uint64_t(k.height), amp, uint64_t(k.tile) })
        h ^= std::hash<uint64_t>{}(v) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    return h;
}

namespace
{
    class SourceData final : public WaveCache::Data
    {
    public:
        explicit SourceData(const std::shared_ptr<const Source> &s) noexcept : source { *s } { owner = s; frames = s->frames; }
        void peak(int64_t start, int64_t end, float &min, float &max) const noexcept override { source.peak(start, end, min, max); }
        const Source &source;
    };
}

size_t WaveCache::Bytes(const sk_sp<SkImage> &image) noexcept
{
    return image ? size_t(image->width()) * size_t(image->height()) : 0;
}

void WaveCache::draw(SkCanvas &c, const std::shared_ptr<const Source> &source, double originX, bool mirrored,
                     int64_t from, int64_t to, float top, float bottom, SkColor color, double framesPerPoint)
{
    if (source)
        draw(c, SourceData { source }, originX, mirrored, from, to, top, bottom, color, framesPerPoint);
}

void WaveCache::draw(SkCanvas &c, const Data &data, double originX, bool mirrored,
                     int64_t from, int64_t to, float top, float bottom, SkColor color, double framesPerPoint)
{
    if (!data.owner || framesPerPoint <= 0.0 || bottom - top < 1.f)
        return;

    from = std::max<int64_t>(0, from);
    to = std::min(to, data.frames);

    if (to <= from)
        return;

    // In screen pixels: tiles are drawn 1:1, at whole pixels. Assumes a scale and a translation
    const SkMatrix m { c.getTotalMatrix() };
    const double sx { m.getScaleX() }, sy { m.getScaleY() };

    if (sx <= 0.0 || sy <= 0.0)
        return;

    Key key {};
    key.owner = data.owner.get();
    key.framesPerPx = framesPerPoint / sx;
    key.amp = float((double(bottom) - double(top)) * sy * 0.5);
    key.height = int(std::ceil(key.amp * 2.f)) + 2;

    const double origin { std::round(originX * sx + m.getTranslateX()) };
    const double tileTop { std::round(double(top) * sy + m.getTranslateY()) - 1.0 };

    // The columns of the source shown, then those in view
    const double colFrom { double(from) / key.framesPerPx }, colTo { double(to) / key.framesPerPx };
    const SkIRect view { c.getDeviceClipBounds() };

    if (view.isEmpty())
        return;

    double visFrom, visTo;

    if (mirrored)
    {
        visFrom = origin - double(view.right());
        visTo = origin - double(view.left());
    }
    else
    {
        visFrom = double(view.left()) - origin;
        visTo = double(view.right()) - origin;
    }

    const double a { std::max(colFrom, visFrom) }, b { std::min(colTo, visTo) };

    if (b <= a)
        return;

    c.save();
    c.resetMatrix();

    // Frames outside [from, to) aren't shown
    if (mirrored)
        c.clipRect(SkRect::MakeLTRB(float(origin - colTo), -1e6f, float(origin - colFrom), 1e6f));
    else
        c.clipRect(SkRect::MakeLTRB(float(origin + colFrom), -1e6f, float(origin + colTo), 1e6f));

    SkPaint paint;
    paint.setColor(color); // Alpha-only images take the paint's color

    for (int64_t t = int64_t(std::floor(a / TileWidth)); double(t) * TileWidth < b; t++)
    {
        key.tile = t;
        const sk_sp<SkImage> image { tile(data, key) };

        if (!image)
            continue;

        const double tileStart { double(t) * TileWidth };

        if (mirrored)
        {
            c.save();
            c.translate(float(origin - tileStart), float(tileTop));
            c.scale(-1.f, 1.f);
            c.drawImage(image, 0.f, 0.f, SkSamplingOptions(), &paint);
            c.restore();
        }
        else
            c.drawImage(image, float(origin + tileStart), float(tileTop), SkSamplingOptions(), &paint);
    }

    c.restore();
}

sk_sp<SkImage> WaveCache::tile(const Data &data, const Key &key)
{
    auto it { m_tiles.find(key) };

    if (it != m_tiles.end())
    {
        Entry &e { it->second };

        // Another one at the address of a gone one: drawn again
        if (e.owner.expired())
        {
            m_bytes -= Bytes(e.image);
            m_uses.erase(e.use);
            m_tiles.erase(it);
        }
        else
        {
            m_uses.splice(m_uses.begin(), m_uses, e.use);

            // Recorded audio grew: drawn again if the tile wasn't full and has new columns
            const auto columns { [&](int64_t frames){ return int64_t(std::ceil(double(frames) / key.framesPerPx)); } };
            const int64_t tileEnd { (key.tile + 1) * TileWidth + 1 };

            if (data.frames != e.frames && columns(e.frames) < tileEnd && columns(data.frames) != columns(e.frames))
            {
                m_bytes -= Bytes(e.image);
                e.image = render(data, key);
                e.frames = data.frames;
                m_bytes += Bytes(e.image);
                m_tilesDrawn++;
            }

            return e.image;
        }
    }

    sk_sp<SkImage> image { render(data, key) };
    m_tilesDrawn++;
    m_uses.push_front(key);
    m_tiles.emplace(key, Entry { data.owner, image, data.frames, m_uses.begin() });
    m_bytes += Bytes(image);
    return image;
}

sk_sp<SkImage> WaveCache::render(const Data &data, const Key &key) const
{
    auto surface { SkSurfaces::Raster(SkImageInfo::MakeA8(TileWidth, key.height)) };

    if (!surface)
        return nullptr;

    SkCanvas *c { surface->getCanvas() };
    c->clear(SK_ColorTRANSPARENT);

    // For each column, the lowest and highest sample that falls in it (one more on each side, so
    // that tiles meet without a seam)
    const float mid { 1.f + key.amp }, amp { key.amp };
    const int64_t first { key.tile * TileWidth };
    std::vector<SkPoint> top, bottom;
    top.reserve(TileWidth + 2);
    bottom.reserve(TileWidth + 2);

    for (int64_t col = first - 1; col <= first + TileWidth; col++)
    {
        const int64_t s { std::max<int64_t>(0, int64_t(double(col) * key.framesPerPx)) };
        const int64_t e { std::min(data.frames, std::max(s + 1, int64_t(double(col + 1) * key.framesPerPx))) };

        if (col < 0 || s >= e)
            continue;

        float mn, mx;
        data.peak(s, e, mn, mx);
        const float x { float(col - first) + 0.5f };
        top.push_back({ x, mid - std::clamp(mx, -1.f, 1.f) * amp - 0.5f });
        bottom.push_back({ x, mid - std::clamp(mn, -1.f, 1.f) * amp + 0.5f });
    }

    if (top.size() > 1)
    {
        SkPathBuilder path;
        path.moveTo(top.front());

        for (size_t i = 1; i < top.size(); i++)
            path.lineTo(top[i]);

        for (size_t i = bottom.size(); i-- > 0; )
            path.lineTo(bottom[i]);

        path.close();
        SkPaint wave;
        wave.setAntiAlias(true);
        wave.setColor(SK_ColorBLACK);
        c->drawPath(path.detach(), wave);
    }

    return surface->makeImageSnapshot();
}

void WaveCache::trim() noexcept
{
    while (m_bytes > Budget && !m_uses.empty())
    {
        auto it { m_tiles.find(m_uses.back()) };

        if (it != m_tiles.end())
        {
            m_bytes -= Bytes(it->second.image);
            m_tiles.erase(it);
        }

        m_uses.pop_back();
    }
}
