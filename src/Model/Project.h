#ifndef LV_PROJECT_H
#define LV_PROJECT_H

#include <Audio/Engine.h>
#include <Audio/Source.h>
#include <CZ/Core/CZObject.h>
#include <CZ/Core/CZSignal.h>
#include <filesystem>
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace LV
{

struct MidiFileData;

inline constexpr float DefaultTrackHeight { 64.f }, MinTrackHeight { 48.f }, MaxTrackHeight { 400.f };
inline constexpr float AutoLaneMinHeight { 86.f }; ///< Lanes while automation is shown (their headers have one more row)

/**
 * @brief A region: a piece of a Source on an audio track, or notes on a software instrument track
 *        (a MIDI region). Times in frames at the project's rate.
 *
 * A MIDI region plays its content (its notes, placed in ticks from the content's start) from
 * @p offset on, like an audio region plays its source: trimming its start hides notes instead of
 * moving them.
 */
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

    int64_t end() const noexcept { return position + length; }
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
    enum class Kind : uint8_t { Audio, Aux, Instrument };

    uint64_t id { 0 };
    Kind kind { Kind::Audio };
    std::string name;
    bool stereo { false };            ///< Its format (input slot's button): mono or stereo
    Route input { Route::Device, 0 }; ///< Audio tracks: what they record. Auxes: the bus they play
    Route output { Route::Master, 0 };
    int color { 0 };        ///< Index into the track color palette
    float gainDb { 0.f };   ///< MinGainDb … MaxGainDb
    float pan { 0.f };      ///< -1 … 1
    bool mute { false }, solo { false };
    bool recordEnabled { false };   ///< Armed (R): Record records their input (audio tracks) or what MIDI keyboards play (instrument tracks)
    bool inputMonitoring { false }; ///< Their input is heard (I): MIDI keyboards play instrument tracks with it even if they aren't selected
    float height { DefaultTrackHeight }; ///< Of its lane in the Tracks area, in points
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

    AutoLane *lane(const AutoTarget &target) noexcept;
    const AutoLane *lane(const AutoTarget &target) const noexcept { return const_cast<Track*>(this)->lane(target); }

    /// Whether it has points of automation for @p target.
    bool automates(const AutoTarget &target) const noexcept { const AutoLane *l { lane(target) }; return l && !l->points.empty(); }

    Region *region(uint64_t regionId) noexcept;
    bool aux() const noexcept { return kind == Kind::Aux; }
    bool instrumentTrack() const noexcept { return kind == Kind::Instrument; }

    /// Audio tracks with an input and software instrument tracks: they can record (and show R and I).
    bool canRecord() const noexcept { return recordsAudio() || kind == Kind::Instrument; }

    /// Audio tracks with an input: they record the audio interface.
    bool recordsAudio() const noexcept { return kind == Kind::Audio && input.kind == Route::Device; }

    /// Whether a region can go on it: audio ones on audio tracks, MIDI ones on instrument tracks.
    bool takes(const Region &r) const noexcept { return kind == Kind::Instrument ? r.midi : kind == Kind::Audio && !r.midi; }
};

/// What undo and redo restore, and what a project file holds.
struct ProjectState
{
    int sampleRate { 48000 };
    double tempo { 120.0 };
    int sigNum { 4 }, sigDen { 4 };
    std::vector<Track> tracks;
    std::vector<Track> auxes; ///< In the Mixer, after the tracks
    float masterGainDb { 0.f };
    std::vector<PluginSlot> masterPlugins;
    bool cycle { false };
    int64_t cycleStart { 0 }, cycleEnd { 0 };
    bool autoView { false }; ///< Automation shown in the Tracks area (A)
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
        Everything = 0xFFF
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

    /// MIDI time: frames in a tick at the tempo, and the conversions.
    double framesPerTick() const noexcept { return m_state.sampleRate * 60.0 / (m_state.tempo * double(Ppq)); }
    int64_t ticksToFrames(int64_t ticks) const noexcept { return int64_t(std::llround(double(ticks) * framesPerTick())); }
    int64_t framesToTicks(int64_t frames) const noexcept { return int64_t(std::llround(double(frames) / framesPerTick())); }

    /// Frames in a beat (the signature's denominator) and in a bar.
    double framesPerBeat() const noexcept { return m_state.sampleRate * 60.0 / m_state.tempo * 4.0 / m_state.sigDen; }
    double framesPerBar() const noexcept { return framesPerBeat() * m_state.sigNum; }

    /// Where the last region stops sounding (loops included).
    int64_t length() const noexcept;

    /// The project's end, where loops with no region after them stop: the bar after the last
    /// region's end, and never before MinEndBars bars.
    int64_t loopLimit() const noexcept;

