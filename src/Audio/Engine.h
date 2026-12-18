#ifndef LV_ENGINE_H
#define LV_ENGINE_H

#include <Audio/Automation.h>
#include <Audio/Instrument.h>
#include <Audio/MidiInput.h>
#include <Audio/RecordedAudio.h>
#include <Audio/Source.h>
#include <Plugins/ClapHost.h>
#include <algorithm>
#include <atomic>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct pw_thread_loop;
struct pw_stream;

namespace LV
{

/* -------------------------------------- Gain conversions -------------------------------------- */

constexpr float MaxGainDb { 6.f };     ///< The top of the faders
constexpr float MinGainDb { -96.f };   ///< At or below: silence (shown as -∞)

inline float DbToGain(float db) noexcept { return db <= MinGainDb ? 0.f : std::pow(10.f, db * 0.05f); }
inline float GainToDb(float gain) noexcept { return gain <= 1.5e-5f ? MinGainDb : 20.f * std::log10(gain); }

/// Fader travel (0 bottom, 1 top = +6 dB) from a gain in dB. 0 dB sits at about 78% of the travel.
inline float DbToFader(float db) noexcept
{
    if (db <= MinGainDb)
        return 0.f;

    const float g { std::pow(10.f, (std::min(db, MaxGainDb) - MaxGainDb) * 0.05f) * 2.f }; // 2 at the top
    return std::pow(std::max(0.f, (6.f * std::log2(g) + 192.f) / 198.f), 8.f);
}

/// The inverse of DbToFader().
inline float FaderToDb(float pos) noexcept
{
    if (pos <= 0.f)
        return MinGainDb;

    const float g { std::pow(2.f, (198.f * std::pow(std::min(pos, 1.f), 1.f / 8.f) - 192.f) / 6.f) };
    const float db { GainToDb(g * 0.5f) + MaxGainDb };
    return db < MinGainDb + 0.5f ? MinGainDb : db;
}

/* --------------------------------------- Shared with RT --------------------------------------- */

/**
 * @brief A stereo delay line (plug-in delay compensation): a channel's audio, kept so that what it
 *        sends one way can come later than what it sends another. Rendering thread, but allocated
 *        by the main thread: its size never changes.
 */
class DelayLine
{
public:
    /// Holds up to @p maxDelay frames of delay.
    explicit DelayLine(int maxDelay);

    int maxDelay() const noexcept { return m_maxDelay; }

    /// Adds a block (call once per block, before read()).
    void push(const float *left, const float *right, int frames) noexcept;

    /// The block just pushed, @p delay frames late, into @p left and @p right.
    void read(int delay, int frames, float *left, float *right) const noexcept;

private:
    std::vector<float> m_data[2];
    size_t m_mask { 0 }, m_write { 0 };
    int m_maxDelay { 0 };
};

/**
 * @brief The mixer state of a channel (a track or the master), shared by the model, the views and
 *        the audio thread.
 *
 * The controls are atomics written by the main thread and read by the audio thread, which smooths
 * them (no clicks, no zipper noise). The meters go the other way: the audio thread raises the
 * peaks, the main thread takes them (takePeak()).
 */
struct ChannelParams
{
    std::atomic<float> gain { 1.f };   ///< Linear
    std::atomic<float> pan { 0.f };    ///< -1 left … 1 right
    std::atomic<bool> mute { false };
    std::atomic<bool> solo { false };
    std::atomic<float> peak[2] { 0.f, 0.f }; ///< Highest absolute sample since the last takePeak()

    /// The peak of a channel since the last call (main thread).
    float takePeak(int ch) noexcept { return peak[ch].exchange(0.f, std::memory_order_relaxed); }

    /// Main thread: the channel's delay line, kept from snapshot to snapshot so it doesn't start
    /// over (silent) on every edit. Replaced by a larger one when the compensation needs it.
    std::shared_ptr<DelayLine> delayCache;

    // Audio thread only: the gains being applied (smoothed towards the controls)
    float rtGain[2] { 0.f, 0.f };
    float rtFader { 0.f }; ///< The fader alone (no pan): post fader sends
    bool rtPrimed { false };

    // Audio thread only: what the automation sets this block, in place of the controls (-1, NaN: nothing)
    float rtAutoGain { -1.f };
    float rtAutoPan { NAN };
    int8_t rtAutoMute { -1 };

