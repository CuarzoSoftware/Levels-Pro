#ifndef LV_INSTRUMENT_H
#define LV_INSTRUMENT_H

#include <Audio/Midi.h>
#include <Plugins/ClapHost.h>
#include <algorithm>
#include <atomic>
#include <bitset>
#include <memory>
#include <string>
#include <vector>

namespace LV
{

/**
 * @brief What plays the notes of a software instrument track: Levels Pro's own synthesizer or
 *        drum kit, or a CLAP instrument.
 *
 * Threads, like plug-ins: the parameters, the state and the live notes are the main thread's;
 * render() belongs to whatever thread is rendering (the audio thread, or a bounce's), one at a
 * time. Notes played live (the Piano Roll's keyboard, Musical Typing, a MIDI keyboard) reach it
 * through a lock free queue that any thread may push to.
 */
class Instrument : public ParamSource
{
public:
    enum class Type : uint8_t { Synth, Drums, Clap };

    virtual ~Instrument() = default;
    virtual Type type() const noexcept = 0;

    /// What the Mixer's slot shows: "Levels Synth", "Drum Kit", or the plug-in's name.
    virtual std::string name() const = 0;

    /// What a key plays, if it has a name of its own (a drum kit's "Kick 1"): the Piano Roll shows it.
    virtual std::string keyName(int) const { return {}; }

    virtual std::vector<uint8_t> saveState() const = 0;
    virtual bool loadState(const std::vector<uint8_t> &state) = 0;

    /// What a CLAP instrument asked to be done on the main thread. True if its latency changed.
    virtual bool idle() { return false; }

    /// Frames its sound comes late (a CLAP instrument's latency).
    virtual uint32_t latency() const noexcept { return 0; }

    /// The CLAP plug-in it plays (a CLAP instrument's), for its extensions: its own user interface.
    virtual std::shared_ptr<PluginInstance> plugin() const noexcept { return nullptr; }

    /// Its outputs: 1 (stereo), or more for a multi-output instrument (a drum kit's "Kick In",
    /// "Snare Top"… after the first). Outputs past the first play on aux channels (Track::portBuses).
    virtual size_t outputPorts() const noexcept { return 1; }
    virtual std::string outputName(size_t port) const { return port == 0 ? "Main" : "Output " + std::to_string(port + 1); }

    /// Rendering thread, after render(): what output @p port (from 1) played, channel 0 or 1. Null: silence.
    virtual const float *output(size_t /*port*/, int /*channel*/) const noexcept { return nullptr; }

    /* ---------------------------------- Live notes (any thread) -------------------------------- */

    /// Plays (velocity > 0) or stops (0) a key on the next block rendered.
    void liveNote(uint8_t key, uint8_t velocity) noexcept;

    /// The pitch bend wheel, -1 (down) … 1 (up): ±2 semitones on the built-in synth (any thread).
    void setPitchBend(float bend) noexcept { m_bend.store(std::clamp(bend, -1.f, 1.f), std::memory_order_relaxed); }
    float pitchBend() const noexcept { return m_bend.load(std::memory_order_relaxed); }

    /// The modulation wheel, 0 … 1: vibrato on the built-in synth (any thread).
    void setModulation(float mod) noexcept { m_mod.store(std::clamp(mod, 0.f, 1.f), std::memory_order_relaxed); }
    float modulation() const noexcept { return m_mod.load(std::memory_order_relaxed); }

    /// Stops every note on the next block: regions' and live ones.
    void panic() noexcept { m_panic.store(true, std::memory_order_release); }

    /* ------------------------------------- Rendering thread ------------------------------------ */

    /**
     * @brief Renders @p frames (at most MaxBlock) into @p left and @p right (replacing what's
     *        there), playing @p events (sorted by offset) and the live notes waiting.
     */
    void render(const NoteEvent *events, int count, float *left, float *right, int frames) noexcept;

    /// Stops the notes the regions started, at the start of the next block (the transport
    /// jumped, stopped, or the notes changed).
    void releaseRegionNotes() noexcept { m_releaseRegion = true; }

    /// The keys held by regions (Mixer): their note offs are sent if the transport jumps.
    std::bitset<128> regionKeys;

    static constexpr int MaxBlock { 4096 };

protected:
    /// Plays @p events (sorted by offset, offs first at equal offsets) over the block.
    virtual void process(const NoteEvent *events, int count, float *left, float *right, int frames) noexcept = 0;

    /// Every note off, now.
    virtual void allNotesOff() noexcept = 0;

    Instrument() noexcept;

private:
    // A bounded queue for several producers and one consumer (Vyukov's): live notes on their way to render()
    static constexpr uint32_t QueueSize { 256 };
    struct Cell { std::atomic<uint32_t> seq { 0 }; NoteEvent event; };
    Cell m_cells[QueueSize];
    std::atomic<uint32_t> m_enqueue { 0 }, m_dequeue { 0 };
    std::atomic<bool> m_panic { false };
    std::atomic<float> m_bend { 0.f }, m_mod { 0.f };
    NoteEvent m_merged[512]; // Rendering thread: the live notes, then the block's
    bool m_releaseRegion { false };
};

/// A patch of a built-in instrument: a name, its category (as Logic's Library lists them) and its settings.
struct Patch
{
    std::string name, category;
    Instrument::Type type { Instrument::Type::Synth };
    std::vector<std::pair<const char*, double>> values; ///< Parameter name → value (the others: their defaults)
};

/// Every built-in patch, by category.
const std::vector<Patch> &BuiltinPatches();

/// The patch named so (null if there isn't one).
const Patch *FindPatch(const std::string &name) noexcept;

/// A built-in instrument (Type::Synth or Type::Drums), set to @p patch if it isn't null.
std::shared_ptr<Instrument> CreateBuiltin(Instrument::Type type, int sampleRate, const Patch *patch = nullptr);

/// Sets an instrument's parameters to a patch's (those it doesn't name: their defaults).
void ApplyPatch(Instrument &instrument, const Patch &patch);

/**
 * @brief A CLAP instrument: notes in, stereo out. Null (and @p error) if it can't be loaded.
 */
std::shared_ptr<Instrument> CreateClapInstrument(const std::string &path, const std::string &id, int sampleRate, std::string &error);

}

#endif