    /// Where @p region stops sounding: its end, or if it's looped, the next region of @p track (or loopLimit()).
    int64_t soundingEnd(const Track &track, const Region &region) const noexcept;

    static constexpr int MinEndBars { 128 };

    std::shared_ptr<ChannelParams> masterParams { std::make_shared<ChannelParams>() };

    /* ----------------------------------------- Tracks ------------------------------------------ */

    /// An audio track, or a software instrument track playing the built-in @p patch (default: Electric Piano).
    Track &addTrack(const std::string &name = {}, Track::Kind kind = Track::Kind::Audio, const std::string &patch = {});
    void removeTrack(uint64_t id);
    void renameTrack(uint64_t id, const std::string &name);
    void moveTrack(uint64_t id, int toIndex);

    /// The height of a track's lane (every track's with @p all). Not an undo step.
    void setTrackHeight(uint64_t id, float height, bool all = false) noexcept;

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
        std::shared_ptr<const Source> source;
        int64_t position { 0 };
        bool midi { false };
        std::vector<Note> notes; ///< MIDI: ticks from the region's start
        int64_t length { 0 };    ///< MIDI: the region's
    };

    /// Recordings as new regions (selected; what they cover on their tracks is cut away). One undo step.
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

    /// Loads a plug-in and adds it after the channel's other inserts. 0 (and @p error) if it can't be loaded.
    uint64_t addPlugin(uint64_t trackId, const PluginInfo &info, std::string &error);
    void removePlugin(uint64_t trackId, uint64_t slotId);

    /// Loads a plug-in in place of the insert @p slotId (same position, same bypass). The new
    /// slot's id (another one: its window is another), 0 (and @p error) if it can't be loaded.
    uint64_t replacePlugin(uint64_t trackId, uint64_t slotId, const PluginInfo &info, std::string &error);
    void setPluginBypass(uint64_t trackId, uint64_t slotId, bool bypass) noexcept;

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

    /* ---------------------------------------- Automation --------------------------------------- */

    /// Whether the Tracks area shows automation (A): on the tracks' lanes, and their sub-lanes.
    bool autoView() const noexcept { return m_state.autoView; }
    void setAutoView(bool shown) noexcept;

    /// How tall a track is in the Tracks area: its lane, and its sub-lanes while they're shown.
    float trackSpan(const Track &track) const noexcept
    {
        return laneHeight(track) * (1.f + (m_state.autoView && track.autoSubLanesOpen ? float(track.autoSubLanes.size()) : 0.f));
    }

    /// The height of a track's lane, and of each of its sub-lanes: its height, at least what fits
    /// the automation row of its header while automation is shown.
    float laneHeight(const Track &track) const noexcept
    {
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

    /// A track's lane shows no automation (Display Off, ⇧⌘Y), or shows its parameter again.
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

    /* ------------------------------------------ Cycle ------------------------------------------ */

    void setCycle(bool enabled, int64_t start, int64_t end) noexcept;

    /// Turns the cycle on, from the start of the first selected region to the end of the last one.
    bool setCycleBySelection() noexcept;

    /* ------------------------------------------- Undo ------------------------------------------ */

    /// Remembers the current state as an undo step. Call it before changing regions or tracks by hand.
    void pushUndo();
    bool canUndo() const noexcept { return !m_undo.empty(); }
    bool canRedo() const noexcept { return !m_redo.empty(); }
    void undo();
    void redo();

    /* ------------------------------------------- File ------------------------------------------ */

    const std::filesystem::path &path() const noexcept { return m_path; }
    std::string name() const;
    bool dirty() const noexcept { return m_dirty; }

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

    std::unique_ptr<MixSnapshot> makeSnapshot() const;

    /// Tells the views (and marks the project as changed unless only the selection did).
    void changed(uint32_t changes) noexcept;

    CZ::CZSignal<uint32_t> onChanged;

    static constexpr const char *Extension { ".levels" };

private:
    void syncParams() noexcept;
    void sortRegions(Track &track) noexcept;
    void cutUnder(Track &track, const std::vector<uint64_t> &ids);
    void restore(ProjectState &&state);

    ProjectState m_state;
    uint64_t m_selectedTrack { 0 };
    uint64_t m_nextId { 1 };
    std::filesystem::path m_path;
    bool m_dirty { false };
    std::vector<ProjectState> m_undo, m_redo;
    int m_undoHeld { 0 }; ///< importMidi(): one step for many changes
    std::vector<Region> m_clipboard;
    std::vector<std::string> m_pluginErrors;
    void loadPlugins(std::vector<PluginSlot> &slots);
    void loadInstrument(Track &track);

    /// Removes the lanes of what's gone from a track: a send, or a plug-in (@p target's kind and id,
    /// every parameter). What showed them shows Volume.
    void dropAutomation(Track &track, const AutoTarget &target) noexcept;
};

}

#endif
