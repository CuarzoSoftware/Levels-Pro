#include <UI/Session.h>
#include <UI/Widgets/Canvas.h>
#include <Audio/AudioFile.h>
#include <CZ/Core/CZTime.h>
#include <algorithm>
#include <cmath>
#include <ctime>
#include <set>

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
    settings.load();

    // What's heard follows every change of the project
    project.onChanged.subscribe(this, [this](uint32_t changes){
        // The tempo too: looped regions end at a bar. The selection: with input monitoring for
        // the selected track only
        if (changes & (Project::Structure | Project::Regions | Project::Tempo | Project::Plugins | Project::Routing | Project::Notes) ||
            (changes & Project::Selection && settings.focusedMonitoring))
            publish();

        if (changes & (Project::Selection | Project::Structure))
            engine.setMidiTrack(project.selectedTrackId());

        if (changes & Project::Cycle)
            engine.setCycle(project.state().cycle, project.state().cycleStart, project.state().cycleEnd);
    });

    m_timer.setCallback([this](CZTimer *timer){
        tick();
        timer->start(16);
    });
    m_timer.start(16);

    midi.setDisabled(settings.midiDisabled);
    midi.start();
    engine.setMidiInput(&midi);
    engine.setMidiTrack(project.selectedTrackId());
}

Session::~Session() noexcept
{
    engine.stop();
}

bool Session::startEngine() noexcept
{
    const bool ok { engine.start(project.sampleRate(), settings.audio) };
    engine.setMetronome(settings.metronome);
    publish();
    return ok;
}

