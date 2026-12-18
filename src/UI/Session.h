#ifndef LV_SESSION_H
#define LV_SESSION_H

#include <Audio/Engine.h>
#include <Model/Project.h>
#include <Model/Settings.h>
#include <UI/ToolKind.h>
#include <CZ/Core/CZObject.h>
#include <CZ/Core/CZSignal.h>
#include <CZ/Core/CZTimer.h>
#include <CZ/skia/core/SkRect.h>
#include <array>
#include <bitset>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace CZ { class CZInputEvent; }

namespace CZ { class RImage; }

namespace LV
{

/// What a meter shows for a channel: levels falling at a steady rate, peaks held for a moment.
struct Level
{
    float db[2] { -120.f, -120.f };
    float hold[2] { -120.f, -120.f };
    float holdAge[2] { 0.f, 0.f };
    float maxDb { -120.f }; ///< The highest peak since it was last cleared (the peak box of a strip)

    void feed(ChannelParams &params, float dt) noexcept;
};

/// An item of a menu a view asks for (empty title: a divider).
struct MenuItem
{
    std::string title {};
    std::function<void()> run {};
    bool enabled { true }, checked { false };
    std::shared_ptr<CZ::RImage> icon {}; ///< Before the title (the Tool menu's tools)
    std::string shortcut {};             ///< At the end, its key
    std::vector<MenuItem> submenu {};    ///< Not empty: it opens these while hovered (run isn't used)
};

/**
 * @brief What every view shares: the project, the engine playing it, the transport, the zoom and
 *        scroll of the Tracks area, and the meters' levels.
 *
 * Views change the project or the view state here and listen to the signals: none of them knows
 * about the others.
 */
class Session final : public CZ::CZObject
{
public:
    Session() noexcept;
    ~Session() noexcept;

    Project project;
    Engine engine;
    Settings settings; ///< Read at startup
    MidiInput midi;    ///< MIDI keyboards: they play the selected track's instrument

    /// A window of the app became active (focused) or stopped being. While one is, the engine
    /// keeps the buffer size of the settings (see Engine::setLowLatency()).
    static void SetWindowActive(const void *window, bool active) noexcept;

    /// Starts (or restarts) the engine at the project's rate with the devices of the settings.
    bool startEngine() noexcept;

    /// After the settings changed: saves them and restarts the engine if its devices or buffer did.
    void applySettings() noexcept;

    /* ---------------------------------------- Transport ---------------------------------------- */

    bool playing() const noexcept { return engine.playing(); }
    void play() noexcept;
    void stop() noexcept;
    void togglePlay() noexcept { playing() ? stop() : play(); }
    int64_t playhead() const noexcept { return engine.position(); }
    void locate(int64_t frame) noexcept;

    /// While a bounce renders, the engine plays nothing: a plug-in can only be rendered by one
    /// thread at a time. Turning it off gives the project back to the engine.
    void setBouncing(bool bouncing) noexcept;
    bool bouncing() const noexcept { return m_bouncing; }

    /// Stop: once stops, twice goes back to the start (or the cycle's start).
    void stopOrReturn() noexcept;

    /* ---------------------------------------- Recording ---------------------------------------- */

    /// The audio recorded from an input so far. Shared by the takes of the tracks recording the
    /// same input (in the same format): recorded and saved once, a file for all of them.
    struct TakeAudio
    {
        explicit TakeAudio(int channels) noexcept : samples { channels } {}
        RecordedAudio samples;
        std::vector<std::pair<float, float>> peaks; ///< Lowest and highest sample of each TakeBlock frames
    };

    /// What's being recorded on a track: what the audio thread passed so far. Audio, or the
    /// notes played on a software instrument track (midi).
    struct Take
    {
        uint64_t trackId { 0 };
        std::shared_ptr<RecordBuffer> buffer;       ///< Shared by the tracks recording the same input (see TakeAudio)
        std::shared_ptr<TakeAudio> audio;           ///< Shared along with buffer
        int64_t start { -1 };                       ///< On the timeline (-1: nothing yet)
        int64_t frames() const noexcept { return audio ? audio->samples.frames() : 0; }

        // MIDI
        struct LiveNote
        {
            int64_t start { 0 }, end { -1 }; ///< Timeline frames, as played (end -1: still held)
            uint8_t pitch { 60 }, velocity { 100 };
        };

