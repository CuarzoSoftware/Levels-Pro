#include <UI/Session.h>
#include <UI/Widgets/Canvas.h>
#include <CZ/Core/CZTime.h>
#include <algorithm>
#include <cmath>

using namespace CZ;

namespace LV
{

void Level::feed(ChannelParams &params, float dt) noexcept
{
    constexpr float Falloff { 26.f };     // dB per second
    constexpr float HoldSeconds { 1.5f };

    for (int c = 0; c < 2; c++)
    {
        const float peak { params.takePeak(c) };
        const float now { peak > 1e-6f ? 20.f * std::log10(peak) : -120.f };
        db[c] = std::max(now, db[c] - Falloff * dt);

        if (now >= hold[c])
        {
            hold[c] = now;
            holdAge[c] = 0.f;
        }
        else if ((holdAge[c] += dt) > HoldSeconds)
            hold[c] = std::max(-120.f, hold[c] - Falloff * 2.f * dt);

        maxDb = std::max(maxDb, now);
    }
}

Session::Session() noexcept
{
    // What's heard follows every change of the project
    project.onChanged.subscribe(this, [this](uint32_t changes){
        // The tempo too: looped regions end at a bar
        if (changes & (Project::Structure | Project::Regions | Project::Tempo | Project::Plugins | Project::Routing | Project::Notes))
            publish();

        if (changes & Project::Cycle)
            engine.setCycle(project.state().cycle, project.state().cycleStart, project.state().cycleEnd);
    });

    m_timer.setCallback([this](CZTimer *timer){
        tick();
        timer->start(16);
    });
    m_timer.start(16);
}

Session::~Session() noexcept
{
    engine.stop();
}

uint64_t Session::shownSendAux() noexcept
{
    if (!shownSend(m_shownSend.trackId, m_shownSend.sendId))
        return 0;

    const Send *send { project.send(m_shownSend.trackId, m_shownSend.sendId) };
    const Track *aux { send ? project.busReceiver(send->bus) : nullptr };
    return aux && aux->id != m_shownSend.trackId ? aux->id : 0;
}

void Session::toggleShownSend(uint64_t trackId, uint64_t sendId) noexcept
{
    if (shownSend(trackId, sendId))
        m_shownSend = {};
    else
        m_shownSend = { trackId, sendId };

    onShownSendChanged.notify();
}

void Session::setBouncing(bool bouncing) noexcept
{
    if (bouncing == m_bouncing)
        return;

    if (bouncing)
    {
        // The audio thread lets go of everything (plug-ins can't be rendered by two threads)
        stop();
        auto empty { std::make_unique<MixSnapshot>() };
        empty->sampleRate = project.sampleRate();
        empty->master = std::make_shared<ChannelParams>();
        engine.publish(std::move(empty));
        engine.waitForSwap();
        m_bouncing = true;
    }
    else
    {
        m_bouncing = false;
        publish();
    }
}

void Session::publish() noexcept
{
    // A bounce is rendering the plug-ins: the audio thread gets them back when it's done (see setBouncing())
    if (m_bouncing)
        return;

    // The engine keeps running at the rate it was started with: a project at another rate restarts it
    if (engine.running() && engine.sampleRate() != project.sampleRate())
        engine.start(project.sampleRate());

    engine.publish(project.makeSnapshot());
    engine.setCycle(project.state().cycle, project.state().cycleStart, project.state().cycleEnd);
}

void Session::play() noexcept
{
    if (m_bouncing)
        return;

    if (playing())
        return;

    // With the cycle on, playback starts from its start (like Logic)
    const auto &s { project.state() };

    if (s.cycle && s.cycleEnd > s.cycleStart && (playhead() < s.cycleStart || playhead() >= s.cycleEnd))
        engine.locate(s.cycleStart);

    engine.play();
    onTransportChanged.notify();
}

void Session::stop() noexcept
{
    if (!playing())
        return;

    engine.pause();
    onTransportChanged.notify();
}

void Session::stopOrReturn() noexcept
{
    if (playing())
        stop();
    else
        locate(project.state().cycle && playhead() != project.state().cycleStart ? project.state().cycleStart : 0);
}

void Session::locate(int64_t frame) noexcept
{
    engine.locate(std::max<int64_t>(0, frame));
    onTick.notify();
}

void Session::setZoom(double pps, double anchorX) noexcept
{
    pps = std::clamp(pps, 1.0, 4000.0);

    if (pps == pxPerSecond)
        return;

    const double seconds { (anchorX + scrollX) / pxPerSecond };
    pxPerSecond = pps;
    scrollX = std::max(0.0, seconds * pps - anchorX);
    onViewChanged.notify();
}

void Session::setScroll(double x, double y) noexcept
{
    x = std::max(0.0, x);
    y = std::max(0.0, y);

    if (x == scrollX && y == scrollY)
        return;

    scrollX = x;
    scrollY = y;
    onViewChanged.notify();
}

double Session::gridStep() const noexcept
{
    const double beat { project.framesPerBeat() };
    const double pxPerBeat { beat / project.sampleRate() * pxPerSecond };

    if (pxPerBeat / 4.0 >= 9.0)
        return beat / 4.0;

    if (pxPerBeat >= 9.0)
        return beat;

    // Bars, then as many bars as needed for the lines not to crowd
    double step { project.framesPerBar() };
    double px { pxPerBeat * project.state().sigNum };

    while (px < 9.0)
    {
        step *= 2.0;
        px *= 2.0;
    }

    return step;
}

int64_t Session::snapFrame(int64_t frame) const noexcept
{
    if (!snap || Canvas::Ctrl())
        return frame;

    const double step { gridStep() };
    return int64_t(std::llround(std::round(double(frame) / step) * step));
}

void Session::tick() noexcept
{
    project.idlePlugins();

    const UInt64 now { CZTime::Us() };
    const float dt { m_lastTickUs ? std::min(0.25f, float(now - m_lastTickUs) * 1e-6f) : 0.016f };
    m_lastTickUs = now;
    engine.collectGarbage();

    for (auto &t : project.tracks())
        m_levels[t.params.get()].feed(*t.params, dt);

    m_levels[project.masterParams.get()].feed(*project.masterParams, dt);

    // Levels of tracks that are gone
    if (m_levels.size() > project.tracks().size() + 16)
        std::erase_if(m_levels, [this](const auto &entry){
            if (entry.first == project.masterParams.get())
                return false;

            for (const auto &t : project.tracks())
                if (t.params.get() == entry.first)
                    return false;

            return true;
        });

    onTick.notify();
}


/* ----------------------------------------- Live notes ------------------------------------------ */

void Session::playNote(int key, int velocity) noexcept
{
    if (key < 0 || key > 127)
        return;

    const size_t k { size_t(key) };

    if (velocity > 0)
    {
        const Track *t { project.track(project.selectedTrackId()) };

        if (!t || !t->instrumentTrack() || !t->instrument.instance)
            return;

        // A key held again: its note stops first
        if (auto held { m_liveTargets[k].lock() })
            held->liveNote(uint8_t(key), 0);

        m_liveTargets[k] = t->instrument.instance;
        t->instrument.instance->liveNote(uint8_t(key), uint8_t(std::clamp(velocity, 1, 127)));
        m_liveKeys.set(k);
    }
    else
    {
        if (auto held { m_liveTargets[k].lock() })
            held->liveNote(uint8_t(key), 0);

        m_liveTargets[k].reset();
        m_liveKeys.reset(k);
    }

    onLiveKeysChanged.notify();
}

void Session::stopNotes() noexcept
{
    if (m_liveKeys.none())
        return;

    for (int k = 0; k < 128; k++)
        if (m_liveKeys.test(size_t(k)))
            playNote(k, 0);
}

}