    /// The gain, pan and mute as they apply now: the automation's, or the controls' (audio thread).
    float rtGainNow() const noexcept { return rtAutoGain >= 0.f ? rtAutoGain : gain.load(std::memory_order_relaxed); }
    float rtPanNow() const noexcept { return std::isnan(rtAutoPan) ? pan.load(std::memory_order_relaxed) : rtAutoPan; }
    bool rtMuteNow() const noexcept { return rtAutoMute >= 0 ? rtAutoMute > 0 : mute.load(std::memory_order_relaxed); }
};

/// Where a send takes the channel's audio from.
enum class SendMode : uint8_t
{
    PreFader,  ///< After the inserts, before the fader
    PostFader, ///< After the fader, before the pan
    PostPan    ///< After the fader and the pan (what the channel outputs)
};

/// A send's level, shared like ChannelParams (written by the main thread, smoothed by the audio thread).
struct SendParams
{
    std::atomic<float> gain { 1.f }; ///< Linear; 0 while bypassed
    std::atomic<bool> bypass { false };
    float rtGain { 0.f };
    bool rtPrimed { false };
    float rtAutoGain { -1.f }; ///< Audio thread: the automation's level this block (-1: the control's)
};

struct MixSend
{
    int bus { 0 };
    SendMode mode { SendMode::PostPan };
    std::shared_ptr<SendParams> params;
    int delay { 0 }; ///< Compensation: frames it's delayed by (MixTrack::delay)
};

/**
 * @brief A lane of automation as the audio thread plays it (see Automation.h): what it moves, and
 *        how far ahead of the playhead it's read (plug-in delay compensation: it moves what the
 *        channel plays then).
 */
struct MixAuto
{
    AutoTarget::Kind kind { AutoTarget::Kind::Volume };
    int index { -1 };            ///< Send: into MixTrack::sends. Plugin: into MixTrack::plugins (-1: the instrument)
    size_t param { 0 };          ///< Plugin: the parameter's index…
    uint32_t paramId { 0 };      ///< … its CLAP id and cookie
    void *cookie { nullptr };
    double min { 0.0 }, max { 1.0 };
    bool stepped { false };      ///< Mute, stepped parameters: no line between points, a step
    int64_t offset { 0 };
    std::vector<AutoPoint> points;
    std::shared_ptr<AutoLive> live;
    mutable size_t hint { 0 };   ///< Audio thread: the segment played last
};

/* ------------------------------------------- Routing ------------------------------------------ */

/// Buses 1 to 256, like Logic Pro (each multi-output Drummer kit takes a dozen): menus only list
/// those used and a few free ones after them (see MainWindow::busItems())
inline constexpr int BusCount { 256 };
inline constexpr int MaxDeviceChannels { 32 }; ///< Of the audio interface, used at most

/// Where a channel's audio comes from (its input) or goes to (its output).
struct Route
{
    enum Kind : uint8_t
    {
        None,   ///< No Input / No Output
        Master, ///< Stereo Out (outputs only)
        Device, ///< The audio interface: its channel index, or the first of a pair (from 0)
        Bus     ///< A bus (index from 0), to an aux that takes it as its input
    };

    Kind kind { None };
    int index { 0 };
    bool operator==(const Route &) const = default;
};

/**
 * @brief What a track records: the audio thread writes its input here while recording, the main
 *        thread takes it (a lock free ring, one writer and one reader).
 */
class RecordBuffer
{
public:
    /// @p channels (1 or 2) from the device input @p input on. Holds @p capacity frames until read.
    RecordBuffer(int channels, int input, int capacity = 1 << 18);

    const int channels, input;

    /// Audio thread: appends @p frames of the inputs @p in (the first one recorded plays at @p pos
    /// on the timeline). @p backlog: frames the input was late, kept with the first ones.
    void write(const float *const *in, int inChannels, int frames, int64_t pos, int backlog) noexcept;

    /// Main thread: appends what was written since the last call to @p out.
    void read(RecordedAudio &out);

    /// Where the first frame recorded goes on the timeline (-1: nothing recorded yet).
    int64_t start() const noexcept { return m_start.load(std::memory_order_acquire); }

    /// How late the input was when the first frame was recorded (frames waiting in the input ring).
    int backlog() const noexcept { return m_backlog.load(std::memory_order_relaxed); }

    /// Frames lost because the main thread didn't read in time.
    uint64_t dropped() const noexcept { return m_dropped.load(std::memory_order_relaxed); }

private:
    std::vector<float> m_data; // Interleaved
    const size_t m_capacity;
    std::atomic<uint64_t> m_write { 0 }, m_read { 0 };
    std::atomic<int64_t> m_start { -1 };
    std::atomic<int> m_backlog { 0 };
    std::atomic<uint64_t> m_dropped { 0 };
};

/// A region as the audio thread sees it. Times in frames at the project's rate.
struct MixRegion
{
    std::shared_ptr<const Source> source;
    int64_t position { 0 };   ///< On the timeline
    int64_t offset { 0 };     ///< Into the source
    int64_t length { 0 };
    int64_t end { 0 };        ///< Where it stops sounding: position + length, or later if it's looped (it repeats until there)
    float gain { 1.f };
    int64_t fadeIn { 0 }, fadeOut { 0 };

