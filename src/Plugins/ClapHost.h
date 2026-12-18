#ifndef LV_CLAPHOST_H
#define LV_CLAPHOST_H

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct clap_plugin;
struct clap_host;
struct clap_plugin_params;
struct clap_plugin_state;

namespace LV
{

/// A plug-in found in a CLAP file.
struct PluginInfo
{
    std::string id;      ///< Its CLAP id ("com.vendor.reverb")
    std::string name, vendor;
    std::string path;    ///< The .clap file it's in
    std::vector<std::string> features;

    /// An audio effect (not an instrument or a note effect): what can be inserted on a channel.
    bool effect() const noexcept;

    /// The group of Logic's Audio FX menu its features put it in: "Delay", "Distortion",
    /// "Dynamics", "EQ", "Filter", "Metering", "Modulation", "Multi Effects", "Pitch", "Reverb",
    /// "Specialized", "Utility", or "Other" if they say none of these.
    std::string category() const;

    /// The groups of category(), in the order the menu lists them ("Other" last).
    static const std::vector<std::string> &Categories();

    /// An instrument: what plays a software instrument track.
    bool instrument() const noexcept;
};

/// A parameter of a plug-in.
struct PluginParam
{
    uint32_t id { 0 };
    std::string name, module; ///< module: the group it's in ("Filter/Envelope"), often empty
    double min { 0.0 }, max { 1.0 }, def { 0.0 };
    bool stepped { false }, readOnly { false }, hidden { false }, bypass { false };
    void *cookie { nullptr };
};

struct NoteEvent;

/**
 * @brief Something with parameters the plug-in windows can show: a CLAP plug-in, or one of Levels
 *        Pro's own instruments. Main thread.
 */
class ParamSource
{
public:
    virtual ~ParamSource() = default;
    virtual const std::vector<PluginParam> &params() const noexcept = 0;

    /// Changes every time the list of parameters does: views rebuild.
    virtual uint32_t paramsGeneration() const noexcept { return 1; }
    virtual double paramValue(size_t index) const noexcept = 0;
    virtual std::string paramText(size_t index, double value) const = 0;
    virtual void setParam(size_t index, double value) noexcept = 0;

    /// The index of the parameter with the CLAP id @p id (Levels Pro's own: its index), or -1.
    int paramIndexOf(uint32_t id) const noexcept
    {
        const auto &list { params() };

        for (size_t i = 0; i < list.size(); i++)
            if (list[i].id == id)
                return int(i);

        return -1;
    }

    /**
     * @brief Rendering thread: automation sets a parameter, from the next block rendered on. Its
     *        index, and its CLAP id and cookie as they were when the snapshot was made.
     */
    virtual void automateParam(size_t index, uint32_t id, void *cookie, double value) noexcept = 0;

    /// A change the user made in the plug-in's own interface (it told the host): a gesture
    /// starting (they took hold of a control) or ending, or a value.
    struct Edit
    {
        enum Type : uint8_t { Begin, Value, End };
        Type type { Value };
        uint32_t id { 0 };
        double value { 0.0 };
    };

    /// Main thread: the edits the plug-in reported since the last call, appended to @p out.
    virtual void takeEdits(std::vector<Edit> &) {}