        bool midi { false };
        int64_t from { 0 };          ///< Where the recording started (start, once the count-in is over)
        std::vector<LiveNote> notes;
        bool sustain { false };      ///< The pedal is down
        std::bitset<128> sustained;  ///< Keys let go while it was
    };

    static constexpr int TakeBlock { 256 };

    /**
     * @brief Records the record enabled tracks (or, with none, the selected audio track) from the
     *        playhead, after the count-in if it's on. While playing, recording starts right away.
     * @return False if no track can record.
     */
    bool record() noexcept;
    bool recording() const noexcept { return m_recording; }

    /// Counting in before recording.
    bool countingIn() const noexcept { return m_recording && engine.countIn() > 0; }

    const std::vector<Take> &takes() const noexcept { return m_takes; }

    /**
     * @brief Where a take being recorded is shown: in cycle mode (Logic's cycle recording), only
     *        the pass going on, from the cycle's start. @p skip: the frames recorded before it.
     */
    int64_t passStart(const Take &take, int64_t &skip) const noexcept;

    /// Cycle recording, gone round: the pass recorded before the one going on (where it starts,
    /// the frames before it, its length). False if there's none, or it's MIDI.
    bool previousPass(const Take &take, int64_t &start, int64_t &skip, int64_t &length) const noexcept;

    /// Recording in cycle mode, and it went round the cycle already.
    bool cycleWrapped() const noexcept { return m_recording && m_recWrapped; }

    /// Whether a track's input is heard: its I is on (R alone doesn't), with software monitoring on
    /// for audio tracks. Instrument tracks: MIDI keyboards play them even if they aren't selected.
    bool monitors(const Track &track) const noexcept;

    /// The track that records when none is record enabled: the selected one, if it can.
    uint64_t focusedRecordTrack() const noexcept;

    void toggleMetronome() noexcept;
    /// Saves the metronome's settings and gives them to the engine (after changing settings.click*).
    void applyMetronome() noexcept;
    void toggleCountIn() noexcept;
    void setCountInBars(int bars) noexcept;

    /**
     * @brief The Tuner (the control bar's tuning fork, Logic's): while shown, the selected audio
     *        track's input goes to it (its input device opened). Mute: that input isn't heard.
     */
    void setTunerShown(bool shown) noexcept;
    bool tunerShown() const noexcept { return m_tunerShown; }
    void setTunerMute(bool mute) noexcept;
    bool tunerMute() const noexcept { return m_tunerMute; }
    /// The track the Tuner listens to: the selected audio track, if it records an input.
    const Track *tunerTrack() const noexcept;
    CZ::CZSignal<> onTunerChanged; ///< Shown, muted, or another track

    /// Something went wrong that the user should know (the window shows it).
    std::function<void(const std::string &title, const std::string &message)> alert;

    /* ------------------------------------- Tracks area view ------------------------------------ */

    double pxPerSecond { 24.0 };
    double scrollX { 0.0 }, scrollY { 0.0 }; ///< In points
    bool snap { true };

    /// The Tracks area's tools: the Left-click one, the Control-click one (⌃ held when pressing)
    /// and the Right-click one (when the right button is assignable to a tool, see Settings).
    Tool leftTool { Tool::Pointer }, cmdTool { Tool::Marquee }, rightTool { Tool::Pencil };
    Tool tool(ToolSlot slot) const noexcept { return slot == ToolSlot::Left ? leftTool : slot == ToolSlot::Command ? cmdTool : rightTool; }

    /**
     * @brief Catch (Logic's): the Tracks area and the Piano Roll follow the playhead, turning the
     *        page when it reaches their right end. Scrolling one by hand while playing turns its
     *        Catch off; starting playback or moving the playhead turns both on (as Settings ›
     *        General › Catch say).
     */
    bool catchTracks { true }, catchEditor { true };
    void setCatch(bool editor, bool on) noexcept;
    CZ::CZSignal<> onCatchChanged;

    /// The settings changed (the Settings window): views that show them update.
    CZ::CZSignal<> onSettingsChanged;

    /// The Marquee tool's selection: a range of time on some tracks (Logic's). Empty: none.
    struct Marquee
    {
        int64_t from { 0 }, to { 0 };
        std::vector<uint64_t> tracks;
        bool empty() const noexcept { return to <= from || tracks.empty(); }
    };