    /// The shape of a fade: a curve (@p curve -1 … 1: concave … convex), or a crossfade's.
    enum class Shape : uint8_t { Curve, Linear, EqualPower, SCurve };
    Shape inShape { Shape::Curve }, outShape { Shape::Curve };
    float inCurve { 0.f }, outCurve { 0.f };
    bool reverse { false }; ///< Plays its content backwards
};

/// The gain of a fade @p x of the way in (0 … 1).
inline float FadeGain(float x, MixRegion::Shape shape, float curve) noexcept
{
    x = std::clamp(x, 0.f, 1.f);

    switch (shape)
    {
    case MixRegion::Shape::Linear:     return x;
    case MixRegion::Shape::EqualPower: return std::sin(x * 1.5707963f);
    case MixRegion::Shape::SCurve:     return 0.5f - 0.5f * std::cos(x * 3.1415927f);
    case MixRegion::Shape::Curve:      break;
    }

    return curve == 0.f ? x : std::pow(x, std::exp2(-2.f * curve));
}

/// A note as the audio thread sees it: frames from the start of its region's content.
struct MixNote
{
    int64_t start { 0 }, end { 0 };
    uint8_t pitch { 60 }, velocity { 100 };
};

/// A MIDI region as the audio thread sees it. It plays its content from @p offset for @p length
/// frames, starting over (looped) until @p end.
struct MixMidiRegion
{
    int64_t position { 0 }, offset { 0 }, length { 0 }, end { 0 };
    int64_t longest { 0 };       ///< The longest note: how far back a note that's still sounding may start
    std::vector<MixNote> notes;  ///< Sorted by start
};

/// A channel: an audio track (its regions), a software instrument track (its MIDI regions and
/// instrument) or an aux (a bus).
struct MixTrack
{
    uint64_t id { 0 };              ///< The track's (MIDI from the keyboards goes to the selected one)
    std::shared_ptr<ChannelParams> params;
    std::vector<MixRegion> regions; ///< Sorted by position, not overlapping
    std::shared_ptr<Instrument> instrument; ///< Software instrument tracks: what plays their notes
    std::vector<MixMidiRegion> midi;        ///< Their MIDI regions, sorted by position
    bool stereo { false };          ///< Its format. Mono sums its input to one channel; pan is a balance on stereo ones
    std::vector<std::shared_ptr<PluginInstance>> plugins; ///< Its inserts, in order, before the fader
    int inputBus { -1 };            ///< Auxes: the bus they play
    /// In a folder stack: its main track's controls (a VCA): its fader scales this one's, its mute
    /// and solo count as this one's.
    std::shared_ptr<ChannelParams> vca;

    /**
     * Plug-in delay compensation. Tracks play their regions and notes @p lead frames early: the
     * latency of their inserts and of what comes after them (auxes, Stereo Out's inserts). Where
     * the paths it takes (its output, its sends) come late by different amounts, the quicker ones
     * are delayed (@p outputDelay, MixSend::delay) through @p delay.
     */
    int64_t lead { 0 };
    int outputDelay { 0 };
    std::shared_ptr<DelayLine> delay;
    Route output { Route::Master, 0 };
    std::vector<MixSend> sends;

    // Audio tracks with an input (from the audio interface)
    int input { -1 };               ///< Its first device input channel (-1: No Input)
    bool monitor { false };         ///< Its input is heard (input monitoring, or record enabled with software monitoring)
    std::shared_ptr<RecordBuffer> record; ///< While recording: where its input goes

    // Software instrument tracks
    bool midiMonitor { false };     ///< MIDI keyboards play it (I on) even if it isn't selected
    bool midiRecord { false };      ///< While recording: what MIDI keyboards play is recorded for it
    /// A multi-output instrument's outputs past the first: the bus each one is added to (its aux
    /// plays it), -1 for none. Index 0 is the instrument's second output.
    std::vector<int> portBuses;

    // Solo: a channel isn't silenced by others' solo if one it feeds (through buses) is soloed, nor
    // an aux if one that feeds it is. Point into the same snapshot.
    std::vector<const ChannelParams*> downstream, upstream;

