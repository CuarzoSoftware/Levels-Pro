#ifndef LV_FLEX_H
#define LV_FLEX_H

#include <Audio/Source.h>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

/**
 * Flex Time and Flex Pitch (Logic's): the audio of a region played faster or slower between flex
 * markers, and its notes tuned, without changing its file.
 *
 * Everything here is pure DSP (no project, no threads): the analysis of a source (its transients,
 * its pitch and the notes sung or played in it), the warp a region's flex markers make, and the
 * offline rendering of what a region plays with them, by each of Logic's algorithms. The project
 * keeps the results (Model/FlexCache) and the mixer plays them as any other audio.
 */
namespace LV
{

/// Logic's Flex modes (the Track Flex pop-up), in its order. Automatic is a choice of the menu, not a mode.
enum class FlexMode : uint8_t { Off, Slicing, Rhythmic, Monophonic, Polyphonic, Speed, Tempophone, Pitch };
inline constexpr int FlexModeCount { 8 };
inline constexpr const char *FlexModeNames[FlexModeCount] { "Off", "Slicing", "Rhythmic", "Monophonic", "Polyphonic", "Speed (FX)", "Tempophone (FX)", "Flex Pitch" };
inline constexpr const char *FlexModeKeys[FlexModeCount] { "off", "slicing", "rhythmic", "monophonic", "polyphonic", "speed", "tempophone", "pitch" };

/// The parameters of a track's Flex mode (the Track inspector's), each with Logic's default.
struct FlexParams
{
    // Slicing
    bool fillGaps { true };       ///< Gaps after shortened slices go on sounding, fading (Decay)
    float decay { 0.10f };        ///< Seconds: how fast what fills a gap fades (0 … 1)
    float sliceLength { 1.f };    ///< How much of each slice plays (0.1 … 1)

    // Rhythmic
    float loopLength { 0.10f };   ///< Seconds looped at a slice's end to fill a gap (0.01 … 0.5)
    float loopDecay { 0.5f };     ///< How much each repetition of the loop fades (0 … 1)
    float loopOffset { 0.f };     ///< Seconds the loop is moved left (0 … 0.1)

    // Monophonic (and Polyphonic in older Logics): the transients aren't stretched
    bool percussive { true };

    // Polyphonic: more transients are kept (detected with a lower threshold)
    bool complex { false };

    // Tempophone
    float grainSize { 0.05f };    ///< Seconds (0.01 … 0.25)
    float crossfade { 0.5f };     ///< Of the grain's length (0: hard cuts … 1)

    // Flex Pitch
    float formantTrack { 1.f };   ///< How much the formants are kept where they are (0: they move with the pitch … 1)
    float formantShift { 0.f };   ///< Semitones every formant is moved (-12 … 12)

    bool operator==(const FlexParams &) const = default;
};

/**
 * @brief A flex marker: frame @p src of the region's source plays at frame @p dst of its content
 *        (from the content's start: position minus offset). Between two markers the audio is
 *        stretched or squeezed in proportion.
 *
 * Anchors are the markers the region's edges were when the first marker was made (Logic's: a
 * marker moved stretches the audio up to the previous one, or the region's start). They aren't
 * drawn nor moved.
 */
struct FlexMarker
{
    int64_t src { 0 }, dst { 0 };
    bool anchor { false };
    bool operator==(const FlexMarker &) const = default;
};

/// A point of a warp: output frame @p o plays source frame @p s.
struct WarpPoint
{
    double o { 0.0 }, s { 0.0 };
    bool operator==(const WarpPoint &) const = default;
};

/**
 * @brief Where each frame of a region's content comes from in its source: a piecewise linear map
 *        through its points (sorted, both coordinates rising), at speed 1 before the first and
 *        after the last.
 */
class Warp
{
public:
    Warp() = default;
    explicit Warp(std::vector<WarpPoint> points);

    /// The source frame played at output frame @p o.
    double src(double o) const noexcept;
    /// Where source frame @p s plays.
    double dst(double s) const noexcept;
    /// Output frames per source frame at @p o (1: as recorded; over 1: stretched, slower).
    double ratio(double o) const noexcept;
    /// Every frame plays where it was recorded.
    bool identity() const noexcept;
    const std::vector<WarpPoint> &points() const noexcept { return m_points; }

private:
    std::vector<WarpPoint> m_points;
};

/* ------------------------------------------ Analysis ------------------------------------------ */

/// A transient (an attack): where it starts and how strong it is (0 … 1, the strongest 1).
struct Transient
{
    int64_t frame { 0 };
    float strength { 0.f };
};

/// The transients of @p source, sorted (Logic's transient markers). Slow: meant for a worker.
std::vector<Transient> DetectTransients(const Source &source, const std::atomic<bool> *cancel = nullptr);

/// The strength a transient needs to count (Polyphonic's Complex counts weaker ones).
inline constexpr float TransientThreshold { 0.18f }, ComplexThreshold { 0.06f };

/// A note found in a source's pitch: from @p start to @p end (frames), around @p pitch (MIDI,
/// with cents: 60.25 is C3 and a quarter).
struct DetectedNote
{
    int64_t start { 0 }, end { 0 };
    float pitch { 60.f };
    float level { 0.f }; ///< Its loudness (linear RMS)
};

/// The pitch of a source over time (Flex Pitch): a value every @p hop frames.
struct PitchTrack
{
    int hop { 480 };
    std::vector<float> pitch;   ///< MIDI with cents; 0: no pitch there (unvoiced, silent)
    std::vector<float> level;   ///< Linear RMS of each hop
    std::vector<DetectedNote> notes;
    float voiced { 0.f };       ///< How much of what's heard has a clear pitch (0 … 1): Automatic's choice
    float clarity { 0.f };      ///< How clear that pitch is where there's one (0 … 1)