    Marquee marquee;
    CZ::CZSignal<> onMarqueeChanged;
    void setMarquee(Marquee m) noexcept;
    void setTool(ToolSlot slot, Tool tool) noexcept;
    CZ::CZSignal<> onToolChanged;

    double frameToX(int64_t frame) const noexcept { return double(frame) / project.sampleRate() * pxPerSecond - scrollX; }
    int64_t xToFrame(double x) const noexcept { return int64_t(std::llround((x + scrollX) / pxPerSecond * project.sampleRate())); }

    /// Zooms keeping what's at @p anchorX (a point of the workspace) where it is.
    void setZoom(double pxPerSecond, double anchorX) noexcept;
    void setScroll(double x, double y) noexcept;

    /// Frames between the grid lines at the current zoom: sixteenths, beats, bars or groups of bars.
    double gridStep() const noexcept;

    /// The grid at the current zoom, in ticks: a sixteenth, a beat, or (negative) so many bars.
    int64_t gridTicks() const noexcept;

    /// @p frame moved to the closest grid line, if snapping is on (and Ctrl isn't held).
    int64_t snapFrame(int64_t frame) const noexcept;

    /// @p frame moved to the closest line of a grid of @p step ticks (negative: bars) from each
    /// bar's start, bars where the time map puts them.
    int64_t snapTicks(int64_t frame, int64_t step) const noexcept;

    /// @p frame of an automation point added or moved: on Snap Automation's grid plus its offset,
    /// if it's on (Settings › Automation; Ctrl moves freely), else as it is.
    int64_t snapAutoFrame(int64_t frame) const noexcept;
    int64_t autoGridTicks() const noexcept; ///< Snap Automation's grid in ticks (negative: bars)

    /// Snap Automation's grid (frames): the zoom's, a bar, or a note value.
    double autoGridStep() const noexcept;

    /* ------------------------------------------ Meters ----------------------------------------- */

    Level &level(const std::shared_ptr<ChannelParams> &params) noexcept { return m_levels[params.get()]; }

    /* ----------------------------------------- Signals ----------------------------------------- */

    CZ::CZSignal<> onViewChanged;       ///< Zoom, scroll or snap
    CZ::CZSignal<> onTransportChanged;  ///< Playing or stopped
    CZ::CZSignal<> onTick;              ///< Every frame of the interface: playhead and meters moved
    CZ::CZSignal<> onGrab;             ///< The timeline was pressed: what's gliding should stop
    CZ::CZSignal<> onEndEditing;        ///< Text fields being edited should finish (the user clicked elsewhere)
    CZ::CZSignal<> onGroupShown;        ///< shownGroup changed

    /// Something a view can't do by itself (open a dialog, show a menu): the window does it.
    /// "import", "new-track", "track-menu", "region-menu", "workspace-menu", "toggle-mixer",
    /// and about the insert pluginTarget: "plugin-add", "plugin-open", "plugin-menu".
    std::function<void(const std::string &command, const CZ::CZInputEvent *event)> request;

    /// The insert a plug-in request is about: a channel (0: the output) and one of its slots (0: a
    /// new one, added at index: past the end, after the others).
    struct { uint64_t trackId { 0 }, slotId { 0 }; size_t index { SIZE_MAX }; } pluginTarget;

    /// The slot an "io-menu" request is about: a channel's input or output.
    struct { uint64_t trackId { 0 }; bool input { false }; } ioTarget;

    /// The track an "instrument-menu" or "instrument-open" request is about.
    struct { uint64_t trackId { 0 }; } instrumentTarget;

    /// The send a "send-menu" request is about (sendId 0: a new one, from the empty slot).
    struct { uint64_t trackId { 0 }, sendId { 0 }; } sendTarget;

    /// The send clicked on (toggled on): the Inspector shows the aux it feeds at the right of the
    /// track, instead of where the track's output goes. Only while its track is the selected one.
    bool shownSend(uint64_t trackId, uint64_t sendId) const noexcept
    {
        return sendId != 0 && m_shownSend.trackId == trackId && m_shownSend.sendId == sendId && project.selectedTrackId() == trackId;
    }

    /// The aux the shown send feeds, if any: 0 when none is shown (or its bus has no aux).
    uint64_t shownSendAux() noexcept;

    /// Shows the send in the Inspector, or stops showing it if it was (sendId 0: none).
    void toggleShownSend(uint64_t trackId, uint64_t sendId) noexcept;