    /// Its automation (none with its mode Off), and how early what its fader gets comes (the
    /// compensation: frames from the playhead to what's at the fader now).
    std::vector<MixAuto> automation;
    int64_t early { 0 };
};

/// A MIDI message recorded for a track, at the timeline frame of the buffer it was played in.
struct RecordedMidi
{
    uint64_t trackId { 0 };
    int64_t frame { 0 };
    MidiMessage message;
};

/**
 * @brief Everything the audio thread needs to play the project, immutable once published.
 *
 * The main thread builds a new one after every edit (Project::makeSnapshot()) and hands it over
 * with Engine::publish(): the audio thread never sees a half edited project and never waits.
 */
struct MixSnapshot
{
    std::vector<MixTrack> tracks;
    std::vector<MixTrack> auxes;  ///< Mixed after the tracks, each after those that feed it
    std::bitset<BusCount> buses;  ///< The buses used (only those are cleared and mixed each block)

    void useBus(int bus) noexcept { if (bus >= 0 && bus < BusCount) buses[size_t(bus)] = true; }
    std::shared_ptr<ChannelParams> master;
    std::vector<std::shared_ptr<PluginInstance>> masterPlugins; ///< The output's inserts
    int sampleRate { 48000 };
    bool hasPlugins { false }; ///< Any plug-in or instrument: they're kept running while stopped (reverb tails, parameter changes, notes played live)
    bool live { false };       ///< A track monitors its input: heard while stopped too
    double framesPerBeat { 24000.0 }; ///< The metronome's beats (at the start; the count-in's)
    int beatsPerBar { 4 };

    /// The metronome's beats along the timeline: a piece from each tempo or signature change on
    /// (the first one also goes on before it). Sorted.
    struct ClickSegment
    {
        double frame, tick, fpt;   ///< Where it starts, and the frames per tick from there
        double barTick, beatTicks; ///< A bar's start in it, and the ticks of a beat
        int beatsPerBar;
    };
    std::vector<ClickSegment> clicks;
    int64_t latency { 0 };     ///< The longest compensation (the most a track leads): how far a bounce starts early
    bool automated { false };  ///< A channel has automation: blocks are rendered in AutoBlock pieces at most
};

/**
 * @brief Mixes a MixSnapshot: regions → track gain, pan, mute and solo → master. No allocations,
 *        locks or system calls in process(): it's what runs in the audio thread (and in bounces).
 */
class Mixer
{
public:
    static constexpr int MaxBlock { 4096 };

    Mixer();

    /**
     * @brief Renders @p frames (at most MaxBlock) starting at timeline position @p pos, into the
     *        audio interface's @p channels channels (@p out: one buffer each).
     *
     * Stereo Out goes to the first two. Channels routed to a device output go straight to theirs.
     *
     * @param regions  False while stopped: only what the plug-ins still have to say (tails) is heard.
     * @param envelope A gain ramp over the block applied to the tracks (transport declick): from
     *                 @p envFrom to @p envTo.
     */
    void process(const MixSnapshot &snap, int64_t pos, int frames, float *const *out, int channels,
                 float envFrom = 1.f, float envTo = 1.f, bool regions = true) noexcept;

    /// Just outputs 1-2 (bounces).
    void process(const MixSnapshot &snap, int64_t pos, int frames, float *outL, float *outR,
                 float envFrom = 1.f, float envTo = 1.f, bool regions = true) noexcept
    {
        float *out[2] { outL, outR };
        process(snap, pos, frames, out, 2, envFrom, envTo, regions);
    }

    /// Keeps the smoothed gains moving and the output silent while stopped (the automation at @p pos).
    void idle(const MixSnapshot &snap, int64_t pos, int frames) noexcept;

    /// The longest piece of a block rendered at once with automation: how often it's read.
    static constexpr int AutoBlock { 128 };

    /// Stops the notes the regions started (the transport jumped or stopped, the notes changed):
    /// on the next block. @p leading: those of the tracks that play early too (not at the cycle's
    /// end: process() let theirs go as they went past it).
    static void ReleaseNotes(const MixSnapshot &snap, bool leading = true) noexcept;

    /// What's before @p frame on the timeline isn't played (a pre-roll: the plug-ins fill up with
    /// what comes from there on, not with what's before). INT64_MIN: everything.
    void setFloor(int64_t frame) noexcept { m_floor = frame; }

    /// The cycle being played (the transport jumps from @p end to @p start): tracks that play early
    /// go round it ahead of the transport. Off: they play straight on.
    void setCycle(bool on, int64_t start = 0, int64_t end = 0) noexcept
    {
        m_cycleOn = on && end > start;
        m_cycleStart = start;
        m_cycleEnd = end;
    }

    static constexpr int MaxEvents { 1024 };

    /// The audio interface's inputs for the next process() (one buffer each, as long as the block).
    /// None: monitored tracks hear silence.
    void setInputs(const float *const *in, int channels) noexcept { m_in = in; m_inChannels = in ? channels : 0; }

private:
    const float *const *m_in { nullptr };
    int m_inChannels { 0 };

