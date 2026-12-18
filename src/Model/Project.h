#ifndef LV_PROJECT_H
#define LV_PROJECT_H

#include <Audio/Engine.h>
#include <Audio/Flex.h>
#include <Audio/Source.h>
#include <Core/Json.h>
#include <Model/Drummer.h>
#include <Model/FlexCache.h>
#include <Model/TimeMap.h>
#include <CZ/Core/CZObject.h>
#include <CZ/Core/CZSignal.h>
#include <filesystem>
#include <algorithm>
#include <cstdint>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace LV
{

struct MidiFileData;

inline constexpr float DefaultTrackHeight { 64.f }, MinTrackHeight { 48.f }, MaxTrackHeight { 400.f };
inline constexpr float AutoLaneMinHeight { 86.f }; ///< Lanes while automation is shown (their headers have one more row)

/// A grid of the Region inspector's Quantize menu (Logic's): a step in ticks, and a second one
/// for the mixed grids ("1/16 & 1/24": the nearest point of either). Ticks 0: Off.
struct QuantizeGrid
{
    const char *name;
    int64_t ticks, alt;
};

inline constexpr QuantizeGrid QuantizeGrids[] {
    { "Off", 0, 0 },
    { "1/1 Note", Ppq * 4, 0 }, { "1/2 Note", Ppq * 2, 0 }, { "1/4 Note", Ppq, 0 }, { "1/8 Note", Ppq / 2, 0 },
    { "1/16 Note", Ppq / 4, 0 }, { "1/32 Note", Ppq / 8, 0 }, { "1/64 Note", Ppq / 16, 0 },
    { "1/3 Note", Ppq * 4 / 3, 0 }, { "1/6 Note", Ppq * 2 / 3, 0 }, { "1/12 Note", Ppq / 3, 0 },
    { "1/24 Note", Ppq / 6, 0 }, { "1/48 Note", Ppq / 12, 0 }, { "1/96 Note", Ppq / 24, 0 },
    { "1/8 & 1/12", Ppq / 2, Ppq / 3 }, { "1/16 & 1/12", Ppq / 4, Ppq / 3 }, { "1/16 & 1/24", Ppq / 4, Ppq / 6 },
};
inline constexpr int QuantizeGridCount { int(std::size(QuantizeGrids)) };

/// The Dynamics menu: how much the differences in velocity grow (Fixed: every note at 64).
inline constexpr const char *DynamicsNames[] { "Fixed", "25%", "50%", "75%", "88%", "100%", "113%", "125%", "150%", "175%", "200%", "300%", "400%" };
inline constexpr float DynamicsValues[] { 0.f, .25f, .5f, .75f, .875f, 1.f, 1.125f, 1.25f, 1.5f, 1.75f, 2.f, 3.f, 4.f };
inline constexpr int DynamicsDefault { 5 };

/// The Gate Time menu: how long notes last (Fix: very short, Legato: up to the next one).
inline constexpr const char *GateNames[] { "Fix", "25%", "50%", "75%", "88%", "100%", "113%", "125%", "150%", "175%", "200%", "Legato" };
inline constexpr float GateValues[] { 0.f, .25f, .5f, .75f, .875f, 1.f, 1.125f, 1.25f, 1.5f, 1.75f, 2.f, -1.f };
inline constexpr int GateDefault { 5 };

/// What a region's fade-out does (Logic's Type): a fade-out, or a crossfade with the region right after it.
enum class FadeType : uint8_t { Out, Crossfade, EqualPower, SCurve };

/**
 * @brief A take of a take folder (Logic's): one recording over the same part of a track, a piece
 *        of a Source. Times in frames, @p start from the start of the folder's content (its
 *        position minus its offset), so the takes move and are trimmed with their folder.
 */
struct Take
{
    uint64_t id { 0 };
    std::string name;                     ///< "Take 1", "Take 2"… in the order they were recorded
    std::shared_ptr<const Source> source;
    int64_t start { 0 };                  ///< From the folder's content start
    int64_t offset { 0 };                 ///< Into the source
    int64_t length { 0 };

    int64_t end() const noexcept { return start + length; }
    bool operator==(const Take &) const = default;
};

/// A piece of a comp: from @p start to @p end (from the folder's content start) it plays @p take.
struct CompSection
{
    uint64_t take { 0 };
    int64_t start { 0 }, end { 0 };
    bool operator==(const CompSection &) const = default;
};

/// A comp (Logic's composite take): the best pieces of the takes, one after another. Sorted, not overlapping.
struct Comp
{
    std::string name;                  ///< "Comp A", "Comp B"…
    std::vector<CompSection> sections;
    bool operator==(const Comp &) const = default;
};

/**
 * @brief A region: a piece of a Source on an audio track, or notes on a software instrument track
 *        (a MIDI region), or a take folder: the takes recorded over each other on an audio track,
 *        and what plays of them (a comp, or a whole take). Times in frames at the project's rate.
 *
 * A MIDI region plays its content (its notes, placed in ticks from the content's start) from
 * @p offset on, like an audio region plays its source: trimming its start hides notes instead of
 * moving them.
 */
/// Smart Tempo's project tempo mode (Logic's, in the LCD by the tempo): what a recording or an
/// imported audio file does to the project's tempo.
enum class TempoMode : uint8_t
{
    Keep,  ///< Nothing: the project keeps its tempo
    Adapt, ///< The project takes the audio's tempo (its first downbeat on a bar)
    Auto   ///< Adapt while the project has nothing else to keep in time with, else Keep
};

/// Flex & Follow (Logic's Region inspector): how an audio region follows the project's tempo,
/// stretched by Flex from its own (Smart Tempo's).
enum class FlexFollow : uint8_t
{
    Off,   ///< It plays at its own speed wherever the tempo is
    On,    ///< Stretched as a whole to the project's tempo (and moved with it, like MIDI)
    Bars,  ///< … and each of its downbeats on the project's bars
    Beats  ///< … and each of its beats on the project's beats
};

inline constexpr const char *FlexFollowNames[] { "Off", "On", "Bars", "Beats" };

struct Region
{
    uint64_t id { 0 };
    std::shared_ptr<const Source> source; ///< Null in MIDI regions
    bool midi { false };
    std::vector<Note> notes;              ///< MIDI regions: sorted by start
    std::string name;
    int64_t position { 0 }; ///< Where it starts on the timeline
    int64_t offset { 0 };   ///< Where it starts inside the source
    int64_t length { 0 };
    float gainDb { 0.f };
    bool selected { false };
    bool loop { false };    ///< Repeats until the next region of its track, or the project's end
    int64_t loopSpan { 0 }; ///< Looped by hand: how far from its start it repeats (0: as far as it can)

    /* The Region inspector's parameters: how it plays (its content stays as it is) */
    bool muted { false };   ///< Silent (the Mute tool, ⌃M)
    bool locked { false };  ///< Lock Time Position: it can't be moved
    int color { -1 };       ///< Its own color (index into the palette), -1: its track's
    int64_t delay { 0 };    ///< Plays this many ticks later (earlier if negative)

    // MIDI regions
    bool drummer { false };         ///< A Drummer region (yellow): its notes are generated from drummerParams
    DrummerParams drummerParams;
    uint64_t drummerKey { 0 };      ///< What its notes were generated from (Project::syncDrummers())
    int transpose { 0 };    ///< Semitones
    int velocity { 0 };     ///< Added to every note's velocity (-99 … 99)
    int dynamics { DynamicsDefault }; ///< Index into DynamicsValues
    int gate { GateDefault };         ///< Index into GateValues
    int quantize { 0 };     ///< Index into QuantizeGrids
    int qSwing { 50 };      ///< Percent: every second grid point later (over 50) or earlier
    int qStrength { 100 };  ///< Percent of the way to the grid
    int64_t qRange { 0 };   ///< Ticks: positive, only notes farther than it are moved; negative, only nearer ones
    int64_t qFlam { 0 };    ///< Ticks between the notes of a chord (up: positive, down: negative)

    // Audio regions
    int64_t fadeIn { 0 }, fadeOut { 0 }; ///< Frames
    int fadeInCurve { 0 }, fadeOutCurve { 0 }; ///< -99 … 99: concave … convex
    FadeType fadeOutType { FadeType::Out };
    bool reverse { false };

    /* Flex (audio regions on tracks with Flex on, see Audio/Flex.h): how its audio is stretched
       and tuned, without changing its file */
    bool flex { true };                   ///< The Region inspector's Flex: off, it plays as recorded (its markers are kept)
    std::vector<FlexMarker> flexMarkers;  ///< Sorted, in its content's frames (they move and are trimmed with it)
    std::vector<FlexNote> pitchNotes;     ///< Flex Pitch: its notes as edited (empty: as detected, unedited)
    int pitchCorrection { 0 };            ///< Flex Pitch: percent of the way each note is pulled to the scale
    int scaleQuantize { 0 };              ///< Flex Pitch: the scale notes are pulled to (index into Scales(): 0 chromatic)
    int scaleRoot { 0 };                  ///< … and its key (0 C … 11 B)

    /* Smart Tempo (audio regions) */
    double tempo { 0.0 };                 ///< Its audio's tempo as set by hand (BPM; 0: as Smart Tempo finds it)
    int64_t downbeat { -1 };              ///< Where a bar of its audio starts as set by hand (source frames; -1: as found)
    FlexFollow follow { FlexFollow::Off };///< Flex & Follow (on a track with Flex)

    /// Frames its content moved at its end: its last flex marker's shift (its content is that much longer).
    int64_t flexShift() const noexcept { return flexMarkers.empty() ? 0 : flexMarkers.back().dst - flexMarkers.back().src; }

    /* Take folders (Logic's): audio regions with takes and no source of their own. What they play
       is the active comp's sections, or the whole active take. Never looped nor reversed */
    std::vector<Take> takes;  ///< In the order they were recorded (the Tracks area shows the newest on top)
    std::vector<Comp> comps;
    int activeComp { -1 };    ///< The comp playing (into comps), -1: the active take
    uint64_t activeTake { 0 };
    bool takesOpen { false }; ///< Its take lanes shown below it

    int64_t end() const noexcept { return position + length; }

    bool takeFolder() const noexcept { return !takes.empty(); }
    const Take *take(uint64_t takeId) const noexcept
    {
        for (const Take &t : takes)
            if (t.id == takeId)
                return &t;

        return nullptr;
    }

    /// What plays (take folders): the active comp's sections, or the whole active take. From the content's start.
    std::vector<CompSection> playedSections() const
    {
        if (activeComp >= 0 && activeComp < int(comps.size()))
            return comps[size_t(activeComp)].sections;

        if (const Take *t { take(activeTake) })
            return { { t->id, t->start, t->end() } };

        return {};
    }

    /// How far its content goes, from its content's start: its source's frames, or where its last take ends.
    /// Following the tempo (Flex & Follow): as far as it can be stretched (it's silent past its audio).
    int64_t contentLength() const noexcept
    {
        if (source && follow != FlexFollow::Off)
            return source->frames * 4;

        if (source)
            return source->frames + std::max<int64_t>(0, flexShift());

        int64_t end { 0 };

        for (const Take &t : takes)
            end = std::max(end, t.end());

        return end;
    }

    /// The name shown: a take folder's with what plays ("Audio 1: Comp A").
    std::string shownName() const
    {
        if (!takeFolder())
            return name;

        if (activeComp >= 0 && activeComp < int(comps.size()))
            return name + ": " + comps[size_t(activeComp)].name;

        const Take *t { take(activeTake) };
        return t ? name + ": " + t->name : name;
    }
};

/// A plug-in inserted on a channel.
struct PluginSlot
{
    uint64_t id { 0 };
    std::string clapId, path, name; ///< What to load, and what to call it if it can't be
    bool bypass { false };
    std::vector<uint8_t> state;     ///< As read from a project file, until the plug-in is loaded (and kept if it can't be)
    std::shared_ptr<PluginInstance> instance; ///< Null if the plug-in is missing
};

/// What plays a software instrument track: a built-in instrument (with the patch it started
/// from) or a CLAP one.
struct InstrumentSlot
{
    Instrument::Type type { Instrument::Type::Synth };
    std::string clapId, path;     ///< CLAP instruments
    std::string name;             ///< What it's called ("Levels Synth", the plug-in's name)
    std::string patch;            ///< Built-in ones: the patch chosen last ("Electric Piano")
    std::vector<uint8_t> state;   ///< As read from a project file, until it's loaded (and kept if it can't be)
    std::shared_ptr<Instrument> instance; ///< Null: no instrument (or a missing plug-in)
};

/// A send: a copy of a channel's audio to a bus, at its own level (like Logic's Sends).
struct Send
{
    uint64_t id { 0 };
    int bus { 0 };
    float levelDb { 0.f };
    SendMode mode { SendMode::PostPan };
    bool bypass { false };
    std::shared_ptr<SendParams> params { std::make_shared<SendParams>() };
};

/**
 * @brief A channel: an audio track (a lane of regions in the Tracks area), a software instrument
 *        track (a lane of MIDI regions, played by its instrument) or an aux (a channel of the
 *        Mixer playing a bus, like Logic's).
 */
struct Track
{
    /// Folder: the main track of a folder stack (no regions, no audio: its controls are a VCA).
    enum class Kind : uint8_t { Audio, Aux, Instrument, Folder };

    uint64_t id { 0 };
    Kind kind { Kind::Audio };
    std::string name;
    bool stereo { false };            ///< Its format (input slot's button): mono or stereo
    Route input { Route::Device, 0 }; ///< Audio tracks: what they record. Auxes: the bus they play
    Route output { Route::Master, 0 };
    int color { 0 };        ///< Index into the track color palette
    std::string icon;       ///< Its icon's name (see TrackIcon::Names), empty: the one of its kind
    float gainDb { 0.f };   ///< MinGainDb … MaxGainDb
    float pan { 0.f };      ///< -1 … 1
    bool mute { false }, solo { false };
    bool recordEnabled { false };   ///< Armed (R): Record records their input (audio tracks) or what MIDI keyboards play (instrument tracks)
    bool inputMonitoring { false }; ///< Their input is heard (I): MIDI keyboards play instrument tracks with it even if they aren't selected
    float height { DefaultTrackHeight }; ///< Of its lane in the Tracks area, in points
    std::vector<int> groups;    ///< The Mixer groups it's in (their ids)
    uint64_t stack { 0 };       ///< A subtrack of a track stack: its main track (right above its subtracks)
    bool stackOpen { true };    ///< A stack's main track: its subtracks are shown
    bool sum { false };         ///< An aux among the tracks: a summing stack's main track (else an aux track, e.g. a multi-output instrument's)
    /// Multi-output instruments: the bus each output past the first goes to (its aux plays it), -1 for none.
    std::vector<int> portBuses;
    std::string drummer;        ///< A Drummer track: its drummer's id (Drummers()); its regions are Drummer regions
    bool flexOn { false };      ///< Audio tracks: the Track Flex button (Flex Time or Flex Pitch on, with flexMode)
    FlexMode flexMode { FlexMode::Off }; ///< Its Flex mode (Off: none chosen yet)
    FlexParams flexParams;      ///< The mode's parameters (the Track inspector's)
    bool groove { false };      ///< The groove track (one at most): the tracks matching it play with its timing
    bool matchGroove { false }; ///< It plays with the groove track's timing: its MIDI regions' notes, or with Flex its audio's transients
    std::vector<Region> regions; ///< Sorted by position
    std::vector<PluginSlot> plugins; ///< Inserts, in the order the audio goes through them
    std::vector<Send> sends;
    InstrumentSlot instrument; ///< Software instrument tracks
    std::shared_ptr<ChannelParams> params { std::make_shared<ChannelParams>() };

    /* Automation (see Automation.h) */
    AutoMode autoMode { AutoMode::Read };
    std::vector<AutoLane> automation; ///< Its lanes (those with points, and those shown)
    AutoTarget autoShown;             ///< What its track lane shows while automation is shown (Volume)
    std::vector<AutoTarget> autoSubLanes; ///< More lanes shown below it (its disclosure triangle open)
    bool autoSubLanesOpen { false };
    bool autoDisplayOff { false };    ///< Its lane shows no automation (Display Off)

    std::string notes; ///< Its Note Pad (Logic's track notes). Not part of the undo history

    AutoLane *lane(const AutoTarget &target) noexcept;
    const AutoLane *lane(const AutoTarget &target) const noexcept { return const_cast<Track*>(this)->lane(target); }

    /// Whether it has points of automation for @p target.
    bool automates(const AutoTarget &target) const noexcept { const AutoLane *l { lane(target) }; return l && !l->points.empty(); }

    Region *region(uint64_t regionId) noexcept;
    bool aux() const noexcept { return kind == Kind::Aux; }
    bool instrumentTrack() const noexcept { return kind == Kind::Instrument; }
    bool folder() const noexcept { return kind == Kind::Folder; }

    /// Audio tracks with an input and software instrument tracks: they can record (and show R and I).
    bool canRecord() const noexcept { return recordsAudio() || kind == Kind::Instrument; }

    /// Audio tracks with an input: they record the audio interface.
    bool recordsAudio() const noexcept { return kind == Kind::Audio && input.kind == Route::Device; }

    /// Its audio is flexed: an audio track with its Flex button on and a mode.
    bool flexActive() const noexcept { return kind == Kind::Audio && flexOn && flexMode != FlexMode::Off; }

    /// Whether a region can go on it: audio ones on audio tracks, MIDI ones on instrument tracks.
    bool takes(const Region &r) const noexcept { return kind == Kind::Instrument ? r.midi : kind == Kind::Audio && !r.midi; }
};

/**
 * @brief A Mixer group (Logic's): changing one of its channels changes the others (each keeping
 *        its difference: volume and pan move by as much). Its settings say what's linked.
 */
struct Group
{
    int id { 1 };               ///< 1 … 64: "Group 1"
    std::string name;
    bool on { true };
    bool editing { true };      ///< Editing (Selection): a region selected selects theirs in the same range
    bool automation { true };   ///< Automation Mode
    bool volume { true }, mute { true }, pan { false }, solo { true }, record { false };
    bool sends { false };       ///< Send levels, send by send
    bool operator==(const Group &) const = default;
};

/**
 * @brief A screenset (Logic's): a layout of the main window, recalled with the number keys 1 … 9.
 *        Changes to the layout go into the screenset shown, unless it's locked.
 */
struct Screenset
{
    std::string name;
    bool locked { false };
    bool library { false }, inspector { true }, quickHelp { false }, toolbar { false }, notePad { false };
    enum class Pane : uint8_t { None, Mixer, Editor };
    Pane pane { Pane::None }; ///< Below the Tracks area
    float paneHeight { 0.f }; ///< Its height (0: as it is)
    double pxPerSecond { 0.0 }; ///< The Tracks area's zoom (0: as it is)
    bool operator==(const Screenset &) const = default;
};

/// Logic's Varispeed: the whole project played faster or slower (−50 % … +100 %).
struct Varispeed
{
    enum class Mode : uint8_t
    {
        SpeedOnly, ///< The tempo changes, not the pitch (the output is pitched back)
        Tape,      ///< Varispeed (Speed and Pitch): like a tape, everything higher when faster
        TapeMidi   ///< Varispeed and MIDI: the same (software instruments go along with it here too)
    };

    bool on { false };
    float percent { 0.f }; ///< −50 … 100: how much faster
    Mode mode { Mode::SpeedOnly };

    /// Timeline frames played per frame heard.
    double rate() const noexcept { return on ? 1.0 + double(percent) / 100.0 : 1.0; }
    bool operator==(const Varispeed &) const = default;
};

/// What undo and redo restore, and what a project file holds.
struct ProjectState
{
    int sampleRate { 48000 };
    double tempo { 120.0 };
    int sigNum { 4 }, sigDen { 4 };
    int keyRoot { 0 };     ///< The key signature's tonic: 0 C, 1 C♯ … 11 B
    bool keyMinor { false };

    /* The global tracks (Logic's): tempo and signature changes after the first ones (sorted), the
       markers and the arrangement's sections (sorted, in ticks: they keep their place in bars) */
    std::vector<TempoChange> tempoChanges;          ///< Ticks after 0
    std::vector<SignatureChange> signatureChanges;  ///< Bars after the first
    std::vector<KeyChange> keyChanges;              ///< Bars after the first
    std::vector<Marker> markers;
    std::vector<Section> arrangement;
    int endBars { 0 };     ///< Project End, in bars (0: MinEndBars). Never before the last region's end
    std::vector<Track> tracks;
    std::vector<Track> auxes; ///< In the Mixer, after the tracks
    float masterGainDb { 0.f };
    std::vector<PluginSlot> masterPlugins;
    bool cycle { false };
    int64_t cycleStart { 0 }, cycleEnd { 0 };
    bool autoView { false }; ///< Automation shown in the Tracks area (A)
    bool flexView { false }; ///< Flex shown in the Tracks area (⌘F): the tracks' Flex buttons and menus, the markers
    TempoMode tempoMode { TempoMode::Auto }; ///< Smart Tempo's project tempo mode (the LCD's KEEP, ADAPT, AUTO)
    bool followImported { false };          ///< Project Settings › Smart Tempo: imported audio is set to Flex & Follow
    std::vector<Group> groups;
    bool groupsActive { true }; ///< Mix › Groups Active (⇧G): off, no group links anything

    /* Not part of the undo history (undo keeps them as they are) */
    std::string notes;                     ///< The project's Note Pad
    Varispeed varispeed;                   ///< The control bar's Varispeed (Logic's)
    std::map<int, Screenset> screensets;   ///< By number (1 … 99)
    int screenset { 1 };                   ///< The one shown

    /// The global tracks shown above the tracks (Logic's G), and which (GlobalLane bits).
    bool globalTracks { false };
    uint32_t globalLanes { 0b1111 };
};

/// The global tracks (bits of ProjectState::globalLanes), in the order they're shown.
enum GlobalLane : uint32_t
{
    LaneArrangement = 1 << 0,
    LaneMarker      = 1 << 1,
    LaneSignature   = 1 << 2,
    LaneTempo       = 1 << 3,
};

/**
 * @brief The document: tracks with regions, the tempo and the mixer, with undo, and its file.
 *
 * Main thread only. Views listen to onChanged; the window publishes makeSnapshot() to the Engine
 * after every change that can be heard.
 */
class Project final : public CZ::CZObject
{
public:
    enum Change : uint32_t
    {
        Structure = 1 << 0, ///< Tracks added, removed or renamed
        Regions   = 1 << 1, ///< Regions added, removed, moved or resized
        MixerCh   = 1 << 2, ///< Gains, pans, mutes or solos
        Tempo     = 1 << 3, ///< Tempo or time signature
        Selection = 1 << 4, ///< Selected track or regions
        Cycle     = 1 << 5, ///< The cycle range or its state
        Meta      = 1 << 6, ///< Name, file or unsaved changes
        Layout    = 1 << 7, ///< Track heights
        Plugins   = 1 << 8, ///< Inserts added, removed or bypassed
        Routing   = 1 << 9, ///< Formats, inputs and outputs
        Notes     = 1 << 10, ///< Notes of MIDI regions added, removed, moved or changed (or selected)
        Automation = 1 << 11, ///< Automation points, modes or the lanes shown
        NotePad   = 1 << 12, ///< Project or track notes
        Flex      = 1 << 13, ///< Flex modes, markers, notes or the Flex view
        FlexAudio = 1 << 14, ///< Not an edit: flexed audio, transients or pitch came from the FlexCache's thread
        Global    = 1 << 15, ///< Markers, the arrangement's sections, or the global tracks shown
        Everything = 0xFFFF
    };

    Project() noexcept;

    /* ------------------------------------------ State ------------------------------------------ */

    const ProjectState &state() const noexcept { return m_state; }
    std::vector<Track> &tracks() noexcept { return m_state.tracks; }
    const std::vector<Track> &tracks() const noexcept { return m_state.tracks; }
    std::vector<Track> &auxes() noexcept { return m_state.auxes; }
    const std::vector<Track> &auxes() const noexcept { return m_state.auxes; }

    /// A track or an aux.
    Track *track(uint64_t id) noexcept;
    const Track *track(uint64_t id) const noexcept { return const_cast<Project*>(this)->track(id); }

    /// The selected channel if it's an audio or instrument track (an aux can be selected too, in the Mixer).
    Track *selectedAudioTrack() noexcept;
    int trackIndex(uint64_t id) const noexcept;
    Track *selectedTrack() noexcept { return track(m_selectedTrack); }
    uint64_t selectedTrackId() const noexcept { return m_selectedTrack; }
    void selectTrack(uint64_t id) noexcept;

    int sampleRate() const noexcept { return m_state.sampleRate; }
    double tempo() const noexcept { return m_state.tempo; }
    void setTempo(double bpm) noexcept;
    void setSignature(int num, int den) noexcept;

    /// The key signature (Logic's LCD shows it under the time signature: "Cmaj"). An undo step.
    void setKey(int root, bool minor);

    /// "C major", "F♯ minor" (@p shortForm: "Cmaj", "F♯min").
    static std::string KeyName(int root, bool minor, bool shortForm = false);

    /* ------------------------------- Global tracks (Global.cpp) ------------------------------- */

    /// The global tracks shown above the tracks (Track › Global Tracks, G) and which of them.
    bool globalTracksShown() const noexcept { return m_state.globalTracks; }
    void setGlobalTracksShown(bool shown) noexcept;
    bool globalLaneShown(GlobalLane lane) const noexcept { return m_state.globalLanes & lane; }
    void setGlobalLaneShown(GlobalLane lane, bool shown) noexcept;

    /**
     * @brief The Tempo track: the tempo from @p tick on (a tempo point, Logic's). At 0 (or
     *        before the first change), the project's tempo. MIDI regions, regions following the
     *        tempo, automation and the cycle keep their place in bars and beats. An undo step
     *        unless @p undo is false (a drag: pushed when it began).
     */
    void setTempoChange(int64_t tick, double bpm, bool undo = true);
    /// Moves tempo change @p index (into tempoChanges) to @p tick with @p bpm (a drag: @p undo false after the first).
    void moveTempoChange(size_t index, int64_t tick, double bpm, bool undo = true);
    void removeTempoChange(size_t index);
    /// The tempo of the segment @p tick is in, set to @p bpm (the LCD's tempo at the playhead).
    void setTempoAt(int64_t tick, double bpm, bool undo = true);

    /**
     * @brief The Signature track: from bar @p bar (from 0) on, @p num / @p den. Bar 0: the
     *        project's signature. An undo step.
     */
    void setSignatureChange(int64_t bar, int num, int den);
    void removeSignatureChange(int64_t bar);
    /// …and the key from bar @p bar on (bar 0: the project's key). An undo step.
    void setKeyChange(int64_t bar, int root, bool minor);
    void removeKeyChange(int64_t bar);
    /// The key at bar @p bar.
    void keyAt(int64_t bar, int &root, bool &minor) const noexcept;

    /* Markers (the Marker track) */

    /// A marker at @p tick ("Marker 1", "Marker 2"… unless @p name). Its id. An undo step.
    uint64_t addMarker(int64_t tick, const std::string &name = {});
    void renameMarker(uint64_t id, const std::string &name);
    void setMarkerColor(uint64_t id, int color);
    void moveMarker(uint64_t id, int64_t tick, bool undo = true);
    void removeMarker(uint64_t id);
    const Marker *marker(uint64_t id) const noexcept;
    /// Where a marker ends: its length, or the next marker (the last one: 4 bars).
    int64_t markerEnd(const Marker &marker) const noexcept;
    /// The next marker after @p tick, or the one before it (null: none).
    const Marker *nextMarker(int64_t tick) const noexcept;
    const Marker *previousMarker(int64_t tick) const noexcept;

    /* Arrangement (the Arrangement track, Logic's arrangement markers) */

    /// Names offered for sections, in the order new ones get them (Logic's).
    static const std::vector<std::string> &SectionNames();
    /// A section's color by its name (Logic's: each name its own).
    static int SectionColor(const std::string &name) noexcept;

    /// A section of 8 bars after the last one (the first at bar 1), named after the ones there
    /// (Intro, Verse, Chorus…). Its id. An undo step.
    uint64_t addSection();
    void renameSection(uint64_t id, const std::string &name);
    /// Its length, in whole bars (never over the next section). An undo step unless @p undo is false.
    void resizeSection(uint64_t id, int64_t bars, bool undo = true);
    const Section *section(uint64_t id) const noexcept;
    void selectSection(uint64_t id, bool add);
    void clearSectionSelection() noexcept;

    /**
     * @brief Moves (or with @p copy, copies) a section and everything in it — the regions (cut at
     *        its edges), automation and markers on every track — to @p tick (another section's
     *        start, or the last one's end). Where it was closes up; where it goes opens up, what's
     *        after moving later (Logic's). An undo step.
     */
    void moveSection(uint64_t id, int64_t tick, bool copy);

    /// Deletes a section; with @p content, what's in it too, and what's after it moves up. An undo step.
    void deleteSection(uint64_t id, bool content);

    /// Sets Project End to @p bars bars (0: the default, MinEndBars). An undo step.
    void setProjectEnd(int bars);

    /// Project End in bars, as loopLimit() places it (never before the last region's end).
    int projectEndBars() const noexcept;

    /**
     * @brief Converts the project to @p rate (44100, 48000, 88200, 96000…): every position, length,
     *        fade and automation point keeps its time, the audio is resampled and the instruments
     *        and plug-ins are loaded again at the new rate. An undo step.
     */
    void setSampleRate(int rate);

    /* ------------------------------------------ Time ------------------------------------------ */

    /// Where ticks (musical time) are in frames, with the tempo and signature changes.
    const TimeMap &timeMap() const noexcept;

    /// The frame of an absolute tick (from the project's start) and the tick of a frame.
    double frameAt(double tick) const noexcept { return timeMap().frameAt(tick); }
    double tickAt(double frame) const noexcept { return timeMap().tickAt(frame); }
    int64_t ticksToFrames(int64_t tick) const noexcept { return int64_t(std::llround(frameAt(double(tick)))); }
    int64_t framesToTicks(int64_t frame) const noexcept { return int64_t(std::llround(tickAt(double(frame)))); }
    /// The ticks between two frames, and the frames between two ticks.
    int64_t ticksBetween(int64_t from, int64_t to) const noexcept { return framesToTicks(to) - framesToTicks(from); }
    int64_t framesBetween(int64_t from, int64_t to) const noexcept { return ticksToFrames(to) - ticksToFrames(from); }
    /// Where bar @p bar (from 0: bar 1) starts, in frames; and the bar @p frame is in.
    int64_t barFrame(int64_t bar) const noexcept { return int64_t(std::llround(timeMap().barFrame(bar))); }
    int64_t barAtFrame(int64_t frame) const noexcept { return timeMap().barAt(tickAt(double(frame))); }
    /// The tempo at a frame (the LCD's, at the playhead).
    double tempoAt(int64_t frame) const noexcept { return timeMap().bpmAt(tickAt(double(frame))); }

    /// "3 1 1 1": the bar, beat, sixteenth and tick of an absolute tick (from 1, as Logic shows them).
    std::string positionText(double tick) const;
    /// "1 0 0 0": a length of @p ticks in bars, beats, sixteenths and ticks (from 0), with the
    /// signature at @p fromTick.
    std::string lengthText(int64_t ticks, int64_t fromTick = 0) const;

    /// A MIDI region's content: the absolute tick its notes count from (its content's start), and
    /// the part of it it plays [@p from, @p to) in its notes' ticks.
    int64_t contentOrigin(const Region &r) const noexcept { return framesToTicks(r.position - r.offset); }
    void contentTicks(const Region &r, int64_t &from, int64_t &to) const noexcept
    {
        const int64_t origin { contentOrigin(r) };
        from = framesToTicks(r.position) - origin;
        to = framesToTicks(r.end()) - origin;
    }
    /// Where a tick of a MIDI region's content plays, in frames from its content's start (position - offset).
    int64_t contentFrame(const Region &r, int64_t tick) const noexcept { return ticksToFrames(contentOrigin(r) + tick) - (r.position - r.offset); }

    /// At the project's start (its first tempo and signature): frames in a tick, a beat (the
    /// signature's denominator) and a bar.
    double framesPerTick() const noexcept { return m_state.sampleRate * 60.0 / (m_state.tempo * double(Ppq)); }
    double framesPerBeat() const noexcept { return m_state.sampleRate * 60.0 / m_state.tempo * 4.0 / m_state.sigDen; }
    double framesPerBar() const noexcept { return framesPerBeat() * m_state.sigNum; }

    /// Where the last region stops sounding (loops included).
    int64_t length() const noexcept;

    /// The project's end (Project End), where loops with no region after them stop and playback
    /// does: the bar after the last region's end, and never before endBars (or MinEndBars) bars.
    int64_t loopLimit() const noexcept;

    /// Where @p region stops sounding: its end, or if it's looped, the next region of @p track (or loopLimit()).
    int64_t soundingEnd(const Track &track, const Region &region) const noexcept;

    /* Region parameters (Regions.cpp) */

    /**
     * @brief The groove track's timing: where its notes start (ticks on the timeline), and the
     *        average offset from the 16th grid at each 16th of a bar. Empty without a groove track.
     */
    struct Groove
    {
        std::vector<int64_t> onsets; ///< Sorted
        std::vector<double> slots;   ///< Per 16th of a bar: ticks off the grid (NaN: no note there)
        bool empty() const noexcept { return onsets.empty(); }
    };

    Groove groove() const;

    /// Where @p tick (on the timeline) goes to play with @p groove: the groove track's hit nearest
    /// its 16th, or that 16th's average offset. INT64_MIN: nowhere (it stays).
    static int64_t GrooveTick(int64_t tick, const Groove &groove) noexcept;

    /**
     * @brief A MIDI region's notes as they play: its Region inspector parameters applied
     *        (quantize, or the groove track's timing if its track matches it; transpose, velocity,
     *        dynamics, gate time). In ticks from its content's start, sorted. Its delay isn't in them.
     */
    std::vector<Note> playedNotes(const Track &track, const Region &region, const Groove *groove = nullptr) const;

    /// A note's timing: ticks from its region's content start.
    struct NoteTime { int64_t start { 0 }, length { 0 }; };

    /**
     * @brief Where @p note plays (and the Piano Roll shows it): on a track matching the groove
     *        track, at the groove's hit nearest it, as edited there by hand (its grooveShift and
     *        grooveExtend); else its own timing. @p groove: groove(), worked out once.
     */
    NoteTime grooveTime(const Track &track, const Region &region, const Note &note, const Groove &groove) const noexcept;

    /**
     * @brief Moves (or resizes) @p note to play at @p time, as grooveTime() gives it. @p pressed:
     *        the note when the edit began. Matching the groove track, @p flex (Flex shown) edits
     *        where the groove plays it and its own timing stays as it was (the original); without
     *        it, its own timing moves by as much as it's moved where it plays (and the groove
     *        places it again). Not matching: its own timing.
     */
    void placeNote(const Track &track, const Region &region, Note &note, const Note &pressed, NoteTime time,
                   const Groove &groove, bool flex) const noexcept;

    /// Where a grid point is: @p tick moved to the nearest point of @p grid, with its swing, strength, range.
    static int64_t QuantizeTick(int64_t tick, const QuantizeGrid &grid, int swing, int strength, int64_t range) noexcept;

    /// The region's delay in frames.
    int64_t regionDelay(const Region &region) const noexcept { return ticksToFrames(region.delay); }

    /**
     * @brief Changes regions (the selected ones, or @p ids) with @p edit, as one undo step (none
     *        with @p undo false: a drag in the Region inspector pushes one when it starts).
     */
    void editRegions(const std::vector<uint64_t> &ids, const std::function<void(Track &, Region &)> &edit, bool undo = true);

    /// The ids of the selected regions, in track order.
    std::vector<uint64_t> selectedRegionIds() const;

    /**
     * @brief Splits regions at @p frames (those inside them), like the Scissors tool. The pieces
     *        keep what's selected. One undo step.
     * @return Whether any was split.
     */
    bool splitRegions(const std::vector<uint64_t> &ids, const std::vector<int64_t> &frames);

    /**
     * @brief Joins regions of the same track into one, from the first one's start to the last
     *        one's end (the Join tool, ⌃J). MIDI regions take each other's notes; audio regions
     *        that play one piece of the same file in a row become that piece, others are mixed
     *        into a new audio file (in the project's Audio Files, or with the recordings of
     *        projects not saved yet). One undo step.
     * @return The regions made (0, and @p error, if none could be).
     */
    int joinRegions(const std::vector<uint64_t> &ids, std::string &error);

    /// Moves the content inside regions by @p frames, without moving them (the Slip tool): audio
    /// as far as its file goes. No undo step (pushUndo() first).
    void slipRegions(const std::vector<uint64_t> &ids, int64_t frames);

    /// Moves a MIDI region's notes by @p ticks, what goes past one end coming back at the other
    /// (the Rotate tool). No undo step (pushUndo() first).
    void rotateRegions(const std::vector<uint64_t> &ids, int64_t ticks);

    /// Deletes regions. One undo step.
    void deleteRegions(const std::vector<uint64_t> &ids);

    /**
     * @brief Splits the regions of @p tracks at @p from and @p to (a marquee selection's edges).
     *        One undo step (none with @p undo false).
     * @return The pieces between them.
     */
    std::vector<uint64_t> splitRange(const std::vector<uint64_t> &tracks, int64_t from, int64_t to, bool undo = true);

    /// Deletes what's between @p from and @p to on @p tracks. One undo step.
    void deleteRange(const std::vector<uint64_t> &tracks, int64_t from, int64_t to);

    /// Only this region is heard (the Solo tool, while it's held), 0: all. Not part of the project.
    void setSoloRegion(uint64_t id) noexcept;
    uint64_t soloRegion() const noexcept { return m_soloRegion; }
    void renameRegion(uint64_t id, const std::string &name);

    /* Track stacks (Stacks.cpp) */

    /// The main track of a stack: a folder track, or an aux among the tracks (a summing stack's).
    bool stackMain(const Track &t) const noexcept;
    bool summingStack(const Track &t) const noexcept { return t.aux() && t.sum && trackIndex(t.id) >= 0; }
    /// A stack's subtracks, in order.
    std::vector<uint64_t> subtracks(uint64_t mainId) const;
    /// Hidden in the Tracks area: in a stack that's closed.
    bool trackHidden(const Track &t) const noexcept;

    /**
     * Logic's Create Track Stack: the tracks (in their order, gathered under the first) become the
     * subtracks of a new main track. Folder: a VCA over them. Summing: an aux playing a free bus,
     * their outputs sent to it. Tracks already in a stack leave it (stacks don't nest). One undo
     * step; the main track selected. 0 if none can.
     */
    uint64_t createStack(std::vector<uint64_t> ids, bool summing);
    /// Flatten Stack: the subtracks become normal tracks (a summing stack's back to its output), the main track goes.
    void flattenStack(uint64_t mainId);
    /**
     * Moves tracks (the selected ones, dragged by a header) together, in their order, to @p gap:
     * the place between tracks (0: above the first, the count: below the last). A main track
     * takes its subtracks. Between a stack's subtracks (or right under its open main track, if it
     * has subtracks) they join that stack; elsewhere they leave theirs. One undo step.
     */
    void moveTracks(std::vector<uint64_t> ids, int gap);

    /// The stack a track dropped at @p gap goes into (0: none).
    uint64_t stackAtGap(int gap) const noexcept;

    /// Shows or hides a stack's subtracks (@p all: every stack's).
    void setStackOpen(uint64_t mainId, bool open, bool all = false);

    /* Several tracks selected (Shift- or ⌃-click on headers) besides the selected one */

    /// The selected tracks, in their order: the selected one, and those added to it.
    std::vector<uint64_t> selectedTrackIds() const;
    bool trackSelected(uint64_t id) const noexcept;
    /// Adds a track to the selection, or takes it out (⌃-click).
    void toggleTrackSelected(uint64_t id) noexcept;

    /**
     * Shift-click: selects the tracks from the selected one (where the range starts, and stays the
     * selected one) to @p id, in their order (the tracks, then the auxes, as the Mixer shows them).
     * Hidden subtracks in between are left out.
     */
    void selectTrackRange(uint64_t id) noexcept;

    /* Groups (Groups.cpp) */

    const std::vector<Group> &groups() const noexcept { return m_state.groups; }
    const Group *group(int id) const noexcept;

    /// A new group ("Group N"), its id. One undo step.
    int addGroup();
    void setGroupSettings(const Group &group);
    void deleteGroup(int id);
    /// Puts a channel in a group, or takes it out (and out of all of them with @p id 0).
    void setTrackGroup(uint64_t trackId, int id, bool member);
    bool groupsActive() const noexcept { return m_state.groupsActive; }
    void setGroupsActive(bool active);

    /// The Group Clutch (G held, or toggled): while it's on, no group links anything. Not saved.
    bool groupClutch { false };

    /// The channels a change of @p trackId reaches through its groups that link @p setting (not itself).
    std::vector<uint64_t> groupMates(uint64_t trackId, bool Group::*setting) const;

    /**
     * The channels a change of @p trackId reaches: its group mates linking @p setting (none if
     * it's null), and, if it's one of several selected tracks, the other selected ones (Logic's:
     * mute, solo, a fader… of one changes them all; volume and pan by as much).
     */
    std::vector<uint64_t> linkedTracks(uint64_t trackId, bool Group::*setting) const;

    /// Sets the groove track (0: none). One undo step.
    void setGrooveTrack(uint64_t id);
    void setMatchGroove(uint64_t id, bool match);

    static constexpr int MinEndBars { 128 };

    std::shared_ptr<ChannelParams> masterParams { std::make_shared<ChannelParams>() };

    /* ----------------------------------------- Tracks ------------------------------------------ */

    /// An audio track, or a software instrument track playing the built-in @p patch (default: Electric Piano).
    Track &addTrack(const std::string &name = {}, Track::Kind kind = Track::Kind::Audio, const std::string &patch = {});
    void removeTrack(uint64_t id);
    void renameTrack(uint64_t id, const std::string &name);

    /**
     * @brief Sets the color (index into the palette; -1 keeps it) and the icon (its name, see
     *        Track::icon; nullptr keeps it) of tracks @p ids, as one undo step.
     */
    void setTrackLook(const std::vector<uint64_t> &ids, int color, const std::string *icon);
    /// Moves a track to @p toIndex among the tracks (an aux: among the auxes). One undo step.
    void moveTrack(uint64_t id, int toIndex);

    /**
     * @brief A copy of a track below it, selected (like Logic's New Track with Duplicate Settings,
     *        ⌃D): its kind, format, routing, color, mixer settings, instrument, plug-ins (each a
     *        new one, with the same state) and sends. With @p content (Duplicate Track with Content,
     *        ⌃⌥⇧D) its regions and automation too. Named after it, numbered. One undo step.
     * @return The new track's id, or 0 (no such track, or an aux).
     */
    uint64_t duplicateTrack(uint64_t id, bool content);

    /// The height of a track's lane (every track's with @p all). Not an undo step.
    void setTrackHeight(uint64_t id, float height, bool all = false) noexcept;

    /// Several tracks' heights at once (by id), one layout change. Not an undo step.
    void setTrackHeights(const std::map<uint64_t, float> &heights) noexcept;

    /// Where the lane of the track at @p index starts, in points from the top of the first one.
    double trackTop(int index) const noexcept;

    /// The index of the track whose lane is at @p y (lanes of the default height go on past the last track). -1 above the first.
    int trackIndexAt(double y) const noexcept;

    /* ------------------------------------------ Mixer ------------------------------------------ */

    void setTrackGain(uint64_t id, float db) noexcept;
    void setTrackPan(uint64_t id, float pan) noexcept;
    void setTrackMute(uint64_t id, bool mute) noexcept;
    void setTrackSolo(uint64_t id, bool solo) noexcept;
    void setMasterGain(float db) noexcept;

    /* ---------------------------------------- Recording ---------------------------------------- */

    /// Arms a track for recording (R). Like the mixer, not an undo step.
    void setTrackRecordEnabled(uint64_t id, bool enabled) noexcept;

    /// Input monitoring (I). Not an undo step.
    void setTrackInputMonitoring(uint64_t id, bool monitoring) noexcept;

    /// The tracks armed for recording.
    std::vector<uint64_t> recordEnabledTracks() const;

    /// A recording to put on a track: audio (a source) or MIDI (notes, in a region of @p length).
    struct Recording
    {
        uint64_t trackId { 0 };
        std::shared_ptr<const Source> source {};
        int64_t position { 0 };
        bool midi { false };
        std::vector<Note> notes {}; ///< MIDI: ticks from the region's start
        int64_t length { 0 };    ///< MIDI: the region's

        /// Audio recorded in cycle mode: each pass (a piece of the source, where it plays). Empty:
        /// the whole source at @p position.
        struct Pass { int64_t position, offset, length; };
        std::vector<Pass> passes {};
        /// Over audio regions already there (or with several passes): a take folder, each pass a
        /// take (Logic's Create Take Folders). Else what it covers is cut away.
        bool takeFolder { true };
        /// MIDI over MIDI regions already on the track (see MidiOverlap)
        MidiOverlap midiOverlap { MidiOverlap::Merge };
    };

    /// Recordings as new regions (selected; what they cover on their tracks is cut away), or as
    /// takes of take folders (see Recording::takeFolder): the folder covers all of what it was
    /// recorded over, the last take plays where it was recorded and the rest goes on playing as
    /// before (in the comp that played, or a new one). MIDI over MIDI regions: merged in them, on
    /// a new track or replacing them (see Recording::midiOverlap). One undo step ("Record").
    void addRecordings(const std::vector<Recording> &recordings);

    /// Where recordings of projects not saved yet go: they move into the project's Audio Files
    /// folder when it's saved.
    static std::filesystem::path UnsavedRecordingsDir();

    /* ----------------------------------------- Routing ----------------------------------------- */

    /// Mono or stereo. Device inputs move to a pair's first channel.
    void setTrackStereo(uint64_t id, bool stereo);
    void setTrackInput(uint64_t id, Route input);

    /**
     * @brief Sends a channel to @p output. A bus no aux plays yet gets one (like Logic): stereo,
     *        playing that bus, to Stereo Out. Its id is returned (0 if none was made).
     */
    uint64_t setTrackOutput(uint64_t id, Route output);

    /// A send to @p bus, after the channel's others. A bus no aux plays gets one, as with outputs. Returns its id.
    uint64_t addSend(uint64_t trackId, int bus);
    void setSendBus(uint64_t trackId, uint64_t sendId, int bus);
    void removeSend(uint64_t trackId, uint64_t sendId);
    void setSendMode(uint64_t trackId, uint64_t sendId, SendMode mode);
    void setSendBypass(uint64_t trackId, uint64_t sendId, bool bypass);

    /// Like faders: not an undo step.
    void setSendLevel(uint64_t trackId, uint64_t sendId, float db) noexcept;
    Send *send(uint64_t trackId, uint64_t sendId) noexcept;

    /// A new aux playing @p bus, after the others.
    Track &addAux(int bus);

    /// The first aux playing @p bus, or null.
    const Track *busReceiver(int bus) const noexcept;

    /// The channel a channel's audio goes to: an aux (through a bus) or 0 for Stereo Out (also with
    /// no output or a device output).
    uint64_t destination(uint64_t id) const noexcept;

    /// "No Output", "Stereo Out", "Output 3-4", "Bus 2", "Input 1", "Input 1-2"…
    static std::string RouteName(Route route, bool input, bool stereo);

    /* ----------------------------------------- Plug-ins ---------------------------------------- */

    /// The inserts of a track, or of the output with @p trackId 0. Null if there's no such track.
    std::vector<PluginSlot> *plugins(uint64_t trackId) noexcept;
    PluginSlot *plugin(uint64_t trackId, uint64_t slotId) noexcept;

    /// Loads a plug-in and adds it at @p index of the channel's inserts (past the end: after the
    /// others). 0 (and @p error) if it can't be loaded.
    uint64_t addPlugin(uint64_t trackId, const PluginInfo &info, std::string &error, size_t index = SIZE_MAX);
    void removePlugin(uint64_t trackId, uint64_t slotId);

    /// Loads a plug-in in place of the insert @p slotId (same position, same bypass). The new
    /// slot's id (another one: its window is another), 0 (and @p error) if it can't be loaded.
    uint64_t replacePlugin(uint64_t trackId, uint64_t slotId, const PluginInfo &info, std::string &error);
    void setPluginBypass(uint64_t trackId, uint64_t slotId, bool bypass) noexcept;

    /// Moves the insert @p slotId so it's before the one now at @p index (past the end: last), like
    /// dragging it in Logic's channel strip. An undo step. False if it stays where it was.
    bool movePlugin(uint64_t trackId, uint64_t slotId, size_t index);

    /// What the plug-ins asked to be done on the main thread. Call it often. True if a plug-in's
    /// latency changed (the snapshot must be made again: it compensates them).
    bool idlePlugins();

    /// The plug-ins of the last file opened that couldn't be loaded ("name: why"). Cleared by reading it.
    std::vector<std::string> takePluginErrors() noexcept { return std::move(m_pluginErrors); }

    /* --------------------------------------- Instruments --------------------------------------- */

    /// Plays a software instrument track with a built-in instrument set to @p patch. The track takes
    /// the patch's name if it still had its instrument's (like Logic, choosing from the Library).
    void setPatch(uint64_t trackId, const Patch &patch);

    /// Plays a software instrument track with a CLAP instrument. False (and @p error) if it can't be loaded.
    bool setClapInstrument(uint64_t trackId, const PluginInfo &info, std::string &error);

    /// Leaves the track without an instrument (silent).
    void removeInstrument(uint64_t trackId);

    /// The selected track if it's a software instrument track.
    Track *selectedInstrumentTrack() noexcept;

    /* ----------------------------------------- Regions ----------------------------------------- */

    /// An empty MIDI region (or with @p notes) on a software instrument track. Its id, 0 if it isn't one.
    uint64_t addMidiRegion(uint64_t trackId, int64_t position, int64_t length, std::vector<Note> notes = {}, const std::string &name = {});

    /* --------------------------------------- Patches (Presets.h) -------------------------------- */

    /// A track's patch (the Library's Save): its instrument and inserts, with their states.
    Json patchOf(uint64_t trackId) const;

    /// Loads a patch on a track (the Library): its instrument (instrument tracks) and inserts. One
    /// undo step. False (and @p error) if it can't, or if a plug-in of it couldn't be loaded.
    bool applyPatch(uint64_t trackId, const Json &patch, std::string &error);

    /* ------------------------------ Plug-in settings (the plug-in window's) ---------------------- */

    /// What a track's instrument (@p slotId 0) or insert saves its settings under: its CLAP id,
    /// or "levels.synth" / "levels.drums" for the built-in instruments. Empty if there's none.
    std::string settingsIdOf(uint64_t trackId, uint64_t slotId) const;

    /// The state of a track's instrument (@p slotId 0) or insert, empty if there's none.
    std::vector<uint8_t> pluginState(uint64_t trackId, uint64_t slotId) const;

    /// Loads a setting in a track's instrument (@p slotId 0) or insert. False if it can't.
    bool loadPluginState(uint64_t trackId, uint64_t slotId, const std::vector<uint8_t> &state);

    /* -------------------------------------- Drummer (Drummer.h) --------------------------------- */

    /**
     * @brief Makes a software instrument track a Drummer track (@p trackId 0: a new one), like
     *        dragging a drummer from Logic's Library: the drummer, and the kit @p kit (AudioBox
     *        Drums (Multi-Output); null or failing: the built-in drum kit). A multi-output kit's
     *        outputs past the first get an aux track each ("Kick In", "Snare Top"…), and all go in a
     *        summing stack ("Drums"). An empty track gets an 8 bar Drummer region. One undo step.
     *        Returns the Drummer track's id (0: it couldn't), @p error says why the kit didn't load.
     */
    uint64_t makeDrummerTrack(uint64_t trackId, const PluginInfo *kit, const std::string &drummerId, std::string &error);

    /// A Drummer region on a Drummer track, playing its drummer's default preset. An undo step.
    uint64_t addDrummerRegion(uint64_t trackId, int64_t position, int64_t length);

    /// The Drummer Editor: a Drummer region's settings (its notes are generated again). An undo
    /// step, unless @p undo is false (a drag going on: its press called pushUndo()).
    void setDrummerParams(uint64_t regionId, const DrummerParams &params, bool undo = true);

    /// A Drummer track's drummer: its regions take the drummer's default preset (keeping the
    /// fills and swing that are locked). An undo step.
    void setTrackDrummer(uint64_t trackId, const std::string &drummerId);

    /// The drummer playing a track's Drummer regions (the default one if it has none).
    const DrummerInfo &drummerOf(const Track &t) const noexcept;

    /// Convert to MIDI Region: it keeps its notes, as a normal MIDI region. An undo step.
    void convertDrummerToMidi(uint64_t regionId);

    /**
     * @brief A Standard MIDI File's tracks as new instrument tracks, each with a region at @p frame
     *        that lasts to the end of the bar of its last note, playing the closest built-in sound.
     *        An empty project takes the file's tempo and time signature (like Logic). One undo step.
     * @return The tracks made.
     */
    int importMidi(const MidiFileData &data, int64_t frame);

    /// The notes of MIDI regions were edited in place (the Piano Roll calls pushUndo() first): they're
    /// played as they are now, and sorted again by time unless @p sort is false (while a drag goes
    /// on: it knows the notes by their index). @p selectionOnly: only which notes are selected changed.
    void commitNotes(bool selectionOnly = false, bool sort = true);

    /// Adds the whole @p source at @p position. What it covers on the track is cut away.
    uint64_t addRegion(uint64_t trackId, std::shared_ptr<const Source> source, int64_t position);

    std::vector<Region*> selectedRegions() noexcept;
    bool hasSelectedRegions() const noexcept;
    void selectRegion(uint64_t regionId, bool add = false) noexcept;
    void clearRegionSelection() noexcept;
    void selectAllRegions() noexcept;

    void deleteSelectedRegions();

    /// Cuts the selected regions (or, with none selected, those of the selected track) at @p frame.
    bool splitAt(int64_t frame);

    /// Loops the selected regions, or stops looping them if all of them are.
    void toggleLoopSelectedRegions();

    /// Copies of the selected regions right after them.
    void repeatSelectedRegions();

    void copySelectedRegions();
    void cutSelectedRegions();
    bool canPaste() const noexcept { return !m_clipboard.empty(); }

    /// The copied regions on the selected track, the first one starting at @p frame.
    void pasteAt(int64_t frame);

    /**
     * @brief After moving or resizing the regions @p ids by hand: sorts the tracks and trims, cuts or
     *        removes what those regions now cover (regions never overlap on a track).
     */
    void commitRegionEdit(const std::vector<uint64_t> &ids);

    /// Moves a region to another track (keeping its id and times).
    bool moveRegionToTrack(uint64_t regionId, uint64_t trackId);

    Region *findRegion(uint64_t regionId, Track **track = nullptr) noexcept;
    uint64_t newId() noexcept { return m_nextId++; }

    /* --------------------------------- Take folders (Takes.cpp) --------------------------------- */

    /**
     * @brief Quick Swipe Comping: @p take plays from @p from to @p to (timeline frames, kept inside
     *        the take and the folder), the other takes no longer there. With no comp active, a new
     *        one is made from what played ("Comp A"). @p sections: the comp to change (the active
     *        one's if empty), so a drag can start over from how it was. No undo step (pushUndo() first).
     */
    void swipeComp(uint64_t regionId, uint64_t take, int64_t from, int64_t to, const std::vector<CompSection> *sections = nullptr);

    /// Shift-click: nothing plays from @p from to @p to (timeline frames). No undo step.
    void removeFromComp(uint64_t regionId, int64_t from, int64_t to, const std::vector<CompSection> *sections = nullptr);

    /// The active comp's sections, as they are (a drag in the take lanes sets them). No undo step.
    void setCompSections(uint64_t regionId, std::vector<CompSection> sections);

    /// @p sections with @p take from @p start to @p end (content frames), what was there cut away. Sorted.
    static std::vector<CompSection> SwipeSections(std::vector<CompSection> sections, uint64_t take, int64_t start, int64_t end);
    /// The first comp name a folder doesn't use: "Comp A", "Comp B"…
    static std::string NextCompName(const Region &folder);
    /// @p sections without what's between @p start and @p end.
    static std::vector<CompSection> RemoveSections(std::vector<CompSection> sections, int64_t start, int64_t end);

    /// What a take folder plays: each piece of a take, with crossfades of @p crossfade frames where
    /// two meet. Their fades are the region's at its ends.
    std::vector<Region> compRegions(const Region &folder, int64_t crossfade) const;

    /// The crossfade between comp sections (Logic's 20 ms).
    int64_t compCrossfade() const noexcept { return int64_t(m_state.sampleRate) / 50; }

    /// Shows or hides a take folder's take lanes. Not an undo step.
    void setTakesOpen(uint64_t regionId, bool open) noexcept;

    /// Plays a whole take (no comp). One undo step.
    void selectTake(uint64_t regionId, uint64_t take);
    /// Plays a comp. One undo step.
    void selectComp(uint64_t regionId, int comp);
    /// Create New Comp: a copy of what plays now, named after the last letter used. One undo step.
    void newComp(uint64_t regionId);
    /// Duplicate Comp: a copy of the active comp. One undo step.
    void duplicateComp(uint64_t regionId);
    void renameTake(uint64_t regionId, uint64_t take, const std::string &name);
    void renameComp(uint64_t regionId, int comp, const std::string &name);
    /// Deletes a take (and its sections from the comps). The last one: the folder goes. One undo step.
    void deleteTake(uint64_t regionId, uint64_t take);
    void deleteComp(uint64_t regionId, int comp);
    /// Deletes the comps but the active one. One undo step.
    void deleteOtherComps(uint64_t regionId);

    /// Flatten: the folder becomes the regions it plays (with crossfades), its takes are gone. One undo step.
    std::vector<uint64_t> flattenTakeFolder(uint64_t regionId, bool undo = true);
    /// Flatten and Merge: what it plays as one region of a new audio file (in @p folder). One undo step.
    uint64_t mergeTakeFolder(uint64_t regionId, std::string &error);
    /// Export (or Move) Active Comp/Take to New Track: what it plays on a new track below (moved: the
    /// comp or take leaves the folder). One undo step. The new track's id.
    uint64_t exportActiveTake(uint64_t regionId, bool move);
    /// Unpack to New Tracks: the track keeps what plays (flattened), each take goes to a new track below. One undo step.
    void unpackTakeFolder(uint64_t regionId);

    /* ---------------------------------------- Automation --------------------------------------- */

    /// Whether the Tracks area shows automation (A): on the tracks' lanes, and their sub-lanes.
    bool autoView() const noexcept { return m_state.autoView; }
    void setAutoView(bool shown) noexcept;

    /// How tall a track is in the Tracks area: its lane, its take lanes and its sub-lanes while they're shown.
    float trackSpan(const Track &track) const noexcept
    {
        return laneHeight(track) * (1.f + (m_state.autoView && track.autoSubLanesOpen ? float(track.autoSubLanes.size()) : 0.f)) +
               float(takeLanes(track)) * takeLaneHeight(track);
    }

    /// The take lanes below a track's lane: as many as the open take folder with the most takes has.
    int takeLanes(const Track &track) const noexcept
    {
        if (laneHeight(track) <= 0.f)
            return 0;

        size_t lanes { 0 };

        for (const Region &r : track.regions)
            if (r.takesOpen)
                lanes = std::max(lanes, r.takes.size());

        return int(lanes);
    }

    /// The height of each take lane: a bit less than the track's lane.
    float takeLaneHeight(const Track &track) const noexcept { return std::max(34.f, std::round(track.height * 0.75f)); }

    /// The height of a track's lane, and of each of its sub-lanes: its height, at least what fits
    /// the automation row of its header while automation is shown.
    float laneHeight(const Track &track) const noexcept
    {
        if (track.stack && trackHidden(track))
            return 0.f;

        return m_state.autoView ? std::max(track.height, AutoLaneMinHeight) : track.height;
    }

    /// A control a lane can move was moved by the user (the Session writes automation with it):
    /// the track, what moved, and its new value (normalized).
    std::function<void(uint64_t trackId, const AutoTarget &target, float value)> controlMoved;

    /// How a track's automation plays and records. Like the mixer, not an undo step.
    void setAutoMode(uint64_t trackId, AutoMode mode) noexcept;

    /// Every track's (and aux's) mode at once (Logic's "Set All Tracks to…").
    void setAllAutoModes(AutoMode mode) noexcept;

    /// What a track's lane shows while automation is shown. Not an undo step.
    void showAutomation(uint64_t trackId, const AutoTarget &target) noexcept;

    /// Opens or closes a track's sub-lanes (the lanes with points other than the one shown, and
    /// those added), or adds one below the others (the next parameter with points, or not shown).
    void setAutoSubLanesOpen(uint64_t trackId, bool open) noexcept;
    void addAutoSubLane(uint64_t trackId);
    void setAutoSubLane(uint64_t trackId, size_t index, const AutoTarget &target) noexcept;
    void removeAutoSubLane(uint64_t trackId, size_t index) noexcept;

    /// Opens a track's sub-lanes with every parameter that has points but isn't on its lane
    /// (Option-click on the disclosure triangle, like Logic's Reset Automation Subtracks).
    void showUsedAutoLanes(uint64_t trackId) noexcept;

    /// Moves a sub-lane from @p from to @p to (its header dragged up or down).
    void moveAutoSubLane(uint64_t trackId, size_t from, size_t to) noexcept;

    /// The lane of a track for @p target, made (empty) if it has none. Null if there's no such track.
    AutoLane *autoLane(uint64_t trackId, const AutoTarget &target) noexcept;

    /**
     * @brief The points of automation lanes were edited in place (pushUndo() first): they're
     *        played as they are now, sorted by time unless @p sort is false (while a drag goes on).
     */
    void commitAutomation(bool sort = true);

    /// Removes a lane's points (every lane of the track with @p all). One undo step.
    void clearAutomation(uint64_t trackId, const AutoTarget &target, bool all = false);

    /// Removes the selected points of every lane. One undo step. False if none were.
    bool deleteSelectedAutoPoints();
    bool hasSelectedAutoPoints() const noexcept;
    void clearAutoSelection() noexcept;

    /**
     * @brief Replaces what a lane has between @p from and @p to by @p points (sorted, within that
     *        range): what a pass of writing recorded. No undo step of its own (pushUndo() first).
     */
    void writeAutomation(uint64_t trackId, const AutoTarget &target, int64_t from, int64_t to, const std::vector<AutoPoint> &points);

    /// Turns a lane off or on (its On/Off button in the track header): off, it's kept and drawn
    /// gray, but doesn't play. One undo step.
    void setAutoLaneOff(uint64_t trackId, const AutoTarget &target, bool off);

    /// A track's lane shows no automation (Display Off, ⌃⇧Y), or shows its parameter again.
    void setAutoDisplayOff(uint64_t trackId, bool off) noexcept;

    /// The track automation under a region, moved with it (Settings › Automation › Move Track
    /// Automation with Regions).
    struct AutoMove
    {
        uint64_t fromTrack { 0 }, toTrack { 0 };
        int64_t start { 0 }, end { 0 }; ///< What goes: the region's span (and its trails)
        int64_t shift { 0 };            ///< How far
    };

    /// Whether there are points to move in any of @p moves.
    bool automationUnder(const std::vector<AutoMove> &moves) const noexcept;

    /**
     * @brief Moves (or copies) the track automation of @p moves: what was there goes (unless
     *        copied), and replaces what's where it lands, which comes back after it over @p ramp
     *        frames. Parameters the other track doesn't have stay. No undo step of its own.
     */
    void moveAutomation(const std::vector<AutoMove> &moves, bool copy, int64_t ramp);

    /// What @p target is called on a track ("Volume", "Send to Bus 1", "Channel EQ: Gain").
    std::string autoName(const Track &track, const AutoTarget &target) const;

    /// A value of @p target (normalized) as the control shows it ("-3.2 dB", "L 23", "On").
    std::string autoText(const Track &track, const AutoTarget &target, float value) const;

    /// What @p target's control is set to now (normalized): the value a lane with no points has. -1 if it's gone.
    float autoControlValue(const Track &track, const AutoTarget &target) const;

    /// Sets @p target's control (normalized): the fader, the knob, the plug-in's parameter.
    void setAutoControlValue(uint64_t trackId, const AutoTarget &target, float value);

    /// Whether @p target moves in steps (mute, stepped parameters): no lines between its points.
    bool autoStepped(const Track &track, const AutoTarget &target) const;

    /// What a track's automation can move: volume, pan, mute, each send, each plug-in's parameters.
    std::vector<AutoTarget> autoTargets(const Track &track) const;

    /// The plug-in (or instrument, slot 0) a Plugin target is about, and its parameter's index (-1: gone).
    ParamSource *autoSource(const Track &track, const AutoTarget &target, int *index = nullptr) const;

    /* ---------------------------------------- Flex (Flex.cpp) ----------------------------------- */

    /// The Tracks area's Flex view (⌘F): the tracks' Flex buttons and menus, the regions' markers.
    bool flexView() const noexcept { return m_state.flexView; }
    void setFlexView(bool shown) noexcept;

    /// The Track Flex button of the tracks @p ids (the first time: Automatic picks a mode). An undo step.
    void setTrackFlex(const std::vector<uint64_t> &ids, bool on);

    /// Sets their Flex mode (and turns Flex on, unless it's Off). @p automatic: Logic's Flex Time -
    /// Automatic, the mode its audio asks for (analysed now). An undo step.
    void setFlexMode(const std::vector<uint64_t> &ids, FlexMode mode, bool automatic = false);

    /// The mode Automatic picks for a track: from its first audio region's source.
    FlexMode automaticFlexMode(const Track &track);

    void setFlexParams(uint64_t trackId, const FlexParams &params, bool undo = true);

    /// What finds transients and pitch and renders flexed audio (the main thread's).
    FlexCache &flexCache() const noexcept { return m_flexCache; }

    /// A region's transients that count for its track's mode, in source frames (Polyphonic's
    /// Complex: weaker ones too). Empty while they're being found (@p wait: found now).
    std::vector<int64_t> regionTransients(const Track &track, const Region &region, bool wait = false) const;

    /**
     * @brief The quantize markers of an audio region with Flex: its transients moved to the grid
     *        of its Quantize (Q-Swing, Q-Strength and Q-Range too), as Logic quantizes audio. Not
     *        kept in the region: they follow its Quantize and where it is. With the region's edges
     *        as anchors (unless it has its own).
     */
    std::vector<FlexMarker> quantizeMarkers(const Track &track, const Region &region, bool wait = false) const;

    /// Whether a region's quantize markers follow the groove track (its track matches it) rather than its Quantize.
    bool matchesGroove(const Track &track) const noexcept
    {
        return track.matchGroove && !track.groove && std::any_of(m_state.tracks.begin(), m_state.tracks.end(), [](const Track &t){ return t.groove; });
    }

    /// The markers a region plays with: its own (followed: Flex & Follow's), and its quantize ones where they don't clash.
    std::vector<FlexMarker> playedMarkers(const Track &track, const Region &region, bool wait = false) const;

    /// A region's own markers, as Flex & Follow stretches them, with its markers (computed): what quantizing starts from.
    std::vector<FlexMarker> baseMarkers(const Track &track, const Region &region, bool wait = false) const;

    /* ------------------------------------- Smart Tempo (SmartTempo.cpp) ------------------------------------ */

    TempoMode tempoMode() const noexcept { return m_state.tempoMode; }
    void setTempoMode(TempoMode mode) noexcept;
    bool followImported() const noexcept { return m_state.followImported; }
    void setFollowImported(bool on) noexcept;

    /// An audio region's tempo: as set by hand, or as Smart Tempo found it in its audio. 0: it has
    /// no steady beat, or it's being found (@p wait: found now).
    double regionTempo(const Region &region, bool wait = false) const;

    /// Where a bar of a region's audio starts (Smart Tempo's, or as set by hand), in its source's
    /// frames. -1: unknown.
    int64_t regionDownbeat(const Region &region, bool wait = false) const;

    /**
     * @brief The Smart Tempo Editor's Set Downbeat: where a bar of the region's audio starts (its
     *        source's frames; -1: as Smart Tempo finds it). Unless the project keeps its tempo
     *        (Keep) or the region follows it (Flex & Follow, which places its bars itself), the
     *        region moves to have its downbeat on the nearest bar, as Logic's does. An undo step
     *        unless @p undo is false.
     */
    void setRegionDownbeat(uint64_t regionId, int64_t downbeat, bool undo = true);

    /// The Smart Tempo Editor's Reset: the region's tempo and downbeat as Smart Tempo finds them. An undo step.
    void resetRegionTempo(uint64_t regionId);

    /// The tempo and downbeat Smart Tempo found in a region's audio (not those set by hand). Null
    /// while it's being found (@p wait: found now).
    const TempoAnalysis *detectedTempo(const Region &region, bool wait = false) const;

    /// Sets regions' tempo by hand (0: as Smart Tempo finds it). An undo step unless @p undo is
    /// false (a drag: the step was pushed when it started).
    void setRegionTempo(const std::vector<uint64_t> &ids, double bpm, bool undo = true);

    /**
     * @brief Flex & Follow (Logic's): audio regions stretched by Flex from their tempo to the
     *        project's, moved and resized with it. On, their track's Flex is turned on (its mode
     *        picked if it had none) and they get as long as their audio is at the project's tempo.
     *        An undo step.
     */
    void setFlexFollow(const std::vector<uint64_t> &ids, FlexFollow follow);

    /// Flex & Follow's markers: the region's beats (On: only its ends) where they play at the
    /// project's tempo, in its content's frames as if it had no markers of its own. Computed, not kept.
    std::vector<FlexMarker> followMarkers(const Track &track, const Region &region, bool wait = false) const;

    /**
     * @brief Tempo › Apply Region Tempo to Project Tempo (Logic's): the project takes an audio
     *        region's tempo, and the region moves (unless locked) to have its downbeat on the
     *        nearest bar. An undo step. False if the region has no tempo.
     */
    bool applyRegionTempo(uint64_t regionId);

    /// Tempo › Apply Project Tempo to Region: the regions' tempo set to the project's (with Flex &
    /// Follow they then play as recorded). An undo step.
    void applyProjectTempoToRegions(const std::vector<uint64_t> &ids);

    /**
     * @brief What Smart Tempo does with an audio file just imported as @p regionId, @p tempo found
     *        while it was read: Adapt (Auto: if nothing else in the project keeps time) applies its
     *        tempo to the project; Keep sets it to Flex & Follow if Project Settings say so.
     * @return Whether the project's tempo changed.
     */
    bool smartTempoImport(uint64_t regionId, const TempoAnalysis &tempo);

    /// Its warp: where each frame of its content comes from in its source (as recorded without Flex).
    Warp regionWarp(const Track &track, const Region &region, bool wait = false) const;

    /// Whether a region plays flexed: on a track with Flex, its Flex on, an audio region.
    static bool Flexed(const Track &track, const Region &region) noexcept
    {
        return track.flexActive() && region.flex && region.source && !region.takeFolder() && !region.midi;
    }

    /// Flex Pitch: a region's notes (its own edits, or as detected), in source frames. Empty while
    /// the pitch is being found.
    std::vector<FlexNote> pitchNotes(const Region &region, bool wait = false) const;

    /// The same, as they sound: with the region's Pitch Correction and Scale Quantize.
    std::vector<FlexNote> soundingNotes(const Region &region, bool wait = false) const;

    /// What a flexed region plays, as rendered (null while it's rendered, or if it plays as recorded).
    FlexCache::Rendered flexAudio(const Track &track, const Region &region, bool wait = false) const;

    /// Replaces a region's flex markers (sorted, anchors added at its edges the first time). An
    /// undo step unless @p undo is false (a drag: the step was pushed when it started).
    void setFlexMarkers(uint64_t regionId, std::vector<FlexMarker> markers, bool undo = true);

    /// Deletes the region's flex markers: all of them (and its Quantize), or only those made by hand.
    void deleteFlexMarkers(uint64_t regionId, bool manualOnly);

    /// Splits the regions at their transient markers (Logic's Slice at Transient Markers).
    void sliceAtTransients(const std::vector<uint64_t> &ids);

    /// Replaces a region's Flex Pitch notes (as edited). An undo step unless @p undo is false.
    void setPitchNotes(uint64_t regionId, std::vector<FlexNote> notes, bool undo = true);

    /// Logic's Create MIDI Track from Flex Pitch Data: a software instrument track under the
    /// audio track, a MIDI region for each of its regions with their notes. Its id (0: no notes).
    uint64_t createMidiFromFlexPitch(uint64_t trackId);

    /// The control bar's Varispeed (not an undo step).
    const Varispeed &varispeed() const noexcept { return m_state.varispeed; }
    void setVarispeed(const Varispeed &v) noexcept;

    /* ------------------------------------------ Cycle ------------------------------------------ */

    void setCycle(bool enabled, int64_t start, int64_t end) noexcept;

    /// Turns the cycle on, from the start of the first selected region to the end of the last one.
    bool setCycleBySelection() noexcept;

    /* ------------------------------------------- Undo ------------------------------------------ */

    /// Remembers the current state as an undo step. Call it before changing regions or tracks by
    /// hand. Its name (Undo History) says what changed, found by comparing the states (@p name: given).
    void pushUndo(const std::string &name = {});
    bool canUndo() const noexcept { return !m_undo.empty(); }
    bool canRedo() const noexcept { return !m_redo.empty(); }
    void undo();
    void redo();

    /// A step of the Undo History: what it did and when, oldest first.
    struct UndoStep
    {
        std::string name;
        std::chrono::system_clock::time_point time;
        bool done { true }; ///< Done (undo undoes it), or undone (redo does it again)
    };

    /// The steps that can be undone, then those that can be redone.
    std::vector<UndoStep> undoHistory() const;

    /// How many steps are done (the first ones of undoHistory()).
    size_t undoneTo() const noexcept { return m_undo.size(); }

    /// Undoes or redoes until the first @p done steps of undoHistory() are done (a click in the Undo History).
    void undoTo(size_t done);

    /// Forgets every step (Edit › Delete Undo History): nothing can be undone or redone.
    void clearUndoHistory();

    /// What a step changed, as Logic names it ("Move Regions"): @p before and @p after compared.
    static std::string DescribeChange(const ProjectState &before, const ProjectState &after);

    /// The name of the step undo would undo ("Move Regions"), empty if none.
    std::string undoName() const;
    std::string redoName() const;

    /* ----------------------------------------- Note Pad ---------------------------------------- */

    /// The project's notes (Note Pad › Project). Not an undo step.
    void setNotes(const std::string &text);

    /// A track's notes (Note Pad › Track). Not an undo step.
    void setTrackNotes(uint64_t trackId, const std::string &text);

    /* ---------------------------------------- Screensets --------------------------------------- */

    /// The screensets, changed in place by the window (not an undo step, nor an unsaved change).
    std::map<int, Screenset> &screensets() noexcept { return m_state.screensets; }
    int screenset() const noexcept { return m_state.screenset; }
    void setScreenset(int number) noexcept { m_state.screenset = number; }

    /// The screensets as they were when the project was opened or saved (Revert to Saved).
    const std::map<int, Screenset> &savedScreensets() const noexcept { return m_savedScreensets; }

    /* ------------------------------------------- File ------------------------------------------ */

    const std::filesystem::path &path() const noexcept { return m_path; }
    std::string name() const;
    bool dirty() const noexcept { return m_dirty; }

    /// Something that isn't in the model changed (a plug-in's parameter or state): saving it is asked for.
    void markDirty() noexcept;

    /**
     * @brief Writes the project file at @p path, inside its project folder (the folder @p path is
     *        in), like Logic's: the audio it uses goes in the folder's Audio Files (copied from
     *        elsewhere, recordings of unsaved projects moved), and a Bounces folder is made.
     */
    bool save(const std::filesystem::path &path, std::string &error);

    /// Where the project file goes when the user chooses @p chosen ("~/Music/Song.levels"): in a
    /// folder of its name ("~/Music/Song/Song.levels"), unless @p chosen already is in one.
    static std::filesystem::path FileInFolder(const std::filesystem::path &chosen);

    /// The project file of a project folder (its name + .levels, or the only .levels in it), or
    /// @p path itself if it isn't a folder. Empty: a folder without one.
    static std::filesystem::path ResolveProjectPath(const std::filesystem::path &path);

    static constexpr const char *AudioFolder { "Audio Files" }, *BouncesFolder { "Bounces" };

    /**
     * @brief Reads a project file and its audio. Slow, and touches nothing of a Project: meant for
     *        a worker thread. Audio files that can't be read are listed in @p warnings and their
     *        regions left out.
     */
    static bool ReadFile(const std::filesystem::path &path, ProjectState &out, std::string &error, std::vector<std::string> &warnings);

    /// Replaces everything (a file just read, or a new project) and forgets the undo history.
    void reset(ProjectState state, const std::filesystem::path &path);

    /* ------------------------------------------ Engine ----------------------------------------- */

    /// What the engine plays. @p complete: flexed audio is rendered now if it isn't yet (bounces).
    std::unique_ptr<MixSnapshot> makeSnapshot(bool complete = false) const;

    /// Tells the views (and marks the project as changed unless only the selection did).
    void changed(uint32_t changes) noexcept;

    /// Generates the notes of the Drummer regions whose settings, length, place or time signature
    /// changed since they were last generated (called by changed(), before anyone hears of it).
    void syncDrummers() noexcept;

    CZ::CZSignal<uint32_t> onChanged;

    static constexpr const char *Extension { ".levels" };

private:
    void syncParams() noexcept;
    void sortRegions(Track &track) noexcept;
    /// An audio recording on its track: a region, or takes of a take folder. Its id.
    uint64_t addTakes(const Recording &recording);
    uint64_t addMidiRecording(const Recording &recording); ///< addRecordings(): a MIDI recording
    /// Moves @p region (unless locked) to have its downbeat on the nearest bar (its tempo the project's).
    void alignDownbeat(Track &track, Region &region);
    std::string m_compUndoName; // Duplicate Comp's undo step (it's newComp())
    /// Splits the region @p index of @p track at @p frame (inside it): the right piece is a new region after it.
    bool splitRegion(Track &track, size_t index, int64_t frame);
    void cutUnder(Track &track, const std::vector<uint64_t> &ids);
    void restore(ProjectState &&state);
    /// After the tempo changed (it was @p before): MIDI regions, regions following the tempo,
    /// automation and the cycle keep their place in bars and beats.
    void retime(const TimeMap &before) noexcept;
    /// Moves what's from @p from on (frames: regions starting there, automation, markers and
    /// sections from the tick) @p ticks later (earlier if negative), in bars and beats.
    void shiftTime(int64_t fromTick, int64_t ticks, bool sections);
    mutable TimeMap m_timeMap;
    struct TimeKey { int rate; double tempo; int num, den; std::vector<TempoChange> tempos; std::vector<SignatureChange> signatures;
                     bool operator==(const TimeKey &) const = default; };
    mutable TimeKey m_timeKey { 0, 0.0, 0, 0, {}, {} };

    ProjectState m_state;
    uint64_t m_selectedTrack { 0 };
    uint64_t m_soloRegion { 0 };
    bool m_linking { false };
    std::vector<uint64_t> m_moreTracks; ///< Selected with the selected one
    /// After tracks moved, came or went: the stacks' subtracks right under their main tracks (one
    /// moved out of the range leaves; a track moved between subtracks joins), and a summing stack's
    /// subtracks going to its bus (those leaving to Stereo Out).
    void fixStacks();
    /// Puts a track in a stack (0: none), a summing stack's bus as its output (Stereo Out leaving one).
    void setTrackStack(Track &t, uint64_t stack); ///< Changing a channel's group mates (they don't link back)
    uint64_t m_nextId { 1 };
    std::filesystem::path m_path;
    bool m_dirty { false };
    /// A state of the history, with the step that goes from it to the next one (undo) or came to
    /// it from the one before (redo): its time, and its name if it was given.
    struct UndoState
    {
        ProjectState state;
        std::chrono::system_clock::time_point time;
        std::string name;
    };

    std::vector<UndoState> m_undo, m_redo;
    int m_undoHeld { 0 }; ///< importMidi(): one step for many changes
    std::map<int, Screenset> m_savedScreensets;
    std::vector<Region> m_clipboard;
    std::vector<std::string> m_pluginErrors;
    mutable FlexCache m_flexCache;
    /// What a region plays in the snapshot: itself, or with its flexed audio as its source.
    Region flexedRegion(const Track &track, const Region &region, bool complete) const;
    void loadPlugins(std::vector<PluginSlot> &slots);
    void loadInstrument(Track &track);

    /// Removes the lanes of what's gone from a track: a send, or a plug-in (@p target's kind and id,
    /// every parameter). What showed them shows Volume.
    void dropAutomation(Track &track, const AutoTarget &target) noexcept;
};

}

#endif
