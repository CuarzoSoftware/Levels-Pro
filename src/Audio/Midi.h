#ifndef LV_MIDI_H
#define LV_MIDI_H

#include <cstdint>
#include <string>

namespace LV
{

/// Ticks per quarter note: where MIDI notes are placed (like Logic's 960 per quarter).
inline constexpr int64_t Ppq { 960 };

/**
 * @brief A note of a MIDI region. Its time is musical (ticks from the start of the region's
 *        content), so it follows tempo changes.
 */
struct Note
{
    int64_t start { 0 };       ///< Ticks from the region's content start
    int64_t length { Ppq / 4 };
    uint8_t pitch { 60 };      ///< MIDI key: 60 is C3 (Logic's middle C)
    uint8_t velocity { 100 };  ///< 1 … 127
    bool selected { false };
    bool fill { false };        ///< A Drummer region's: part of a fill (drawn so)

    /* Matching the groove track: edited by hand where the groove plays it (the Piano Roll with
       Flex shown), from there. Its own start and length stay as they were: the original. */
    int64_t grooveShift { 0 };  ///< Ticks after where the groove puts it
    int64_t grooveExtend { 0 }; ///< Ticks longer than its own length

    int64_t end() const noexcept { return start + length; }
};

/// What a MIDI recording over MIDI regions already on its track does (Logic's Record › Overlapping
/// MIDI Recordings, plus its Replace mode).
enum class MidiOverlap : uint8_t
{
    Merge,               ///< Its notes join theirs, in one region (e.g. the bass, then the chords)
    CreateTracks,        ///< On a new track below (the same instrument and plug-ins)
    CreateTracksAndMute, ///< On a new track below, and the regions it was recorded over muted
    Replace              ///< What it covers is cut away
};

/// A note starting or stopping, @p offset frames into the block being rendered.
struct NoteEvent
{
    int offset { 0 };
    uint8_t key { 0 };
    uint8_t velocity { 0 }; ///< 0: note off
};

/// "C3", "F#4"… Logic's names: middle C (60) is C3, the lowest key (0) C-2.
inline std::string NoteName(int pitch)
{
    static const char *Names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    if (pitch < 0 || pitch > 127)
        return {};
    return std::string(Names[pitch % 12]) + std::to_string(pitch / 12 - 2);
}

/// Whether the key is a black one.
inline bool BlackKey(int pitch) noexcept
{
    const int k { ((pitch % 12) + 12) % 12 };
    return k == 1 || k == 3 || k == 6 || k == 8 || k == 10;
}

}

#endif