    /// A block (or a piece of one, with automation) of process().
    void render(const MixSnapshot &snap, int64_t pos, int frames, float *const *out, int channels,
                float envFrom, float envTo, bool regions) noexcept;

    /// Sets what @p track's automation moves, as it is at @p pos (rendering thread).
    void automate(const MixTrack &track, int64_t pos) noexcept;

    /// The notes of @p track's MIDI regions starting or stopping in [@p pos, @p pos + @p frames),
    /// added to the @p n in m_events at @p at frames into the block. Their count.
    int collectNotes(const MixTrack &track, int64_t pos, int frames, int at, int n) noexcept;
    NoteEvent m_events[MaxEvents];

    /// A stretch of the timeline played in a block: [@p from, @p from + @p frames) at @p at frames
    /// into it. @p wrapped: it starts where the cycle went back to its start.
    struct Stretch { int64_t from; int at, frames; bool wrapped; };
    static constexpr int MaxStretches { 16 };

    /// What a track playing @p lead frames early plays in the block at @p pos: one stretch, or
    /// more if it goes round the cycle. Their count.
    int stretches(int64_t pos, int64_t lead, int frames, Stretch *out) const noexcept;

    /// The regions of @p track in a stretch, added to m_track.
    void renderRegions(const MixTrack &track, const Stretch &s) noexcept;

    bool m_cycleOn { false };
    int64_t m_cycleStart { 0 }, m_cycleEnd { 0 };
    int64_t m_floor { INT64_MIN };

    void channel(const MixTrack &track, bool anySolo, int64_t pos, int frames, float coeff, float envFrom, float envTo,
                 bool regions, float *const *out, int channels) noexcept;
    float *bus(int index, int ch) noexcept { return m_buses.data() + (size_t(index) * 2 + size_t(ch)) * MaxBlock; }

    float m_track[2][MaxBlock];
    float m_sum[2][MaxBlock];
    float m_pre[2][MaxBlock]; // Compensation: the channel undelayed, while m_track is delayed
    float m_tmp[2][MaxBlock]; // Compensation: a send delayed
    std::vector<float> m_buses; // BusCount × 2 channels × MaxBlock
};

/// An audio device PipeWire offers: an output (a sink) or an input (a source).
struct AudioDevice
{
    std::string name;        ///< PipeWire's node name (what's saved in the settings)
    std::string description; ///< What the user sees ("Built-in Audio Analog Stereo")
    int channels { 0 };
};

struct AudioDevices
{
    std::vector<AudioDevice> outputs, inputs;
    std::string defaultOutput, defaultInput; ///< Node names of the system's defaults
};

/// How the engine uses the devices (Settings › Audio › Devices).
struct AudioSetup
{
    std::string output, input; ///< Node names. Empty: the system's default
    int bufferSize { 256 };    ///< I/O buffer, in frames: the latency PipeWire is asked for
};

/**
 * @brief Plays the project through PipeWire and owns the transport.
 *
 * The stream's process callback runs in PipeWire's realtime thread. The main thread talks to it
 * only through atomics: the transport state, the position, and a pointer to the newest snapshot.
 * Replaced snapshots are handed back through a lock free queue and freed by the main thread
 * (collectGarbage()), so the audio thread never frees memory either.
 */
class Engine
{
public:
    Engine() noexcept;
    ~Engine() noexcept;

    /**
     * @brief Connects to PipeWire asking for @p sampleRate (PipeWire converts if the device runs at
     *        another), with as many channels as the output device has (its outputs).
     *
     * The devices and the buffer size come from @p setup. The input device is opened only while
     * capturing (setCapture()).
     */
    bool start(int sampleRate, const AudioSetup &setup = {}) noexcept;

    /// Asks PipeWire for its audio devices (slow: a round trip, up to a second).
    static AudioDevices Devices() noexcept;

    /// The devices' channels, as found by the last start() (2 and 2 if it couldn't tell).
    int deviceOutputs() const noexcept { return m_channels; }
    int deviceInputs() const noexcept { return m_inputs; }
    const AudioSetup &setup() const noexcept { return m_setup; }

    /**
     * @brief Asks PipeWire for the setup's buffer size (low), or for at least RelaxedBuffer frames.
     *
     * PipeWire runs every app playing through a device at the smallest buffer any of them asks
     * for: while Levels Pro asks for a small one, all of them get it (more work, and dropouts on
     * devices that can't keep up). The session asks for it only while Levels Pro is being used.
     * It changes on the fly, without restarting the streams.
     */
    void setLowLatency(bool low) noexcept;
    bool lowLatency() const noexcept { return m_lowLatency; }
    static constexpr int RelaxedBuffer { 1024 }; // PipeWire's default quantum