    /// The pitch at frame @p f (interpolated; 0 if unvoiced).
    float at(double f) const noexcept;
};

/// The pitch of @p source (YIN, on its mono sum) and its notes. Slow: meant for a worker.
PitchTrack TrackPitch(const Source &source, const std::atomic<bool> *cancel = nullptr);

/// What Logic's Flex Time - Automatic picks for this audio: Monophonic, Slicing or Polyphonic.
FlexMode AutomaticFlexMode(const PitchTrack &pitch, const std::vector<Transient> &transients, int64_t frames, int rate) noexcept;

/* ------------------------------------------ Smart Tempo ---------------------------------------- */

/// What Logic's Smart Tempo finds in audio: a steady tempo and where its bars start.
struct TempoAnalysis
{
    double bpm { 0.0 };       ///< 0: no steady beat in it (speech, a pad…)
    int64_t downbeat { 0 };   ///< The first frame where a bar starts
    float confidence { 0.f }; ///< How clear the beat is (0 … 1)
};

/**
 * @brief The tempo of @p source (60 … 200 BPM, a hundredth of a beat per minute) and its first
 *        downbeat (bars of @p beatsPerBar). Slow: meant for a worker.
 */
TempoAnalysis DetectTempo(const Source &source, int beatsPerBar = 4, const std::atomic<bool> *cancel = nullptr);

/* ------------------------------------------ Flex Pitch ----------------------------------------- */

/**
 * @brief A note of a region in Flex Pitch: a detected one as edited (Logic's hotspots). Times in
 *        source frames.
 */
struct FlexNote
{
    int64_t start { 0 }, end { 0 };
    float detected { 60.f };   ///< Its pitch as sung (MIDI with cents)
    float pitch { 60.f };      ///< Where it's moved to (Logic's notes are dragged by semitones)
    float fine { 0.f };        ///< Cents added (lower middle hotspot)
    float driftStart { 1.f };  ///< How much of the pitch's drift at its start is kept (upper left; 0: none)
    float driftEnd { 1.f };    ///< … at its end (upper right)
    float vibrato { 1.f };     ///< How much of its vibrato is kept (upper middle; 2: twice as wide)
    float gainDb { 0.f };      ///< Lower left (-30 … 30)
    float formant { 0.f };     ///< Semitones its formants move (lower right)
    bool selected { false };

    bool operator==(const FlexNote &o) const noexcept
    {
        return start == o.start && end == o.end && detected == o.detected && pitch == o.pitch && fine == o.fine &&
               driftStart == o.driftStart && driftEnd == o.driftEnd && vibrato == o.vibrato && gainDb == o.gainDb && formant == o.formant;
    }

    /// Unchanged from how it was sung.
    bool neutral() const noexcept
    {
        return pitch == detected && fine == 0.f && driftStart == 1.f && driftEnd == 1.f && vibrato == 1.f && gainDb == 0.f && formant == 0.f;
    }
};

/// Logic's Scale Quantize scales (intervals from the key's root, in semitones).
struct Scale
{
    const char *name;
    std::vector<int> steps;
};

const std::vector<Scale> &Scales() noexcept;

/// The nearest pitch to @p pitch on the scale @p scale (index into Scales(), 0: chromatic) of key @p root (0 C … 11 B).
float ScalePitch(float pitch, int scale, int root) noexcept;

/* ------------------------------------------ Rendering ------------------------------------------ */

/// What a region plays with Flex: its source through its warp and the track's mode.
struct FlexJob
{
    std::shared_ptr<const Source> source;
    FlexMode mode { FlexMode::Off };
    FlexParams params;
    Warp warp;
    std::vector<int64_t> transients;    ///< Slicing, Rhythmic: where slices start; the others: what isn't stretched (Percussive)
    const PitchTrack *pitch { nullptr }; ///< Flex Pitch: the source's pitch (kept alive by whoever runs the job)
    std::shared_ptr<const PitchTrack> pitchOwner;
    std::vector<FlexNote> notes;        ///< Flex Pitch: the notes as they're to sound (correction applied)
    int64_t from { 0 }, to { 0 };       ///< The output frames to render (from the region's content start)
};

/// Renders @p job: (to - from) frames, as many channels as the source. Slow: meant for a worker.
std::vector<std::vector<float>> RenderFlex(const FlexJob &job, const std::atomic<bool> *cancel = nullptr);

/// A hash of what a job renders (to know if it's been rendered already).
uint64_t FlexJobKey(const FlexJob &job) noexcept;

}

#endif
