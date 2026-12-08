#ifndef LV_PROJECT_H
#define LV_PROJECT_H

#include <Audio/Engine.h>
#include <Audio/Source.h>
#include <CZ/Core/CZObject.h>
#include <CZ/Core/CZSignal.h>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace LV
{

inline constexpr float DefaultTrackHeight { 64.f }, MinTrackHeight { 48.f }, MaxTrackHeight { 400.f };

/// A piece of a Source placed on a track. Times in frames at the project's rate.
struct Region
{
    uint64_t id { 0 };
    std::shared_ptr<const Source> source;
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
 * @brief A channel: an audio track (a lane of regions in the Tracks area) or an aux (a channel
 *        of the Mixer playing a bus, like Logic's).
 */
struct Track
{
    enum class Kind : uint8_t { Audio, Aux };

    uint64_t id { 0 };
    Kind kind { Kind::Audio };
    std::string name;
    bool stereo { false };            ///< Its format (input slot's button): mono or stereo
    Route input { Route::Device, 0 }; ///< Audio tracks: what they'd record (not used yet). Auxes: the bus they play
    Route output { Route::Master, 0 };
    int color { 0 };        ///< Index into the track color palette
    float gainDb { 0.f };   ///< MinGainDb … MaxGainDb
    float pan { 0.f };      ///< -1 … 1
    bool mute { false }, solo { false };
    float height { DefaultTrackHeight }; ///< Of its lane in the Tracks area, in points
    std::vector<Region> regions; ///< Sorted by position
    std::vector<PluginSlot> plugins; ///< Inserts, in the order the audio goes through them
    std::vector<Send> sends;
    std::shared_ptr<ChannelParams> params { std::make_shared<ChannelParams>() };

    Region *region(uint64_t regionId) noexcept;
    bool aux() const noexcept { return kind == Kind::Aux; }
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
        Everything = 0x3FF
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

    /// The selected channel if it's an audio track (an aux can be selected too, in the Mixer).
    Track *selectedAudioTrack() noexcept;
    int trackIndex(uint64_t id) const noexcept;
    Track *selectedTrack() noexcept { return track(m_selectedTrack); }
    uint64_t selectedTrackId() const noexcept { return m_selectedTrack; }
    void selectTrack(uint64_t id) noexcept;

    int sampleRate() const noexcept { return m_state.sampleRate; }
    double tempo() const noexcept { return m_state.tempo; }
    void setTempo(double bpm) noexcept;
    void setSignature(int num, int den) noexcept;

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

    Track &addTrack(const std::string &name = {});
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
    void setPluginBypass(uint64_t trackId, uint64_t slotId, bool bypass) noexcept;

    /// What the plug-ins asked to be done on the main thread. Call it often.
    void idlePlugins();

    /// The plug-ins of the last file opened that couldn't be loaded ("name: why"). Cleared by reading it.
    std::vector<std::string> takePluginErrors() noexcept { return std::move(m_pluginErrors); }

    /* ----------------------------------------- Regions ----------------------------------------- */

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

    bool save(const std::filesystem::path &path, std::string &error);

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
    std::vector<Region> m_clipboard;
    std::vector<std::string> m_pluginErrors;
    void loadPlugins(std::vector<PluginSlot> &slots);
};

}

#endif