    /// The frames PipeWire asks for at a time (the buffer it actually got). 0 until it first asks.
    int quantum() const noexcept { return m_quantum.load(std::memory_order_relaxed); }

    /**
     * @brief Opens the input device (or closes it): monitored and record enabled tracks need it.
     *        Its audio reaches process() through a ring, read a buffer behind.
     */
    void setCapture(bool capture) noexcept;
    bool capturing() const noexcept { return m_capture != nullptr; }

    /// Seconds from a sample being rendered to it being heard, and from a sound reaching the input
    /// to it being read by process() (as PipeWire reports them). 0 if unknown.
    struct Latency { double output { 0.0 }, input { 0.0 }; };
    Latency latency() const noexcept;

    /* ---------------------------------------- Recording ---------------------------------------- */

    /**
     * @brief While playing, the inputs of the tracks with a RecordBuffer go to it. First @p countIn
     *        frames of count-in: only the click, the playhead held.
     */
    void record(int64_t countIn) noexcept;
    void stopRecording() noexcept { m_recording.store(false); m_countIn.store(0); }
    bool recording() const noexcept { return m_recording.load(std::memory_order_relaxed); }

    /// Frames of count-in still to go (0: none, or it's over).
    int64_t countIn() const noexcept { return m_countIn.load(std::memory_order_relaxed); }

    /* ------------------------------------------ MIDI ------------------------------------------- */

    /**
     * @brief Where notes from MIDI keyboards come from (null: nowhere). Set it before start(),
     *        and keep it alive until stop().
     *
     * The audio thread reads it at the start of each buffer and plays its notes, right away, on
     * the instrument of the track setMidiTrack() named, as Logic does with the selected track, and
     * on those with MixTrack::midiMonitor. A note off goes to where its note on went; the sustain
     * pedal (CC 64) holds the notes released. While recording (past the count-in), the notes and
     * the pedal are also passed to the main thread for the tracks with MixTrack::midiRecord: see
     * readRecordedMidi().
     */
    void setMidiInput(MidiInput *input) noexcept { m_midiInput.store(input, std::memory_order_release); }

    /**
     * @brief A MIDI message played in the app (Musical Typing, the on screen keyboard), handled on
     *        the next buffer as if it came from a MIDI keyboard: it plays, and is recorded, the same
     *        way (main thread).
     */
    void sendMidi(const MidiMessage &message) noexcept;

    /// The track MIDI keyboards play (its id: 0, or not an instrument track, none).
    void setMidiTrack(uint64_t trackId) noexcept { m_midiTrack.store(trackId, std::memory_order_relaxed); }

    /// The keys held down on MIDI keyboards, now (the on screen keyboards light them).
    std::bitset<128> midiKeys() const noexcept;

    /// Takes up to @p max of the MIDI messages recorded (main thread). Returns how many.
    int readRecordedMidi(RecordedMidi *out, int max) noexcept;

    /// The click, on every beat (accented on bars): while playing, and while recording (past the
    /// count-in, which always clicks). Logic's Click While Playing and Click While Recording.
    void setMetronome(bool playing, bool recording) noexcept { m_metronome.store(playing); m_clickRecording.store(recording); }
    bool metronome() const noexcept { return m_metronome.load(std::memory_order_relaxed); }
    /// The click's level (linear, 1: as designed).
    void setClickGain(float gain) noexcept { m_clickGain.store(gain, std::memory_order_relaxed); }

    /* ------------------------------------------ Tuner ------------------------------------------ */

    /**
     * @brief Copies the device input @p input (and the next one when @p stereo, mixed) into the
     *        tuner's ring, as process() reads it (-1: off). With @p mute that input is silenced
     *        afterwards (Logic's Tuner's Mute: tune without being heard).
     */
    void setTuner(int input, bool stereo, bool mute) noexcept
    {
        m_tunerStereo.store(stereo, std::memory_order_relaxed);
        m_tunerMute.store(mute, std::memory_order_relaxed);
        m_tunerInput.store(input, std::memory_order_release);
    }

    static constexpr uint64_t TunerRingFrames { 1 << 14 };

    /// The last @p frames (≤ TunerRingFrames / 2) the tuner got, oldest first (main thread).
    /// Returns how many frames were written since the last call's (0: nothing new).
    uint64_t readTuner(float *out, int frames) const noexcept;
    void stop() noexcept;
    bool running() const noexcept { return m_stream != nullptr; }
    int sampleRate() const noexcept { return m_rate; }

