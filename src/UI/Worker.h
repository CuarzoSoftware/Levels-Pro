#ifndef LV_WORKER_H
#define LV_WORKER_H

#include <CZ/Core/CZEventSource.h>
#include <CZ/Core/CZObject.h>
#include <deque>
#include <functional>
#include <memory>
#include <sys/eventfd.h>
#include <thread>

namespace LV
{

/**
 * @brief Runs slow work (decoding audio, bouncing) on another thread, one job at a time, and then
 *        its `done` back on the main thread.
 */
class Worker final : public CZ::CZObject
{
public:
    Worker() noexcept
    {
        m_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);

        if (m_fd >= 0)
            m_source = CZ::CZEventSource::Make(m_fd, EPOLLIN, CZ::CZOwn::Own, [this](int fd, uint32_t, CZ::CZEventSource*){
                eventfd_t value;
                eventfd_read(fd, &value);
                finished();
            });
    }

    ~Worker() noexcept
    {
        if (m_thread.joinable())
            m_thread.join();
    }

    /// @p work must not touch anything of the interface or the project: only what it captured.
    void run(std::function<void()> work, std::function<void()> done)
    {
        m_jobs.push_back({ std::move(work), std::move(done) });

        if (m_jobs.size() == 1)
            start();
    }

    bool busy() const noexcept { return !m_jobs.empty(); }

    /// Called on the main thread when it starts or finishes working.
    std::function<void()> onBusyChanged;

private:
    struct Job { std::function<void()> work, done; };

    void start()
    {
        if (onBusyChanged)
            onBusyChanged();

        // Without the event source there's no way back: the work is done right here
        if (!m_source)
        {
            m_jobs.front().work();
            finished();
            return;
        }

        m_thread = std::thread([this, work = m_jobs.front().work]{
            work();
            eventfd_write(m_fd, 1);
        });
    }

    void finished()
    {
        if (m_thread.joinable())
            m_thread.join();

        if (m_jobs.empty())
            return;

        const auto done { std::move(m_jobs.front().done) };
        m_jobs.pop_front();

        if (done)
            done();

        if (!m_jobs.empty())
            start();
        else if (onBusyChanged)
            onBusyChanged();
    }

    int m_fd { -1 };
    std::shared_ptr<CZ::CZEventSource> m_source;
    std::thread m_thread;
    std::deque<Job> m_jobs;
};

}

#endif
