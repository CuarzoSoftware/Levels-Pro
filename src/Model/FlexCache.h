#ifndef LV_FLEXCACHE_H
#define LV_FLEXCACHE_H

#include <Audio/Flex.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace LV
{

/**
 * @brief What Flex needs that takes time, worked out on a thread of its own and kept: each
 *        source's transients and pitch (Logic keeps them in the audio file; here in memory), and
 *        what each flexed region plays (rendered once per change, played as any audio).
 *
 * Main thread only, but for its thread. What's asked for and isn't ready yet is null at first;
 * poll() (from a timer) takes what the thread finished and says if something came, so the views
 * draw it and the engine gets it.
 */
class FlexCache
{
public:
    FlexCache();
    ~FlexCache();
    FlexCache(const FlexCache &) = delete;
    FlexCache &operator=(const FlexCache &) = delete;

    /// @p source's transients, or null while they're being found (@p wait: found now, on this thread).
    const std::vector<Transient> *transients(const std::shared_ptr<const Source> &source, bool wait = false);

    /// @p source's pitch and notes, or null while they're being found.
    std::shared_ptr<const PitchTrack> pitch(const std::shared_ptr<const Source> &source, bool wait = false);

    /// @p source's tempo as Smart Tempo finds it (bars of @p beatsPerBar), or null while it's being found.
    const TempoAnalysis *tempo(const std::shared_ptr<const Source> &source, int beatsPerBar, bool wait = false);

    /// Keeps a tempo found elsewhere (while importing the file, on a worker).
    void setTempo(const std::shared_ptr<const Source> &source, int beatsPerBar, const TempoAnalysis &tempo);

    /// What a job rendered: the audio, its first frame being the job's @p from.
    struct Rendered
    {
        std::shared_ptr<const Source> source;
        int64_t from { 0 };
        bool current { false }; ///< It's this job's (else the last rendered for its slot, while this one is rendered)
    };

    /**
     * @brief The audio of @p job, if it was rendered. If not, it's rendered meanwhile (newer jobs
     *        for the same @p slot, a region, replace older ones) and what was rendered last for the
     *        slot is given (or nothing). @p wait: rendered now (bounces, tests).
     */
    Rendered render(const FlexJob &job, uint64_t slot, bool wait = false);

    /// Forgets the slots (regions) not in @p live: what they played can go when memory is short.
    void keepSlots(const std::vector<uint64_t> &live);

    /// Takes what the thread finished (main thread). True if something new came.
    bool poll();

    /// Something is being worked out.
    bool busy() const;

private:
    struct Task
    {
        enum class Kind { Transients, Pitch, Render, Tempo } kind;
        std::shared_ptr<const Source> source;
        FlexJob job;
        uint64_t key { 0 }, slot { 0 };
        int beatsPerBar { 4 };
        std::shared_ptr<std::atomic<bool>> cancel { std::make_shared<std::atomic<bool>>(false) };
    };

    struct Done
    {
        Task task;
        std::vector<Transient> transients;
        std::shared_ptr<const PitchTrack> pitch;
        std::shared_ptr<const Source> rendered;
        TempoAnalysis tempo;
    };

    void work();
    void queue(Task task);
    static Done Run(Task &task);
    void take(Done &&done);

    struct Analysis
    {
        std::weak_ptr<const Source> owner; ///< Expired: the address may be another source's now
        bool hasTransients { false }, transientsAsked { false };
        std::vector<Transient> transients;
        std::shared_ptr<const PitchTrack> pitch;
        bool pitchAsked { false };
        bool hasTempo { false }, tempoAsked { false };
        int tempoBar { 4 };            ///< The beats per bar its downbeat was found with
        TempoAnalysis tempo;
    };

    struct Render
    {
        std::shared_ptr<const Source> source;
        int64_t from { 0 };
        uint64_t used { 0 }; ///< When it was last asked for (a count of calls)
    };

    Analysis &analysis(const std::shared_ptr<const Source> &source);
    void trim();

    std::map<const Source*, Analysis> m_analysis;
    std::map<uint64_t, Render> m_renders;             ///< By job key
    std::map<uint64_t, uint64_t> m_slots;             ///< Each slot's last rendered job
    std::map<uint64_t, uint64_t> m_asked;             ///< Each slot's job being rendered
    uint64_t m_clock { 0 };

    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::deque<Task> m_tasks;
    std::vector<Done> m_done;
    std::shared_ptr<std::atomic<bool>> m_running;     ///< The cancel flag of the task running
    uint64_t m_runningSlot { 0 };
    int m_pending { 0 };
    bool m_quit { false };
    std::thread m_thread;
};

}

#endif
