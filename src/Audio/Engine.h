#ifndef LV_ENGINE_H
#define LV_ENGINE_H

#include <Audio/Instrument.h>
#include <Audio/Source.h>
#include <Plugins/ClapHost.h>
#include <atomic>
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

    // Audio thread only: the gains being applied (smoothed towards the controls)
    float rtGain[2] { 0.f, 0.f };
    float rtFader { 0.f }; ///< The fader alone (no pan): post fader sends
    bool rtPrimed { false };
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
    float rtGain { 0.f };
    bool rtPrimed { false };
};

struct MixSend
{
    int bus { 0 };
    SendMode mode { SendMode::PostPan };
    std::shared_ptr<SendParams> params;
};

/* ------------------------------------------- Routing ------------------------------------------ */

inline constexpr int BusCount { 32 };          ///< Buses 1 to 32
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
};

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
    std::shared_ptr<ChannelParams> params;
    std::vector<MixRegion> regions; ///< Sorted by position, not overlapping
    std::shared_ptr<Instrument> instrument; ///< Software instrument tracks: what plays their notes
    std::vector<MixMidiRegion> midi;        ///< Their MIDI regions, sorted by position
    bool stereo { false };          ///< Its format. Mono sums its input to one channel; pan is a balance on stereo ones
    std::vector<std::shared_ptr<PluginInstance>> plugins; ///< Its inserts, in order, before the fader
    int inputBus { -1 };            ///< Auxes: the bus they play
    Route output { Route::Master, 0 };
    std::vector<MixSend> sends;

    // Solo: a channel isn't silenced by others' solo if one it feeds (through buses) is soloed, nor
    // an aux if one that feeds it is. Point into the same snapshot.
    std::vector<const ChannelParams*> downstream, upstream;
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
    uint32_t buses { 0 };         ///< The buses used (bit per bus)
    std::shared_ptr<ChannelParams> master;
    std::vector<std::shared_ptr<PluginInstance>> masterPlugins; ///< The output's inserts
    int sampleRate { 48000 };
    bool hasPlugins { false }; ///< Any plug-in or instrument: they're kept running while stopped (reverb tails, parameter changes, notes played live)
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

    /// Keeps the smoothed gains moving and the output silent while stopped.
    void idle(const MixSnapshot &snap, int frames) noexcept;

    /// Stops the notes the regions started (the transport jumped or stopped, the notes changed):
    /// on the next block.
    static void ReleaseNotes(const MixSnapshot &snap) noexcept;

    static constexpr int MaxEvents { 1024 };

private:
    /// The notes of @p track's MIDI regions starting or stopping in the block, into m_events. Their count.
    int collectNotes(const MixTrack &track, int64_t pos, int frames) noexcept;
    NoteEvent m_events[MaxEvents];

    void channel(const MixTrack &track, bool anySolo, int64_t pos, int frames, float coeff, float envFrom, float envTo,
                 bool regions, float *const *out, int channels) noexcept;
    float *bus(int index, int ch) noexcept { return m_buses.data() + (size_t(index) * 2 + size_t(ch)) * MaxBlock; }

    float m_track[2][MaxBlock];
    float m_sum[2][MaxBlock];
    std::vector<float> m_buses; // BusCount × 2 channels × MaxBlock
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
     *        another), with as many channels as the default output device has (its outputs).
     */
    bool start(int sampleRate) noexcept;

    /// The default devices' channels, as found by the last start() (2 and 2 if it couldn't tell).
    int deviceOutputs() const noexcept { return m_channels; }
    int deviceInputs() const noexcept { return m_inputs; }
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
    void locate(int64_t frame) noexcept { m_position.store(frame < 0 ? 0 : frame); m_seek.store(frame < 0 ? 0 : frame); }
    int64_t position() const noexcept { return m_position.load(std::memory_order_relaxed); }

    /// The cycle (loop): while enabled, reaching @p end jumps back to @p start.
    void setCycle(bool enabled, int64_t start, int64_t end) noexcept;

    /// Times the device asked for audio and the previous buffer wasn't ready, as reported by PipeWire.
    uint32_t xruns() const noexcept { return m_xruns.load(std::memory_order_relaxed); }

private:
    static void OnProcess(void *data);
    void process(float *out, int frames) noexcept;
    void interleave(float *out, int frames) noexcept;

    pw_thread_loop *m_loop { nullptr };
    pw_stream *m_stream { nullptr };
    int m_rate { 48000 };
    int m_channels { 2 }, m_inputs { 2 };

    std::atomic<bool> m_playing { false };
    std::atomic<int64_t> m_position { 0 };
    std::atomic<int64_t> m_seek { -1 };
    std::atomic<bool> m_cycle { false };
    std::atomic<int64_t> m_cycleStart { 0 }, m_cycleEnd { 0 };
    std::atomic<uint32_t> m_xruns { 0 };

    // Snapshot hand over
    std::atomic<MixSnapshot*> m_pending { nullptr };
    static constexpr size_t GarbageSize { 64 };
    std::atomic<MixSnapshot*> m_garbage[GarbageSize] {};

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