    /// Replaces what's being played (main thread).
    void publish(std::unique_ptr<MixSnapshot> snapshot) noexcept;

    /// Waits (briefly) until the audio thread took the last published snapshot: from then on it
    /// doesn't touch anything of the previous ones. True right away if it isn't running.
    bool waitForSwap(int timeoutMs = 500) noexcept;

    /// Frees the snapshots the audio thread no longer uses (main thread, e.g. from a timer).
    void collectGarbage() noexcept;

    void play() noexcept { m_playing.store(true); }
    void pause() noexcept { m_playing.store(false); }
    bool playing() const noexcept { return m_playing.load(); }

    /// Stopped with nothing to be heard: no plug-ins running (asleep, or none) nor inputs monitored.
    /// The interface may update less often meanwhile.
    bool quiet() const noexcept { return m_quiet.load(std::memory_order_relaxed); }

    /// While true the plug-ins never go to sleep when quiet (e.g. a plug-in window is shown: its
    /// meters and animations follow what the plug-in processes).
    void setKeepAwake(bool keepAwake) noexcept { m_keepAwake.store(keepAwake, std::memory_order_relaxed); }
    void locate(int64_t frame) noexcept { m_position.store(frame < 0 ? 0 : frame); m_seek.store(frame < 0 ? 0 : frame); }
    int64_t position() const noexcept { return m_position.load(std::memory_order_relaxed); }

    /// The cycle (loop): while enabled, reaching @p end jumps back to @p start.
    void setCycle(bool enabled, int64_t start, int64_t end) noexcept;

    /**
     * @brief Varispeed (Logic's): while playing (not recording), @p rate timeline frames are
     *        played per frame heard (0.5 … 2), like a tape run faster or slower: higher when
     *        faster. @p keepPitch (Speed Only): the output is pitched back to where it was.
     */
    void setVarispeed(double rate, bool keepPitch) noexcept
    {
        m_vsRate.store(std::clamp(rate, 0.5, 2.0), std::memory_order_relaxed);
        m_vsKeepPitch.store(keepPitch, std::memory_order_relaxed);
    }

    /// Times the device asked for audio and the previous buffer wasn't ready, as reported by PipeWire.
    uint32_t xruns() const noexcept { return m_xruns.load(std::memory_order_relaxed); }

private:
    static void OnProcess(void *data);
    static void OnCapture(void *data);

    /// A buffer heard: the timeline rendered by processDirect(), resampled with Varispeed.
    void process(float *out, int frames) noexcept;
    void processDirect(float *out, int frames) noexcept;
    void interleave(float *out, int frames) noexcept;

    /// The next @p frames of the input ring into m_inBufs (silence if there aren't enough).
    void pullInput(int frames, int quantum) noexcept;

    /// The click of the beats in [@p pos, @p pos + @p frames), added to outputs 1-2 (m_bufs).
    /// @p origin: where beat 0 is (a bar's start).
    void click(int64_t pos, int frames, int64_t origin) noexcept;

    /// Plays what came from the MIDI input since the last buffer, at timeline frame @p pos
    /// (audio thread). @p record: recording, past the count-in. Returns whether anything came.
    bool routeMidi(int64_t pos, bool record) noexcept;

    // Stopped, the plug-ins sleep once nothing has been heard for a while (see process())
    static constexpr float QuietLevel { 1e-5f }; // -100 dBFS
    static constexpr int QuietSeconds { 2 };
    int64_t m_quietFrames { 0 };
    uint32_t m_seenActivity { 0 };
    std::atomic<bool> m_quiet { false };
    std::atomic<bool> m_keepAwake { false };

    /**
     * Pre-roll: before playing from @p pos, the plug-ins with latency are given what comes just
     * before it on the timeline (MixSnapshot::latency frames), so the tracks they delay are heard
     * from the start. The playhead waits meanwhile, silent. It's rendered faster than real time
     * (in half of each buffer's time at most) or, with a count-in, during its last frames.
     * Returns false once it's done: the frames left to render down to @p until.
     */
    bool preroll(int64_t pos, int64_t until, int frames, bool cycle, int64_t cStart, int64_t cEnd) noexcept;
    int64_t m_prerollLeft { 0 }; // Frames of the timeline before the playhead still to render

    /// Lets go of the MIDI notes held by instruments that aren't in @p next (audio thread, before
    /// the current snapshot goes away).
    void dropMidiTargets(const MixSnapshot &next) noexcept;
    void midiNoteOff(int key) noexcept;