void Session::applySettings() noexcept
{
    settings.save();
    midi.setDisabled(settings.midiDisabled);
    const AudioSetup &now { engine.setup() };

    if (!engine.running() || now.output != settings.audio.output || now.input != settings.audio.input ||
        now.bufferSize != settings.audio.bufferSize)
    {
        if (m_recording)
            stop();

        startEngine();
    }
    else
        publish(); // Monitoring may have changed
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

static std::set<const void*> ActiveWindows;

void Session::SetWindowActive(const void *window, bool active) noexcept
{
    if (active)
        ActiveWindows.insert(window);
    else
        ActiveWindows.erase(window);
}

void Session::updateLatency() noexcept
{
    static constexpr uint64_t BusyHoldMs { 3000 }, MidiHoldMs { 60000 };
    const uint64_t now { CZTime::Ms() };

    if (engine.midiKeys().any())
        m_lastMidiMs = now;

    if (!ActiveWindows.empty() || playing() || m_recording || m_live)
        m_lastBusyMs = now;

    // Asking for the small buffer is at once; letting it go waits (switching between the app's
    // windows, stopping and playing again, a pause while playing the keyboard)
    const bool low { (m_lastBusyMs && now - m_lastBusyMs < BusyHoldMs) || (m_lastMidiMs && now - m_lastMidiMs < MidiHoldMs) };
    engine.setLowLatency(low);
}

void Session::publish() noexcept
{
    // A bounce is rendering the plug-ins: the audio thread gets them back when it's done (see setBouncing())
    if (m_bouncing)
        return;

    // The engine keeps running at the rate it was started with: a project at another rate restarts it
    if (engine.running() && engine.sampleRate() != project.sampleRate())
        engine.start(project.sampleRate(), settings.audio);

    auto snap { project.makeSnapshot() };

    // What only the session knows: which inputs are heard, and where recordings go. The snapshot's
    // tracks are the project's, in order
    bool capture { false };

    for (size_t i = 0; i < snap->tracks.size() && i < project.tracks().size(); i++)
    {
        const Track &t { project.tracks()[i] };
        MixTrack &mt { snap->tracks[i] };

        if (t.instrumentTrack())
        {
            mt.midiMonitor = monitors(t);

            for (const Take &take : m_takes)
                mt.midiRecord |= take.midi && take.trackId == t.id;

            continue;
        }

        if (mt.input < 0)
            continue;

        mt.monitor = monitors(t);
        snap->live |= mt.monitor;
        capture |= t.recordEnabled || t.inputMonitoring;

        for (const Take &take : m_takes)
            if (take.trackId == t.id && take.buffer)
            {
                mt.record = take.buffer;
                capture = true;
            }
    }

    m_live = snap->live;
    engine.setCapture(capture);
    engine.publish(std::move(snap));
    engine.setCycle(project.state().cycle, project.state().cycleStart, project.state().cycleEnd);
}

bool Session::monitors(const Track &t) const noexcept
{
    if (!t.canRecord())
        return false;

    // MIDI keyboards play the selected instrument track anyway; I makes them play it when it
    // isn't (several can be played at once)
    if (t.instrumentTrack())
        return t.inputMonitoring && (!settings.focusedMonitoring || t.id == project.selectedTrackId());

    // Only its Input Monitoring button (I) makes it heard: arming it (R) doesn't. Software
    // monitoring off: none is (the interface's own direct monitoring is used instead)
    if (!t.inputMonitoring || !settings.softwareMonitoring)
        return false;

    // As in GarageBand: only the selected track's
    return !settings.focusedMonitoring || t.id == project.selectedTrackId();
}

uint64_t Session::focusedRecordTrack() const noexcept
{
    const Track *t { project.track(project.selectedTrackId()) };
    return t && t->canRecord() ? t->id : 0;
}

bool Session::record() noexcept
{
    if (m_bouncing || m_recording)
        return false;

    std::vector<uint64_t> ids { project.recordEnabledTracks() };

    if (ids.empty())
        if (const uint64_t focused { focusedRecordTrack() })
            ids.push_back(focused);

    if (ids.empty())
        return false;

    m_takes.clear();
    for (RecordedMidi stale[64]; engine.readRecordedMidi(stale, 64) > 0; ) {} // From a recording before, if any

    for (const uint64_t id : ids)
    {
        const Track &t { *project.track(id) };
        Take take;
        take.trackId = id;

        if (t.instrumentTrack())
        {
            // Its notes come from the engine (drainMidi()); the region starts where recording does
            take.midi = true;
            take.from = playhead();
        }
        else
            take.buffer = std::make_shared<RecordBuffer>(t.stereo ? 2 : 1, t.input.index, 1 << 19);

        m_takes.emplace_back(std::move(take));
    }

    m_recording = true;
    publish(); // The buffers go with the next snapshot (and the input device opens)

    // From stopped, the count-in first (bars of the click, the playhead held)
    const bool wasPlaying { playing() };
    const int64_t countIn { !wasPlaying && settings.countIn ? int64_t(std::llround(project.framesPerBar() * settings.countInBars)) : 0 };
    engine.record(countIn);

    if (!wasPlaying)
        engine.play();

    onTransportChanged.notify();
    return true;
}

void Session::drainMidi() noexcept
{
    RecordedMidi recorded[256];

    for (int n; (n = engine.readRecordedMidi(recorded, 256)) > 0; )
        for (int i = 0; i < n; i++)
            for (Take &take : m_takes)
                if (take.midi && take.trackId == recorded[i].trackId)
                    AddMidi(take, recorded[i].message, recorded[i].frame);

    // The region shows from where recording started, once the count-in is over
    for (Take &take : m_takes)
        if (take.midi && take.start < 0 && m_recording && !countingIn())
            take.start = take.from;
}

void Session::AddMidi(Take &take, const MidiMessage &m, int64_t frame) noexcept
{
    const uint8_t type { uint8_t(m.status & 0xF0) };
    const int key { m.data1 };

    const auto release { [&take, frame](int k){
        for (auto &n : take.notes)
            if (n.pitch == k && n.end < 0)
                n.end = std::max(frame, n.start + 1);
    } };

    if (type == 0x90 && m.data2 > 0)
    {
        release(key); // Played again while the pedal held it
        take.sustained.reset(size_t(key));
        take.notes.push_back({ frame, -1, uint8_t(key), m.data2 });
    }
    else if (type == 0x80 || type == 0x90)
    {
        // Notes hold on while the pedal is down (instruments get no controllers: it's in their lengths)
        if (take.sustain)
            take.sustained.set(size_t(key));
        else
            release(key);
    }
    else if (type == 0xB0 && key == 64)
    {
        take.sustain = m.data2 >= 64;

        if (!take.sustain)
        {
            for (int k = 0; k < 128; k++)
                if (take.sustained.test(size_t(k)))
                    release(k);

            take.sustained.reset();
        }
    }
}

void Session::Drain(std::vector<Take> &takes) noexcept
{
    for (Take &take : takes)
    {
        if (!take.buffer)
            continue;

        const size_t before { take.data[0].size() };
        take.buffer->read(take.data);

        if (take.start < 0)
            take.start = take.buffer->start();

        // The waveform's overview, a block at a time
        const size_t total { take.data[0].size() };
        size_t block { take.peaks.size() * TakeBlock };

        if (block > before)
            block -= TakeBlock; // The last one was partial: again

        take.peaks.resize(block / TakeBlock);

        for (; block < total; block += TakeBlock)
        {
            float lo { 0.f }, hi { 0.f };
            const size_t end { std::min(total, block + TakeBlock) };

            for (int c = 0; c < take.buffer->channels; c++)
                for (size_t i = block; i < end; i++)
                {
                    lo = std::min(lo, take.data[c][i]);
                    hi = std::max(hi, take.data[c][i]);
                }

            take.peaks.emplace_back(lo, hi);
        }
    }
}

void Session::finishRecording() noexcept
{
    if (!m_recording)
        return;

    // How late what's recorded is: from the output to the ears, and from the input to the engine
    const Engine::Latency latency { engine.latency() };
    const int rate { project.sampleRate() };
    const int64_t delay { std::llround((latency.output + latency.input) * rate) + settings.recordingDelay };

    // The audio thread lets go of the buffers before they're read for the last time
    engine.stopRecording();
    m_recording = false;
    std::vector<Take> takes;
    std::swap(takes, m_takes); // The next snapshot has no buffers
    publish();
    engine.waitForSwap();
    Drain(takes);
    std::swap(takes, m_takes);
    drainMidi(); // What's left in the engine's ring
    std::swap(takes, m_takes);

    std::vector<Project::Recording> recordings;
    finishMidiTakes(takes, recordings, std::llround(latency.output * rate));

    // Where the files go: the project's Audio Files folder (like Logic), or until it's saved somewhere else
    std::filesystem::path folder;

    if (!project.path().empty())
        folder = project.path().parent_path() / Project::AudioFolder;
    else
    {
        char stamp[32];
        const std::time_t now { std::time(nullptr) };
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%d", std::localtime(&now));
        folder = Project::UnsavedRecordingsDir() / stamp;
    }

    std::error_code ec;
    std::string errors;

    if (std::any_of(takes.begin(), takes.end(), [](const Take &take){ return take.buffer != nullptr; }))
        std::filesystem::create_directories(folder, ec);

    for (Take &take : takes)
    {
        const Track *t { project.track(take.trackId) };

        if (!t || take.start < 0 || !take.buffer)
            continue;

        // The sound recorded at a frame was played along with what was heard delay frames earlier
        const int64_t drop { std::max<int64_t>(0, delay) };
        const int64_t position { take.start + std::max<int64_t>(0, -delay) };

        if (take.frames() <= drop + rate / 100)
            continue;

        std::vector<std::vector<float>> channels;

        for (int c = 0; c < take.buffer->channels; c++)
            channels.emplace_back(take.data[c].begin() + drop, take.data[c].end());

        // "Audio 1#01", "Audio 1#02"… as Logic names them
        const bool aiff { settings.fileType == Settings::FileType::Aiff };
        std::string name;
        std::filesystem::path file;

        for (int n = 1; n < 10000; n++)
        {
            char number[8];
            std::snprintf(number, sizeof(number), "%02d", n);
            name = t->name + "#" + number;
            std::string safe { name };
            std::replace(safe.begin(), safe.end(), '/', '-');
            file = folder / (safe + (aiff ? ".aif" : ".wav"));

            if (!std::filesystem::exists(file, ec))
                break;
        }

        const float *data[2] { channels[0].data(), channels.size() > 1 ? channels[1].data() : nullptr };
        std::string error;
        const int64_t frames { int64_t(channels[0].size()) };
        const bool written { aiff ? WriteAiff(file, data, int(channels.size()), frames, rate, settings.bitDepth, error)
                                  : WriteWav(file, data, int(channels.size()), frames, rate, settings.bitDepth, error) };

        if (!written)
        {
            errors += t->name + ": " + error + "\n";
            continue;
        }

        auto source { Source::FromSamples(std::move(channels), rate, name) };

        if (!source)
            continue;

        source->path = file;
        recordings.push_back({ take.trackId, std::move(source), position });
    }

    project.addRecordings(recordings);

    if (!errors.empty() && alert)
        alert("The recording couldn't be saved", errors);
}

void Session::finishMidiTakes(std::vector<Take> &takes, std::vector<Project::Recording> &recordings, int64_t latency) noexcept
{
    const int64_t stop { engine.position() };
    const double bar { project.framesPerBar() };

    for (Take &take : takes)
    {
        if (!take.midi || take.start < 0 || !project.track(take.trackId))
            continue;

        // Notes still held end where recording stopped
        for (auto &n : take.notes)
            if (n.end < 0)
                n.end = std::max(stop, n.start + 1);

        if (take.notes.empty())
            continue; // Nothing played: no region, as in Logic

        // A region from the bar recording started in to the end of the bar it stopped in
        Project::Recording r;
        r.trackId = take.trackId;
        r.midi = true;
        r.position = int64_t(std::floor(double(take.start) / bar) * bar);
        const int64_t end { std::max(int64_t(std::ceil(double(std::max(stop, take.start + 1)) / bar) * bar), r.position + int64_t(bar)) };
        r.length = end - r.position;

        // Played along with what was heard: the output's latency earlier than the engine had them
        for (const auto &n : take.notes)
        {
            const int64_t start { std::clamp<int64_t>(n.start - latency, r.position, end - 1) };
            const int64_t noteEnd { std::clamp<int64_t>(n.end - latency, start + 1, end) };
            Note note;
            note.start = project.framesToTicks(start - r.position);
            note.length = std::max<int64_t>(1, project.framesToTicks(noteEnd - start));
            note.pitch = n.pitch;
            note.velocity = std::max<uint8_t>(1, n.velocity);
            r.notes.push_back(note);
        }

        recordings.push_back(std::move(r));
    }
}

void Session::toggleMetronome() noexcept
{
    settings.metronome = !settings.metronome;
    engine.setMetronome(settings.metronome);
    settings.save();
    onTransportChanged.notify();
}

void Session::toggleCountIn() noexcept
{
    settings.countIn = !settings.countIn;
    settings.save();
    onTransportChanged.notify();
}

void Session::setCountInBars(int bars) noexcept
{
    settings.countIn = bars > 0;

    if (bars > 0)
        settings.countInBars = std::clamp(bars, 1, 6);

    settings.save();
    onTransportChanged.notify();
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
    if (!playing() && !m_recording)
        return;

    engine.pause();
    finishRecording();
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
    // A recording goes on from where it started: moving the playhead ends it
    if (m_recording)
        stop();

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
    // A plug-in's latency changed: the mix is compensated again
    if (project.idlePlugins())
        publish();

    const UInt64 now { CZTime::Us() };
    const float dt { m_lastTickUs ? std::min(0.25f, float(now - m_lastTickUs) * 1e-6f) : 0.016f };
    m_lastTickUs = now;
    engine.collectGarbage();

    if (m_recording)
    {
        Drain(m_takes);
        drainMidi();
    }

    updateLatency();

    if (const std::bitset<128> keys { engine.midiKeys() }; keys != m_midiKeys)
    {
        m_midiKeys = keys;
        m_shownKeys = m_liveKeys | m_midiKeys;
        onLiveKeysChanged.notify();
    }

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

    m_shownKeys = m_liveKeys | m_midiKeys;
    onLiveKeysChanged.notify();
}

void Session::sendMidi(uint8_t status, uint8_t data1, uint8_t data2) noexcept
{
    engine.sendMidi({ status, uint8_t(data1 & 0x7F), uint8_t(data2 & 0x7F) });
    m_lastMidiMs = CZTime::Ms(); // Played: the small buffer for a while (see updateLatency())
    engine.setLowLatency(true);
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
