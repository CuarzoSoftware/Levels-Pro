#ifndef LV_RECORDEDAUDIO_H
#define LV_RECORDEDAUDIO_H

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace LV
{

/**
 * @brief Audio being recorded, kept in chunks of a fixed size.
 *
 * It only grows: a chunk is added when the last one is full, and what was recorded is never moved
 * (a growing vector would copy all of it each time it doubles, minutes of audio at once).
 */
class RecordedAudio
{
public:
    static constexpr int64_t DefaultChunk { 1 << 18 }; ///< Frames (about 5 s at 48 kHz, 1 MiB a channel)

    explicit RecordedAudio(int channels = 1, int64_t chunkFrames = DefaultChunk) noexcept :
        m_channels { std::clamp(channels, 1, 2) }, m_chunk { std::max<int64_t>(1, chunkFrames) } {}

    int channels() const noexcept { return m_channels; }
    int64_t frames() const noexcept { return m_frames; }
    int64_t chunkFrames() const noexcept { return m_chunk; }

    /**
     * @brief Room at the end for up to @p n frames, in the last chunk (a new one if it's full).
     *
     * Sets @p out to where each channel's go and returns how many fit: write them, then commit().
     */
    int64_t prepare(int64_t n, float *out[2])
    {
        if (m_frames == int64_t(m_chunks[0].size()) * m_chunk)
            for (int c = 0; c < m_channels; c++)
                m_chunks[c].push_back(std::make_unique_for_overwrite<float[]>(size_t(m_chunk)));

        const int64_t at { m_frames % m_chunk };

        for (int c = 0; c < 2; c++)
            out[c] = c < m_channels ? m_chunks[c].back().get() + at : nullptr;

        return std::min(n, m_chunk - at);
    }

    void commit(int64_t n) noexcept { m_frames += n; }

    /// Channel @p ch's samples from frame @p frame to the end of its chunk (see span()).
    const float *at(int ch, int64_t frame) const noexcept
    {
        return m_chunks[ch < m_channels ? ch : 0][size_t(frame / m_chunk)].get() + frame % m_chunk;
    }

    /// How many frames at() gives from @p frame on, at most @p to - @p frame.
    int64_t span(int64_t frame, int64_t to) const noexcept
    {
        return std::min(to, (frame / m_chunk + 1) * m_chunk) - frame;
    }

    /// Channel @p ch's frames [from, to) in one piece.
    std::vector<float> copy(int ch, int64_t from, int64_t to) const
    {
        from = std::clamp<int64_t>(from, 0, m_frames);
        to = std::clamp(to, from, m_frames);
        std::vector<float> out(size_t(to - from));

        for (int64_t f = from; f < to; )
        {
            const int64_t n { span(f, to) };
            std::memcpy(out.data() + (f - from), at(ch, f), sizeof(float) * size_t(n));
            f += n;
        }

        return out;
    }

private:
    int m_channels;
    int64_t m_chunk;
    int64_t m_frames { 0 };
    std::vector<std::unique_ptr<float[]>> m_chunks[2];
};

}

#endif
