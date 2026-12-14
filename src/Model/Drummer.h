#ifndef LV_DRUMMER_H
#define LV_DRUMMER_H

#include <Audio/Midi.h>
#include <cstdint>
#include <string>
#include <vector>

namespace LV
{

/*
 * Drummer, like Logic's: a Drummer track has a drummer (its genre, how they play), and its yellow
 * Drummer regions hold, instead of notes, how the drummer plays there (a preset and the Drummer
 * Editor's settings: the XY pad, the kit pieces, fills, swing, the details). Their notes are
 * generated from those, again whenever they change (GenerateDrummer()), and played as any MIDI
 * region's.
 *
 * The notes are for a General MIDI kit (AudioBox Drums' map): 36 kick, 38 snare, 37 side stick,
 * 42/44/46 hi-hat closed/pedal/open, 51 ride, 53 bell, 49/57 crashes, 48/45/43 toms, and brushes
 * (71 snare, 69 swirl, 64 hi-hat, 67 ride).
 */

/// The kit pieces of the Drummer Editor's kit, each with its own pattern (and mute).
enum class KitPiece : uint8_t { HiHat, Ride, KickSnare, Toms, Cymbals, Count };

/// How many patterns a kit piece's slider has.
int KitPiecePatterns(KitPiece piece) noexcept;
const char *KitPieceName(KitPiece piece) noexcept;

/// What a Drummer region plays like: the Drummer Editor's settings (region based, like Logic's).
struct DrummerParams
{
    std::string preset;        ///< The preset they came from ("Verse"), empty: changed since
    float complexity { 0.4f }; ///< The XY pad: simple (0) … complex (1)
    float loudness { 0.5f };   ///< Soft (0) … loud (1)

    /// The kit pieces: on, and which of their patterns (KitPiecePatterns()).
    bool pieceOn[int(KitPiece::Count)] { true, false, true, true, true };
    int pattern[int(KitPiece::Count)] { 2, 1, 2, 0, 1 };

    float fills { 0.4f };      ///< How many fills and how long
    bool fillsLocked { false };///< Presets and drummers don't change the fills
    float swing { 0.f };       ///< 0 straight … 1 full shuffle (triplets)
    bool swing16 { false };    ///< Swing the 16ths (else the 8ths)
    bool swingLocked { false };

    /* Details */
    float feel { 0.f };        ///< Pull (-1, behind the beat) … push (1, ahead of it)
    float ghostNotes { 0.5f }; ///< How loud the soft notes between the hits are
    float hiHatOpen { 0.4f };  ///< Closed (0) … open (1)
    bool halfTime { false };
    uint32_t seed { 1 };       ///< Another take of the same settings (Regenerate)

    bool operator==(const DrummerParams&) const = default;
};

/// A drummer: their name, genre, how they play, and their presets (region settings).
struct DrummerInfo
{
    std::string id, name, genre, kit;
    std::string description;   ///< Their style, as the editor's card says it
    int tempo { 120 };         ///< The tempo they like (half time when the song's is twice)
    bool brushes { false };    ///< Plays with brushes
    int style { 0 };           ///< Their vocabulary (DrumStyle in Drummer.cpp)
    std::vector<std::pair<std::string, DrummerParams>> presets; ///< The first is the default
};

/// Every drummer, by genre (Rock, Alternative, Songwriter, R&B, Jazz, Latin).
const std::vector<DrummerInfo> &Drummers();

/// The genres, in the order the editor lists them.
std::vector<std::string> DrummerGenres();

/// The drummer with this id (null if none).
const DrummerInfo *FindDrummer(const std::string &id) noexcept;

/// The drummer a new Drummer track gets.
const DrummerInfo &DefaultDrummer() noexcept;

/**
 * @brief The notes a Drummer region plays.
 *
 * @param startTick  Where the region's content starts, in ticks from the bar it starts in (0: on
 *                   a downbeat), so the drummer counts bars as the song does.
 * @param length     The region's length in ticks.
 * @param sigNum, sigDen  The time signature.
 * @param salt       Mixed into the randomness (the region's id), so regions with the same
 *                   settings don't play exactly alike.
 *
 * Notes are in ticks from the region's content start, sorted. The same arguments always give the
 * same notes.
 */
std::vector<Note> GenerateDrummer(const DrummerInfo &drummer, const DrummerParams &params, int64_t startTick, int64_t length,
                                  int sigNum, int sigDen, uint64_t salt = 0);

/// The kit piece a note of a Drummer region belongs to (for drawing it in its row), by its pitch.
KitPiece PieceOfNote(uint8_t pitch) noexcept;

/// Whether a note of a generated region is part of a fill (GenerateDrummer() marks them).
inline bool IsFillNote(const Note &n) noexcept { return n.fill; }

class Json;

/// A Drummer region's settings as JSON (project files, presets), and back (missing: the defaults).
Json DrummerParamsToJson(const DrummerParams &params);
DrummerParams DrummerFromJson(const Json &json);

}

#endif