    /// Shows a send in the Inspector (its track selected): a send just added or sent elsewhere.
    void showSend(uint64_t trackId, uint64_t sendId) noexcept;
    CZ::CZSignal<> onShownSendChanged;

    /// The Mixer group the Inspector's Group section shows (0: the selected track's first one).
    int shownGroup { 0 };
    void showGroup(int id) { shownGroup = id; onGroupShown.notify(); }

    /// Where the next menu requested opens: below this rect (in the window's scene, global
    /// coordinates). Empty: at the pointer. Menus opened by a left press go below what was clicked,
    /// so the release doesn't land on an item.
    SkIRect menuBelow { SkIRect::MakeEmpty() };

    void ask(const std::string &command, const CZ::CZInputEvent *event = nullptr) { if (request) request(command, event); }

    /// Shows a menu of anything (the window does it: at the pointer, or below menuBelow).
    std::function<void(const std::vector<MenuItem> &items, const CZ::CZInputEvent *event)> showMenu;

    /// Runs @p fn on the next tick (what can't run inside the event of a node it would destroy).
    std::function<void(std::function<void()> fn)> later;

    /// Asks for a name in a dialog (@p title, starting from @p name); @p then gets it if accepted.
    std::function<void(const std::string &title, const std::string &name, std::function<void(const std::string &)> then)> askName;

    /// Where a "workspace-menu" was asked for: the track (0: none) and the frame under the pointer.
    struct { uint64_t trackId { 0 }; int64_t frame { 0 }; } workspaceTarget;

    /* --------------------------------------- Live notes ---------------------------------------- */

    /// Plays (velocity > 0) or stops a key on the selected software instrument track: the Piano
    /// Roll's keyboard, Musical Typing. A note off goes to the instrument its note on went to.
    void playNote(int key, int velocity) noexcept;

    /**
     * @brief A MIDI message played in the app (Musical Typing, its on screen keyboard): it goes
     *        through the engine as if a MIDI keyboard sent it, so it plays the same tracks (the
     *        selected one, those with I on) and is recorded on the armed ones while recording.
     */
    void sendMidi(uint8_t status, uint8_t data1, uint8_t data2) noexcept;

    /// Stops every key played live.
    void stopNotes() noexcept;

    /// Keys played live, now (here and on MIDI keyboards): Musical Typing and the Piano Roll's
    /// keyboard light them.
    const std::bitset<128> &liveKeys() const noexcept { return m_shownKeys; }
    CZ::CZSignal<> onLiveKeysChanged;

    /* ---------------------------------------- Automation --------------------------------------- */

    /**
     * @brief A control of a track was taken hold of (@p down) or let go: the fader, a knob, a
     *        plug-in's control. While playing in Touch, Latch or Write it writes the lane it moves
     *        meanwhile (Touch: until it's let go, then back to what was there; Latch and Write: until
     *        the transport stops). Changes without a hold (a click) write too.
     */
    void touchControl(uint64_t trackId, const AutoTarget &target, bool down) noexcept;

    /// Whether a lane moves its control now: it has points, its track's mode isn't Off, and the
    /// user doesn't hold the control.
    bool autoPlays(const Track &track, const AutoTarget &target) const noexcept;

    /// What a parameter of a track is now (normalized): its automation as it plays, or its control.
    float autoValueNow(const Track &track, const AutoTarget &target) const;

    /// A lane being written: the points so far (drawn over it as they come).
    struct AutoPass
    {
        uint64_t trackId { 0 };
        AutoTarget target;
        int64_t from { 0 };               ///< Where it started
        std::vector<AutoPoint> points;
        std::vector<AutoPoint> before;    ///< The lane as it was, to come back to (Touch)
        bool held { false };              ///< The control is held; let go in Latch and Write it goes on
        float value { 0.f };              ///< The control's value now
    };

    const std::vector<AutoPass> &autoPasses() const noexcept { return m_passes; }

    /// How long a control let go in Touch takes to go back to the automation that was there
    /// (Settings › Automation › Ramp Time).
    int64_t autoRampFrames() const noexcept { return int64_t(double(settings.automationRampMs) * 0.001 * project.sampleRate()); }

