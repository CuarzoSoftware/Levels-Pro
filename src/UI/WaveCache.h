#ifndef LV_WAVECACHE_H
#define LV_WAVECACHE_H

#include <CZ/skia/core/SkCanvas.h>
#include <CZ/skia/core/SkImage.h>
#include <cstdint>
#include <list>
#include <memory>
#include <unordered_map>

namespace LV
{

class Source;

/**
 * @brief Waveforms drawn once and reused while scrolling and redrawing.
 *
 * A source's waveform at a zoom and a height is cut into tiles of TileWidth screen pixels, each
 * kept as an alpha-only image: drawn in any color (regions, muted, selected, takes) and reused by
 * every region on the source (a looped region's repetitions, the tracks sharing a recording, take
 * lanes and comps). Only zooming or a new height draws new tiles. The least recently used ones are
 * dropped past a budget.
 *
 * What's being recorded is drawn the same way: as it grows only its last tile is drawn again (when
 * it has new columns), so the cost doesn't grow with the recording.
 */
class WaveCache
{
public:
    /// What a waveform is drawn from: an audio file, or audio being recorded (it may only grow).
    class Data
    {
    public:
        virtual ~Data() = default;
        /// Who it is and keeps it alive (tiles are kept by it, dropped when it's gone).
        std::shared_ptr<const void> owner;
        int64_t frames { 0 };
        /// The lowest and highest sample in [start, end) (frames).
        virtual void peak(int64_t start, int64_t end, float &min, float &max) const noexcept = 0;
    };

    static constexpr int TileWidth { 256 };            ///< Pixels
    static constexpr size_t Budget { 64 << 20 };       ///< Bytes of tiles kept

    /**
     * @brief Draws frames [from, to) of @p source between @p top and @p bottom (points).
     *
     * @param originX Where the source's frame 0 is (points): its frames go rightward from there
     *        or, @p mirrored (a reversed region), leftward.
     * @param framesPerPoint The zoom.
     */
    void draw(SkCanvas &c, const std::shared_ptr<const Source> &source, double originX, bool mirrored,
              int64_t from, int64_t to, float top, float bottom, SkColor color, double framesPerPoint);

    /// The same from any Data.
    void draw(SkCanvas &c, const Data &data, double originX, bool mirrored,
              int64_t from, int64_t to, float top, float bottom, SkColor color, double framesPerPoint);

    /// After each frame drawn: drops tiles past the budget, the least recently used first.
    void trim() noexcept;

    /// How many tiles were drawn since it was made (tests).
    uint64_t tilesDrawn() const noexcept { return m_tilesDrawn; }

private:
    struct Key
    {
        const void *owner;
        double framesPerPx;
        int height;
        float amp;
        int64_t tile;
        bool operator==(const Key &) const noexcept = default;
    };

    struct KeyHash
    {
        size_t operator()(const Key &k) const noexcept;
    };

    struct Entry
    {
        std::weak_ptr<const void> owner; ///< Expired: the address may be another's now
        sk_sp<SkImage> image;
        int64_t frames;                  ///< The data's when it was drawn
        std::list<Key>::iterator use;
    };

    sk_sp<SkImage> tile(const Data &data, const Key &key);
    sk_sp<SkImage> render(const Data &data, const Key &key) const;
    static size_t Bytes(const sk_sp<SkImage> &image) noexcept;

    std::unordered_map<Key, Entry, KeyHash> m_tiles;
    std::list<Key> m_uses; ///< Most recently used first
    size_t m_bytes { 0 };
    uint64_t m_tilesDrawn { 0 };
};

}

#endif
