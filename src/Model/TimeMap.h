#ifndef LV_TIMEMAP_H
#define LV_TIMEMAP_H

#include <Audio/Midi.h>
#include <cstdint>
#include <string>
#include <vector>

namespace LV
{

/// A tempo change of the Tempo track (Logic's tempo points): from @p tick on, @p bpm.
struct TempoChange
{
    int64_t tick { 0 };
    double bpm { 120.0 };
    bool operator==(const TempoChange &) const = default;
};

/// A time signature change of the Signature track: from bar @p bar on (from 0: bar 1).
struct SignatureChange
{
    int64_t bar { 0 };
    int num { 4 }, den { 4 };
    bool operator==(const SignatureChange &) const = default;
};

/// A key signature change of the Signature track: from bar @p bar on.
struct KeyChange
{
    int64_t bar { 0 };
    int root { 0 };   ///< 0 C, 1 C♯ … 11 B
    bool minor { false };
    bool operator==(const KeyChange &) const = default;
};

/// A marker of the Marker track (Logic's): a named place, lasting up to the next one (or its own length).
struct Marker
{
    uint64_t id { 0 };
    int64_t tick { 0 };
    int64_t length { 0 };   ///< Ticks; 0: up to the next marker (or 4 bars, the last one)
    std::string name;
    int color { -1 };       ///< Index into the palette, -1: the default (gray)
    bool operator==(const Marker &) const = default;
};

/// An arrangement marker of the Arrangement track (Logic's): a section of the song (Intro,
/// Verse, Chorus…), moved, copied or deleted with everything in it.
struct Section
{
    uint64_t id { 0 };
    int64_t tick { 0 }, length { 0 }; ///< Ticks, whole bars
    std::string name;
    int color { 0 };
    bool selected { false };
    bool operator==(const Section &) const = default;
};

/**
 * @brief The project's time: where each tick (musical time, Ppq per quarter note) is in frames
 *        with its tempo changes, and where each bar starts with its time signature changes.
 *
 * Tempo changes are steps (a tempo holds until the next change). Before tick 0 and bar 1, the
 * first tempo and signature go on backwards.
 */
class TimeMap
{
public:
    TimeMap() noexcept { build(48000, 120.0, {}, 4, 4, {}); }

    /// @p tempos and @p signatures: the changes after the first ones (sorted, as the project keeps them).
    void build(int sampleRate, double tempo, const std::vector<TempoChange> &tempos, int num, int den,
               const std::vector<SignatureChange> &signatures) noexcept;

    /* Tempo */

    double frameAt(double tick) const noexcept;
    double tickAt(double frame) const noexcept;
    double bpmAt(double tick) const noexcept;
    /// Frames per tick at @p tick.
    double framesPerTickAt(double tick) const noexcept;
    bool constantTempo() const noexcept { return m_tempo.size() == 1; }

    /* Bars */

    /// Where bar @p bar (from 0: bar 1) starts, in ticks.
    int64_t barTick(int64_t bar) const noexcept;
    double barFrame(int64_t bar) const noexcept { return frameAt(double(barTick(bar))); }
    /// The bar @p tick is in (from 0; negative before bar 1).
    int64_t barAt(double tick) const noexcept;
    /// The time signature of bar @p bar.
    void signatureOf(int64_t bar, int &num, int &den) const noexcept;
    /// The ticks of a beat and of the whole of bar @p bar.
    int64_t beatTicks(int64_t bar) const noexcept;
    int64_t barTicks(int64_t bar) const noexcept;

    /// @p tick as a bar (from 1), a beat (from 1) and ticks into the beat.
    struct Position { int64_t bar; int beat; double ticks; int num, den; };
    Position positionAt(double tick) const noexcept;

private:
    struct TempoSegment { double tick, frame, fpt; };
    struct SignatureSegment { int64_t bar, tick; int num, den; };
    std::vector<TempoSegment> m_tempo;
    std::vector<SignatureSegment> m_signatures;
    int m_rate { 48000 };
};

}

#endif
