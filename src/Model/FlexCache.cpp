#include <Model/FlexCache.h>
#include <algorithm>

using namespace LV;

FlexCache::FlexCache()
{
    m_thread = std::thread([this]{ work(); });
}

FlexCache::~FlexCache()
{
    {
        std::lock_guard lock { m_mutex };
        m_quit = true;

        if (m_running)
            m_running->store(true);
    }

    m_cv.notify_all();

    if (m_thread.joinable())
        m_thread.join();
}

FlexCache::Analysis &FlexCache::analysis(const std::shared_ptr<const Source> &source)
{
    Analysis &a { m_analysis[source.get()] };

    // Another source at the address of one that's gone: starts over
    if (a.owner.expired() || a.owner.lock() != source)
    {
        a = {};
        a.owner = source;
    }

    return a;
}

const std::vector<Transient> *FlexCache::transients(const std::shared_ptr<const Source> &source, bool wait)
{
    if (!source)
        return nullptr;

    Analysis &a { analysis(source) };

    if (a.hasTransients)
        return &a.transients;

    if (wait)
    {
        a.transients = DetectTransients(*source);
        a.hasTransients = true;
        return &a.transients;
    }

    if (!a.transientsAsked)
    {
        a.transientsAsked = true;
        queue({ Task::Kind::Transients, source, {}, 0, 0 });
    }

    return nullptr;
}

std::shared_ptr<const PitchTrack> FlexCache::pitch(const std::shared_ptr<const Source> &source, bool wait)
{
    if (!source)
        return nullptr;

    Analysis &a { analysis(source) };

    if (a.pitch)
        return a.pitch;

    if (wait)
    {
        a.pitch = std::make_shared<PitchTrack>(TrackPitch(*source));
        return a.pitch;
    }

    if (!a.pitchAsked)
    {
        a.pitchAsked = true;
        queue({ Task::Kind::Pitch, source, {}, 0, 0 });
    }

    return nullptr;
}

const TempoAnalysis *FlexCache::tempo(const std::shared_ptr<const Source> &source, int beatsPerBar, bool wait)
{
    if (!source)
        return nullptr;

    Analysis &a { analysis(source) };

    // Another time signature: its downbeat again
    if (a.hasTempo && a.tempoBar != beatsPerBar)
        a.hasTempo = a.tempoAsked = false;

    if (a.hasTempo)
        return &a.tempo;

    if (wait)
    {
        a.tempo = DetectTempo(*source, beatsPerBar);
        a.tempoBar = beatsPerBar;
        a.hasTempo = true;
        return &a.tempo;
    }

    if (!a.tempoAsked)
    {
        a.tempoAsked = true;
        Task task { Task::Kind::Tempo, source, {}, 0, 0 };
        task.beatsPerBar = beatsPerBar;
        queue(std::move(task));
    }

    return nullptr;
}

void FlexCache::setTempo(const std::shared_ptr<const Source> &source, int beatsPerBar, const TempoAnalysis &tempo)
{
    if (!source)
        return;

    Analysis &a { analysis(source) };
    a.tempo = tempo;
    a.tempoBar = beatsPerBar;
    a.hasTempo = true;
}

FlexCache::Rendered FlexCache::render(const FlexJob &job, uint64_t slot, bool wait)
{
    const uint64_t key { FlexJobKey(job) };
    m_clock++;

    if (const auto it { m_renders.find(key) }; it != m_renders.end())
    {
        it->second.used = m_clock;
        m_slots[slot] = key;
        return { it->second.source, it->second.from, true };
    }

    if (wait)
    {
        Task task { Task::Kind::Render, job.source, job, key, slot };
        Done done { Run(task) };
        take(std::move(done));
        const Render &r { m_renders[key] };
        return { r.source, r.from, true };
    }

    // Not asked for already: rendered on the thread (replacing what was asked for the slot)
    if (const auto asked { m_asked.find(slot) }; asked == m_asked.end() || asked->second != key)
    {
        m_asked[slot] = key;
        queue({ Task::Kind::Render, job.source, job, key, slot });
    }

    // Meanwhile, the last one rendered for it
    if (const auto last { m_slots.find(slot) }; last != m_slots.end())
        if (const auto it { m_renders.find(last->second) }; it != m_renders.end())
        {
            it->second.used = m_clock;
            return { it->second.source, it->second.from, false };
        }

    return {};
}

void FlexCache::queue(Task task)
{
    {
        std::lock_guard lock { m_mutex };

        // A newer render for the same region: the older ones aren't wanted anymore
        if (task.kind == Task::Kind::Render)
        {
            std::erase_if(m_tasks, [&task, this](const Task &t){
                const bool drop { t.kind == Task::Kind::Render && t.slot == task.slot };
                m_pending -= drop ? 1 : 0;
                return drop;
            });

            if (m_running && m_runningSlot == task.slot)
                m_running->store(true);

            m_tasks.push_back(std::move(task));
        }
        else
            // Analysis goes first: renders wait for it
            m_tasks.push_front(std::move(task));

        m_pending++;
    }

    m_cv.notify_one();
}