    /// Main thread: whether the plug-in said its state changed since the last call (CLAP's state.mark_dirty).
    virtual bool takeStateChanged() noexcept { return false; }
};

/// The plug-ins in a .clap file. Loads it in this process: a broken one can take the process down
/// (see PluginCatalog, which does it in another).
std::vector<PluginInfo> ScanClapFile(const std::filesystem::path &file, std::string &error);

/// Every .clap file in the standard places ($CLAP_PATH, ~/.clap, /usr/lib64/clap, /usr/lib/clap, /usr/local/lib…/clap).
std::vector<std::filesystem::path> FindClapFiles();

/**
 * @brief The plug-ins installed, found by running @p scanner (this program with `--scan-clap`) on
 *        each file, so one that crashes while loading is only left out. Results are remembered
 *        (~/.cache/levels-pro/clap.json) until a file changes.
 *
 * Slow the first time: meant for a worker thread.
 */
std::vector<PluginInfo> ScanPlugins(const std::filesystem::path &scanner);

/// What `--scan-clap <file>` does: prints the file's plug-ins, one per line. Returns the exit code.
int ScanClapMain(const char *file);

/**
 * @brief A CLAP plug-in loaded and ready to process stereo audio.
 *
 * Threads, as CLAP wants them: everything is called from the main thread except process(), which
 * belongs to whatever thread is rendering (the audio thread, or a bounce's). The two talk through
 * lock free queues: parameter changes go to process() as events.
 *
 * Only one thread may call process() at a time: the Engine and a bounce never render the same
 * instance at once (see MainWindow::bounce()).
 */
class PluginInstance final : public ParamSource
{
public:
    static constexpr int MaxBlock { 4096 };

    /**
     * Changes whenever a plug-in may have something to process while the engine is stopped and
     * they sleep (see Engine::process()): a parameter set from Levels Pro, or a plug-in asking to
     * process or to flush its parameters (e.g. edited in its own window). Any thread.
     */
    static std::atomic<uint32_t> &Activity() noexcept;

    /// Main thread. Null (and @p error) if the file or the plug-in can't be loaded, or has no audio output.
    static std::shared_ptr<PluginInstance> Create(const std::string &path, const std::string &id, int sampleRate, std::string &error);
    ~PluginInstance();

    PluginInstance(const PluginInstance&) = delete;
    PluginInstance &operator=(const PluginInstance&) = delete;

    const std::string &name() const noexcept { return m_name; }
    const std::string &vendor() const noexcept { return m_vendor; }

    /* --------------------------------------- Main thread --------------------------------------- */

    const std::vector<PluginParam> &params() const noexcept override { return m_params; }

    /// Changes every time the list of parameters does (the plug-in asked for it): views rebuild.
    uint32_t paramsGeneration() const noexcept override { return m_paramsGeneration; }

    double paramValue(size_t index) const noexcept override;
    std::string paramText(size_t index, double value) const override;
    void setParam(size_t index, double value) noexcept override;
    void automateParam(size_t index, uint32_t id, void *cookie, double value) noexcept override;
    void takeEdits(std::vector<Edit> &out) override;
    bool takeStateChanged() noexcept override { return stateChanged.exchange(false); }

    /// Whether it has a note input (an instrument).
    bool takesNotes() const noexcept { return m_noteInput; }

    /// Its audio output ports (the first is the channel's), with the names it gives them (multi-output
    /// instruments: a drum kit's "Kick In", "Snare Top"…).
    size_t outputPorts() const noexcept { return m_outputs.size(); }
    const std::string &outputName(size_t port) const noexcept { return m_outputs[port].name; }

    std::vector<uint8_t> saveState() const;
    bool loadState(const std::vector<uint8_t> &state);

    /// What the plug-in asked to be done on the main thread (a callback, a restart). Call it often
    /// (a timer). True if its latency changed: the mix must be compensated again.
    bool idle();

    /// Frames its output comes late (CLAP's latency extension). Bypassed, the audio is delayed as
    /// much, so the compensation holds.
    uint32_t latency() const noexcept { return m_latency.load(std::memory_order_relaxed); }

    /// The plug-in itself, for the extensions Levels Pro uses elsewhere (AudioBox's kay-ui, in the plug-in windows).
    const clap_plugin *clap() const noexcept { return m_plugin; }

    /// One of the plug-in's extensions (a CLAP extension id), null if it doesn't have it.
    const void *extension(const char *id) const noexcept;