    /**
     * @brief Regions were moved (or copied, @p copy) by hand: their track automation goes with them,
     *        as Settings › Automation says (always, never, or asks first through @p confirm).
     * @param moves Where each region's automation was (with its trails, if they're included) and
     *        how far it went. The undo step is the move's.
     */
    void regionsMoved(const std::vector<Project::AutoMove> &moves, bool copy);

    /// Asks a question: @p yes runs if the user says so (the window shows it).
    std::function<void(const std::string &title, const std::string &message, const std::string &no,
                       const std::string &yesLabel, std::function<void()> yes)> confirm;

    /* ------------------------------------------ Editors ---------------------------------------- */

    /// Where the keyboard's editing commands go (Delete, Select All, Q…): the last area clicked.
    enum class Focus { Tracks, PianoRoll };
    Focus focus { Focus::Tracks };

private:
    void tick() noexcept;

    /// The small buffer only while Levels Pro is being used: a window of it active, playing,
    /// recording, an input monitored, or a MIDI keyboard played lately. Relaxed after a while
    /// without any, so other apps on the device aren't held to it.
    void updateLatency() noexcept;
    uint64_t m_lastBusyMs { 0 }, m_lastMidiMs { 0 };
    bool m_live { false }; // The last snapshot monitors an input
    bool m_tunerShown { false }, m_tunerMute { false };
    uint64_t m_tunerTrackId { 0 };
    void updateTuner() noexcept;
    void publish() noexcept;
    static void Drain(std::vector<Take> &takes) noexcept;
    void drainMidi() noexcept;
    static void AddMidi(Take &take, const MidiMessage &message, int64_t frame) noexcept;
    void finishRecording() noexcept;

    /// The MIDI takes as regions (a take with no notes makes none). @p latency: frames from
    /// rendering to hearing, which the notes played are moved earlier by.
    void finishMidiTakes(std::vector<Take> &takes, std::vector<Project::Recording> &recordings, int64_t latency) noexcept;
    std::vector<Take> m_takes;
    bool m_recording { false };

    // Cycle recording: the cycle when it started (each pass becomes a take), and whether it went round
    struct { bool on { false }; int64_t start { 0 }, end { 0 }; } m_recCycle;
    bool m_recWrapped { false };
    int64_t m_recLastPos { 0 };

    /// The passes of an audio recording of @p frames that started at @p start (timeline): one,
    /// or in cycle mode one per time round the cycle (the last one dropped if shorter than a beat).
    std::vector<Project::Recording::Pass> passes(int64_t start, int64_t frames) const;

    // Automation
    void controlChanged(uint64_t trackId, const AutoTarget &target, float value) noexcept;
    AutoPass *pass(uint64_t trackId, const AutoTarget &target) noexcept;
    AutoPass *startPass(uint64_t trackId, const AutoTarget &target, float value) noexcept;
    void finishPass(size_t index, int64_t end, bool ramp) noexcept;
    void finishPasses(bool stopped = true) noexcept; ///< Stopped: Write turns into Touch
    void startedPlaying() noexcept;
    void startWritePasses(bool all) noexcept;
    void writeAutomation() noexcept;      // Each tick while playing
    void drainPluginEdits() noexcept;
    void releaseStoppedHolds() noexcept;
    void autoselect(const Track &track, const AutoTarget &target) noexcept;
    std::vector<AutoPass> m_passes;
    std::vector<uint64_t> m_writing; // Tracks that played in Write (they turn into Touch when stopped)
    int64_t m_lastWritePos { -1 };
    std::vector<std::shared_ptr<AutoLive>> m_stoppedHolds; // Controls moved while stopped: kept until playing
    std::vector<ParamSource::Edit> m_edits;
    struct { uint64_t trackId { 0 }, sendId { 0 }; } m_shownSend;
    std::array<std::weak_ptr<Instrument>, 128> m_liveTargets;
    std::bitset<128> m_liveKeys, m_midiKeys, m_shownKeys;
    CZ::CZTimer m_timer;

public:
    /// Plug-in windows shown (see PluginWindow): their interfaces want the main thread often, so
    /// the interface keeps updating every frame while there's one.
    int pluginWindowsShown { 0 };
private:
    std::unordered_map<ChannelParams*, Level> m_levels;
    uint64_t m_lastTickUs { 0 };
    int m_projectRate { 0 }; // The project's sample rate the last time it changed (see the constructor)
    bool m_bouncing { false };
};

}

#endif