FlexCache::Done FlexCache::Run(Task &task)
{
    Done done;

    switch (task.kind)
    {
    case Task::Kind::Transients:
        done.transients = DetectTransients(*task.source, task.cancel.get());
        break;
    case Task::Kind::Pitch:
        done.pitch = std::make_shared<PitchTrack>(TrackPitch(*task.source, task.cancel.get()));
        break;
    case Task::Kind::Tempo:
        done.tempo = DetectTempo(*task.source, task.beatsPerBar, task.cancel.get());
        break;
    case Task::Kind::Render:
    {
        auto channels { RenderFlex(task.job, task.cancel.get()) };

        if (!task.cancel->load() && !channels.empty())
            done.rendered = Source::FromSamples(std::move(channels), task.source->sampleRate, task.source->name);

        break;
    }
    }

    done.task = std::move(task);
    return done;
}

void FlexCache::work()
{
    while (true)
    {
        Task task;

        {
            std::unique_lock lock { m_mutex };
            m_cv.wait(lock, [this]{ return m_quit || !m_tasks.empty(); });

            if (m_quit)
                return;

            task = std::move(m_tasks.front());
            m_tasks.pop_front();
            m_running = task.cancel;
            m_runningSlot = task.kind == Task::Kind::Render ? task.slot : 0;
        }

        Done done { Run(task) };

        {
            std::lock_guard lock { m_mutex };
            m_running.reset();
            m_runningSlot = 0;
            m_pending--;
            m_done.push_back(std::move(done));
        }
    }
}

void FlexCache::take(Done &&done)
{
    Task &task { done.task };

    switch (task.kind)
    {
    case Task::Kind::Transients:
    {
        if (task.cancel->load())
            break;

        Analysis &a { analysis(task.source) };
        a.transients = std::move(done.transients);
        a.hasTransients = true;
        break;
    }
    case Task::Kind::Pitch:
    {
        if (task.cancel->load())
            break;

        analysis(task.source).pitch = std::move(done.pitch);
        break;
    }
    case Task::Kind::Tempo:
    {
        if (task.cancel->load())
            break;

        Analysis &a { analysis(task.source) };

        if (a.tempoAsked && !a.hasTempo)
        {
            a.tempo = done.tempo;
            a.tempoBar = task.beatsPerBar;
            a.hasTempo = true;
        }

        break;
    }
    case Task::Kind::Render:
        if (const auto asked { m_asked.find(task.slot) }; asked != m_asked.end() && asked->second == task.key)
            m_asked.erase(asked);

        if (!done.rendered)
            break;

        m_renders[task.key] = { done.rendered, task.job.from, ++m_clock };
        m_slots[task.slot] = task.key;
        trim();
        break;
    }
}

bool FlexCache::poll()
{
    std::vector<Done> done;

    {
        std::lock_guard lock { m_mutex };
        done.swap(m_done);
    }

    for (Done &d : done)
        take(std::move(d));

    // Analyses of sources that are gone
    std::erase_if(m_analysis, [](const auto &entry){ return entry.second.owner.expired(); });
    return !done.empty();
}

void FlexCache::keepSlots(const std::vector<uint64_t> &live)
{
    std::erase_if(m_slots, [&live](const auto &entry){ return std::find(live.begin(), live.end(), entry.first) == live.end(); });
}

bool FlexCache::busy() const
{
    std::lock_guard lock { m_mutex };
    return m_pending > 0 || !m_done.empty();
}

void FlexCache::trim()
{
    // Renders take memory (a region's audio each): past a budget, the least recently used go,
    // unless a region plays it now
    constexpr size_t Budget { size_t(768) << 20 };
    const auto bytes { [](const Render &r){ return size_t(r.source->frames) * size_t(std::max(1, r.source->channels)) * sizeof(float) * 2; } };
    size_t total { 0 };

    for (const auto &[key, r] : m_renders)
        total += bytes(r);

    while (total > Budget)
    {
        auto oldest { m_renders.end() };

        for (auto it = m_renders.begin(); it != m_renders.end(); ++it)
        {
            const bool playing { std::any_of(m_slots.begin(), m_slots.end(), [&it](const auto &s){ return s.second == it->first; }) };

            if (!playing && (oldest == m_renders.end() || it->second.used < oldest->second.used))
                oldest = it;
        }

        if (oldest == m_renders.end())
            break;

        total -= bytes(oldest->second);
        m_renders.erase(oldest);
    }
}