    /// The plug-in's Kay user interface (AudioBox's kay-ui) wants another size: true if it'll get it.
    std::function<bool(uint32_t width, uint32_t height)> onResizeRequest;

    /// Skips process(): the audio passes through.
    std::atomic<bool> bypass { false };

    /* ------------------------------------- Rendering thread ------------------------------------ */

    /// Processes @p frames (at most MaxBlock) in place. Does nothing if it's bypassed or failed.
    /// An instrument gets @p notes (sorted by offset) and replaces what's there with what it plays.
    /// @p midi: MIDI 1.0 messages for it at the start of the block (pitch bend, controllers).
    void process(float *left, float *right, int frames, const NoteEvent *notes = nullptr, int noteCount = 0,
                 const uint8_t (*midi)[3] = nullptr, int midiCount = 0) noexcept;

    /// What output port @p port (from 1) played in the last process(), channel @p channel (0 left,
    /// 1 right; a mono port gives its one channel for both). Null if it played nothing (bypassed,
    /// failed, no such port).
    const float *output(size_t port, int channel) const noexcept;

    /* Used by the host callbacks */
    std::atomic<bool> callbackRequested { false }, rescanRequested { false }, restartRequested { false }, latencyChanged { false };
    std::atomic<bool> stateChanged { false }; ///< state.mark_dirty (see takeStateChanged())

private:
    PluginInstance() = default;
    void readParams();

    /// Reads its latency and sizes the bypass delay for it (main thread, nothing rendering it).
    void readLatency();

    /// Deactivates and activates it again (it asked to: its latency changed, say). The rendering
    /// thread lets it be meanwhile: the audio passes through.
    void restart();

    /// Bypassed: @p left and @p right delayed by its latency (rendering thread).
    void delay(float *left, float *right, int frames, bool output) noexcept;

    struct Port
    {
        std::string name;
        uint32_t channels { 0 };
        std::vector<std::vector<float>> data;
        std::vector<float*> pointers;
    };

    struct Change { uint32_t id; void *cookie; double value; };

    const clap_plugin *m_plugin { nullptr };
    std::unique_ptr<clap_host> m_host;
    const clap_plugin_params *m_paramsExt { nullptr };
    const clap_plugin_state *m_stateExt { nullptr };
    std::string m_name, m_vendor;
    std::vector<PluginParam> m_params;
    uint32_t m_paramsGeneration { 1 };
    std::vector<Port> m_inputs, m_outputs;
    bool m_active { false };
    bool m_noteInput { false };
    bool m_processing { false }, m_failed { false }; // Rendering thread
    bool m_played { false }; // Rendering thread: the last process() filled the output ports
    int m_sampleRate { 48000 };
    std::atomic<uint32_t> m_latency { 0 };

    // The main thread takes it over (restart()): it sets m_owned, then waits until m_busy (set by
    // process() while it runs) is clear. process() doesn't touch it while m_owned is set
    std::atomic<bool> m_owned { false }, m_busy { false };

    // Its input, as long as its latency (rendering thread; sized by the main thread while it owns it)
    std::vector<float> m_ring[2];
    size_t m_ringWrite { 0 };

    // Parameter changes on their way to process(): written by the main thread, read by the rendering one
    static constexpr uint32_t QueueSize { 512 };
    Change m_queue[QueueSize];
    std::atomic<uint32_t> m_queueHead { 0 }, m_queueTail { 0 };

    // Rendering thread: what automation set since the last block (the last value of each parameter)
    static constexpr int MaxAutomated { 128 };
    Change m_automated[MaxAutomated];
    int m_automatedCount { 0 };

public:
    // What the plug-in said back from process() (edits in its interface): rendering thread → main thread
    void pushEdit(const Edit &edit) noexcept;

private:
    static constexpr uint32_t EditsSize { 1024 };
    Edit m_edits[EditsSize];
    std::atomic<uint32_t> m_editsHead { 0 }, m_editsTail { 0 };
};

}

#endif