    pw_thread_loop *m_loop { nullptr };
    pw_stream *m_stream { nullptr }, *m_capture { nullptr };
    int m_rate { 48000 };
    int m_channels { 2 }, m_inputs { 2 };
    AudioSetup m_setup;
    bool m_wantCapture { false };         // Kept across restarts
    bool m_lowLatency { true };
    std::string latencyProperty() const;  // node.latency for the streams
    std::string m_source;                 // The input device's node name
    std::vector<uint32_t> m_sourcePositions;
    std::atomic<int> m_quantum { 0 };

    // Input ring: interleaved m_inputs channels, written by OnCapture, read by process()
    static constexpr uint64_t InputRingFrames { 1 << 15 };
    std::vector<float> m_inRing;
    std::atomic<uint64_t> m_inWrite { 0 }, m_inRead { 0 };
    std::atomic<bool> m_inputOn { false };
    bool m_inPrimed { false };
    int m_inBacklog { 0 };
    std::vector<float> m_inBuf;
    float *m_inBufs[MaxDeviceChannels] {};

    std::atomic<bool> m_recording { false }, m_metronome { false }, m_clickRecording { false };
    std::atomic<float> m_clickGain { 1.f };

    // The tuner's tap of the input (see setTuner())
    std::atomic<int> m_tunerInput { -1 };
    std::atomic<bool> m_tunerStereo { false }, m_tunerMute { false };
    std::unique_ptr<float[]> m_tunerRing { new float[TunerRingFrames] {} };
    std::atomic<uint64_t> m_tunerWrite { 0 };
    mutable uint64_t m_tunerRead { 0 };
    void tapTuner(int frames) noexcept;
    std::atomic<int64_t> m_countIn { 0 }, m_countInTotal { 0 };
    std::atomic<int> m_inLate { 0 }; // m_inBacklog, for latency()
    int m_clickAge { -1 };
    bool m_clickAccent { false };

    std::atomic<bool> m_playing { false };
    std::atomic<int64_t> m_position { 0 };
    std::atomic<int64_t> m_seek { -1 };
    std::atomic<bool> m_cycle { false };
    std::atomic<int64_t> m_cycleStart { 0 }, m_cycleEnd { 0 };
    std::atomic<uint32_t> m_xruns { 0 };

    // MIDI keyboards
    std::atomic<MidiInput*> m_midiInput { nullptr };
    static constexpr uint32_t SentRingSize { 1024 };
    MidiMessage m_sent[SentRingSize];          // sendMidi(): main thread → audio thread
    std::atomic<uint32_t> m_sentWrite { 0 }, m_sentRead { 0 };
    std::atomic<uint64_t> m_midiTrack { 0 };
    std::atomic<uint64_t> m_midiDown[2] {}; // Keys held, for midiKeys()
    static constexpr int MaxMidiTargets { 16 };
    struct HeldKey { Instrument *targets[MaxMidiTargets] {}; int count { 0 }; };
    HeldKey m_midiHeld[128];                 // Audio thread: where each key's note on went
    static constexpr uint32_t RecordedRingSize { 8192 };
    RecordedMidi m_recorded[RecordedRingSize];
    std::atomic<uint32_t> m_recordedWrite { 0 }, m_recordedRead { 0 };
    std::bitset<128> m_midiSustained;        // Released while the pedal held them
    bool m_sustain { false };

    // Snapshot hand over
    std::atomic<MixSnapshot*> m_pending { nullptr };
    static constexpr size_t GarbageSize { 64 };
    std::atomic<MixSnapshot*> m_garbage[GarbageSize] {};

    // Varispeed: the timeline rendered ahead (interleaved, at its own rate) and read faster or
    // slower; Speed Only pitches it back with a pitch shifter per channel (two taps of a delay
    // line gliding past each other, crossfaded)
    std::atomic<double> m_vsRate { 1.0 };
    std::atomic<bool> m_vsKeepPitch { false };
    static constexpr int VsMaxFrames { 16384 };  // Buffers longer than this play without Varispeed
    std::vector<float> m_vsIn;                   // (2 × VsMaxFrames + 8) × m_channels
    int m_vsFill { 0 };
    double m_vsPhase { 0.0 };
    bool m_vsActive { false };

    struct Shifter
    {
        static constexpr int Size { 8192 }, Window { 2048 };
        float buf[Size] {};
        int write { 0 };
        double delay { 0.0 };
        float process(float x, double ratio) noexcept;
    };

    std::vector<Shifter> m_vsShift;

    // Audio thread only
    MixSnapshot *m_current { nullptr };
    Mixer m_mixer;
    bool m_wasPlaying { false };
    bool m_fadeIn { false };
    std::vector<float> m_buf; // m_channels × Mixer::MaxBlock
    float *m_bufs[MaxDeviceChannels] {};
};

}

#endif
