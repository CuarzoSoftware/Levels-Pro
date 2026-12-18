#include <UI/Session.h>
#include <map>
#include <CZ/AK/Nodes/AKCanvas.h>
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
        // A new sample rate (Project Settings, or undoing it): the playhead keeps its time
        const int rate { project.sampleRate() };
        const bool newRate { m_projectRate != 0 && rate != m_projectRate };
        const int64_t at { playhead() };

        if (newRate)
            stop();

        // The tempo too: looped regions end at a bar. The selection: with input monitoring for
        // the selected track only
        if (changes & (Project::Structure | Project::Regions | Project::Tempo | Project::Plugins | Project::Routing | Project::Notes | Project::Automation |
                       Project::Flex | Project::FlexAudio) ||
            (changes & Project::Selection && (settings.focusedMonitoring || m_tunerShown)))
            publish();

        if (newRate)
            locate(int64_t(std::llround(double(at) * double(rate) / double(m_projectRate))));

        m_projectRate = rate;

        if (changes & (Project::Selection | Project::Structure))
            engine.setMidiTrack(project.selectedTrackId());

        if (changes & Project::Cycle)
            engine.setCycle(project.state().cycle, project.state().cycleStart, project.state().cycleEnd);

        // Varispeed (a project's own, like Logic's)
        if (changes & (Project::Flex | Project::Meta))
        {
            const Varispeed &v { project.varispeed() };
            engine.setVarispeed(v.rate(), v.mode == Varispeed::Mode::SpeedOnly);
        }
    });

    m_projectRate = project.sampleRate();
    project.controlMoved = [this](uint64_t trackId, const AutoTarget &target, float value){ controlChanged(trackId, target, value); };

    m_timer.setCallback([this](CZTimer *timer){
        tick();

        // Every frame, unless nothing can move: stopped, nothing heard (the meters are down) and no
        // plug-in window shown. Then a few times a second (it'd keep the CPU busy for nothing)
        const bool idle { !playing() && !m_recording && engine.quiet() && pluginWindowsShown == 0 && m_midiKeys.none() };
        timer->start(idle ? 100 : 16);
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
    applyMetronome();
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

void Session::showSend(uint64_t trackId, uint64_t sendId) noexcept
{
    if (!project.send(trackId, sendId))
        return;

    project.selectTrack(trackId);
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
    // tracks are found by id: it leaves out folders and the auxes among the tracks (stacks' mains,
    // a multi-output instrument's channels), so its indexes aren't the project's
    bool capture { false };

    for (MixTrack &mt : snap->tracks)
    {
        const Track *found { project.track(mt.id) };

        if (!found)
            continue;

        const Track &t { *found };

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
    capture |= m_tunerShown && tunerTrack();
    engine.setCapture(capture);
    updateTuner();
    engine.publish(std::move(snap));
    engine.setCycle(project.state().cycle, project.state().cycleStart, project.state().cycleEnd);
}

const Track *Session::tunerTrack() const noexcept
{
    const Track *t { project.track(project.selectedTrackId()) };
    return t && t->recordsAudio() ? t : nullptr;
}

void Session::setTunerShown(bool shown) noexcept
{
    if (m_tunerShown == shown)
        return;

    m_tunerShown = shown;
    publish(); // Opens the input device (or lets it go)
    onTunerChanged.notify();
}

void Session::setTunerMute(bool mute) noexcept
{
    m_tunerMute = mute;
    updateTuner();
    onTunerChanged.notify();
}

void Session::updateTuner() noexcept
{
    const Track *t { m_tunerShown ? tunerTrack() : nullptr };
    engine.setTuner(t ? t->input.index : -1, t && t->stereo, t && m_tunerMute);
    const uint64_t id { t ? t->id : 0 };

    if (id != m_tunerTrackId)
    {
        m_tunerTrackId = id;
        onTunerChanged.notify();
    }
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

    // One buffer per input (and format): the tracks recording the same one share it, and its file
    std::map<std::pair<int, int>, Take> byInput;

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
        {
            const std::pair<int, int> key { t.input.index, t.stereo ? 2 : 1 };
            auto it { byInput.find(key) };

            if (it == byInput.end())
            {
                Take shared;
                shared.buffer = std::make_shared<RecordBuffer>(key.second, key.first, 1 << 19);
                shared.audio = std::make_shared<TakeAudio>(key.second);
                it = byInput.emplace(key, std::move(shared)).first;
            }

            take.buffer = it->second.buffer;
            take.audio = it->second.audio;
        }

        m_takes.emplace_back(std::move(take));
    }

    // The cycle: recording goes round it, each pass a take. From stopped it starts at the cycle's
    // start, like playing
    const auto &st { project.state() };
    m_recCycle = { st.cycle && st.cycleEnd > st.cycleStart, st.cycleStart, st.cycleEnd };
    m_recWrapped = false;

    if (m_recCycle.on && !playing() && playhead() != st.cycleStart)
        engine.locate(st.cycleStart);

    m_recLastPos = playhead();

    for (Take &take : m_takes)
        if (take.midi)
            take.from = playhead();

    m_recording = true;
    publish(); // The buffers go with the next snapshot (and the input device opens)

    // From stopped, the count-in first (bars of the click, the playhead held)
    const bool wasPlaying { playing() };
    const int64_t countIn { !wasPlaying && settings.countIn ? int64_t(std::llround(project.framesPerBar() * settings.countInBars)) : 0 };
    engine.record(countIn);

    if (!wasPlaying)
    {
        engine.play();
        startedPlaying();
    }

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
    // Each input's buffer is read once (its takes share what it recorded, see TakeAudio)
    std::vector<const TakeAudio*> read;

    for (Take &take : takes)
    {
        if (!take.buffer || !take.audio)
            continue;

        if (std::find(read.begin(), read.end(), take.audio.get()) != read.end())
        {
            if (take.start < 0)
                take.start = take.buffer->start();
            continue;
        }

        read.push_back(take.audio.get());
        TakeAudio &audio { *take.audio };
        const int64_t before { audio.samples.frames() };
        take.buffer->read(audio.samples);

        if (take.start < 0)
            take.start = take.buffer->start();

        // The waveform's overview, a block at a time
        const int64_t total { audio.samples.frames() };
        int64_t block { int64_t(audio.peaks.size()) * TakeBlock };

        if (block > before)
            block -= TakeBlock; // The last one was partial: again

        audio.peaks.resize(size_t(block / TakeBlock));

        for (; block < total; block += TakeBlock)
        {
            float lo { 0.f }, hi { 0.f };
            const int64_t end { std::min(total, block + TakeBlock) };

            for (int c = 0; c < audio.samples.channels(); c++)
                for (int64_t i = block; i < end; )
                {
                    const float *p { audio.samples.at(c, i) };
                    const int64_t n { audio.samples.span(i, end) };

                    for (int64_t k = 0; k < n; k++)
                    {
                        lo = std::min(lo, p[k]);
                        hi = std::max(hi, p[k]);
                    }

                    i += n;
                }

            audio.peaks.emplace_back(lo, hi);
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

    // Each input's audio is saved once (named after the first track recording it): the tracks
    // that recorded it get a region of that same file
    struct Saved { std::shared_ptr<const Source> source; int64_t position { 0 }, frames { 0 }; };
    std::map<const TakeAudio*, Saved> saved;

    for (Take &take : takes)
    {
        const Track *t { project.track(take.trackId) };

        if (!t || take.start < 0 || !take.buffer || !take.audio)
            continue;

        auto it { saved.find(take.audio.get()) };

        if (it == saved.end())
        {
            it = saved.emplace(take.audio.get(), Saved {}).first; // Stays empty if it can't be saved

            // The sound recorded at a frame was played along with what was heard delay frames earlier
            const int64_t drop { std::max<int64_t>(0, delay) };
            const int64_t position { take.start + std::max<int64_t>(0, -delay) };

            if (take.frames() <= drop + rate / 100)
                continue;

            std::vector<std::vector<float>> channels;

            for (int c = 0; c < take.audio->samples.channels(); c++)
                channels.push_back(take.audio->samples.copy(c, drop, take.frames()));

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
            it->second = { std::move(source), position, frames };
        }

        const Saved &audio { it->second };

        if (!audio.source)
            continue;

        Project::Recording rec;
        rec.trackId = take.trackId;
        rec.position = audio.position;
        rec.passes = passes(audio.position, audio.frames);
        rec.takeFolder = settings.takeFolders;
        rec.source = audio.source;
        recordings.push_back(std::move(rec));
    }

    project.addRecordings(recordings);

    if (!errors.empty() && alert)
        alert("The recording couldn't be saved", errors);
}

std::vector<Project::Recording::Pass> Session::passes(int64_t start, int64_t frames) const
{
    const int64_t cycle { m_recCycle.end - m_recCycle.start };

    if (!m_recCycle.on || cycle <= 0 || start >= m_recCycle.end || start + frames <= m_recCycle.end)
        return { { start, 0, frames } };

    // The first pass up to the cycle's end, then once round it each time
    std::vector<Project::Recording::Pass> out { { start, 0, m_recCycle.end - start } };

    for (int64_t done = m_recCycle.end - start; done < frames; done += cycle)
        out.push_back({ m_recCycle.start, done, std::min(cycle, frames - done) });

    // Stopped right after going round: that bit isn't a take
    if (out.size() > 1 && out.back().length < int64_t(project.framesPerBeat()))
        out.pop_back();

    return out;
}

int64_t Session::passStart(const Take &take, int64_t &skip) const noexcept
{
    skip = 0;
    const int64_t cycle { m_recCycle.end - m_recCycle.start };

    if (!m_recording || !m_recCycle.on || cycle <= 0 || take.start < 0 || take.start >= m_recCycle.end)
        return take.start;

    const int64_t first { m_recCycle.end - take.start };

    if (take.midi)
        return m_recWrapped ? m_recCycle.start : take.start;

    if (take.frames() < first)
        return take.start;

    skip = first + (take.frames() - first) / cycle * cycle;
    return m_recCycle.start;
}

bool Session::previousPass(const Take &take, int64_t &start, int64_t &skip, int64_t &length) const noexcept
{
    int64_t current { 0 };

    if (take.midi || passStart(take, current) < 0 || current <= 0)
        return false;

    // The first pass went from where recording started to the cycle's end, the others round it
    const int64_t first { m_recCycle.end - take.start };
    start = current == first ? take.start : m_recCycle.start;
    length = m_recCycle.end - start;
    skip = current - length;
    return skip >= 0;
}

void Session::finishMidiTakes(std::vector<Take> &takes, std::vector<Project::Recording> &recordings, int64_t latency) noexcept
{
    const int64_t stop { engine.position() };
    // The bar a frame is in, where it starts and where the next one does
    const auto barStart { [this](int64_t frame){ return project.barFrame(project.barAtFrame(frame)); } };
    const auto barEnd { [this](int64_t frame){
        const int64_t bar { project.barAtFrame(frame) };
        return project.barFrame(bar) == frame ? frame : project.barFrame(bar + 1); } };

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

        // A region from the bar recording started in to the end of the bar it stopped in. Gone
        // round the cycle: the passes merged in one region, up to the cycle's end
        Project::Recording r;
        r.trackId = take.trackId;
        r.midi = true;
        r.position = barStart(take.start);
        int64_t last { stop };

        if (m_recWrapped)
        {
            r.position = barStart(std::min(take.start, m_recCycle.start));
            last = m_recCycle.end;

            // Held across the cycle's end: up to it
            for (auto &n : take.notes)
                if (n.end <= n.start)
                    n.end = m_recCycle.end;
        }

        const int64_t end { std::max(barEnd(std::max(last, take.start + 1)), project.barFrame(project.barAtFrame(r.position) + 1)) };
        r.length = end - r.position;
        r.midiOverlap = settings.midiOverlap;

        // Played along with what was heard: the output's latency earlier than the engine had them
        for (const auto &n : take.notes)
        {
            const int64_t start { std::clamp<int64_t>(n.start - latency, r.position, end - 1) };
            const int64_t noteEnd { std::clamp<int64_t>(n.end - latency, start + 1, end) };
            Note note;
            note.start = project.ticksBetween(r.position, start);
            note.length = std::max<int64_t>(1, project.ticksBetween(start, noteEnd));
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
    applyMetronome();
}

void Session::applyMetronome() noexcept
{
    const Settings &s { settings };
    const bool on { s.metronome };
    engine.setMetronome(on && (s.clickSimple || s.clickWhilePlaying), on && (s.clickSimple || (s.clickWhileRecording && !s.clickOnlyCountIn)));
    engine.setClickGain(std::pow(10.f, s.clickVolumeDb / 20.f));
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

    // With the cycle on, playback always starts from its start (Logic's left locator)
    const auto &s { project.state() };

    if (s.cycle && s.cycleEnd > s.cycleStart && playhead() != s.cycleStart)
        engine.locate(s.cycleStart);

    engine.play();
    startedPlaying();

    if (settings.catchOnPlay)
    {
        setCatch(false, true);
        setCatch(true, true);
    }

    onTransportChanged.notify();
}

void Session::stop() noexcept
{
    if (!playing() && !m_recording)
        return;

    engine.pause();
    finishRecording();
    finishPasses();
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

    // What's being written ends where the playhead was; the controls moved while stopped follow
    // their automation again from where it goes (Write goes on writing from there)
    finishPasses(false);
    releaseStoppedHolds();
    engine.locate(std::max<int64_t>(0, frame));

    if (playing())
        startedPlaying();

    if (settings.catchOnMove)
    {
        setCatch(false, true);
        setCatch(true, true);
    }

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
    // At the project's start (what the grid's lines are drawn and snapped by: gridTicks())
    return double(gridTicks()) * project.framesPerTick();
}

int64_t Session::gridTicks() const noexcept
{
    const double beatTicks { double(Ppq * 4 / std::max(1, project.state().sigDen)) };
    const double pxPerBeat { beatTicks * project.framesPerTick() / project.sampleRate() * pxPerSecond };

    if (pxPerBeat / 4.0 >= 9.0)
        return Ppq / 4;

    if (pxPerBeat >= 9.0)
        return int64_t(beatTicks);

    // Bars, then as many bars as needed for the lines not to crowd (negative: bars)
    int64_t bars { 1 };
    double px { pxPerBeat * project.state().sigNum };

    while (px < 9.0)
    {
        bars *= 2;
        px *= 2.0;
    }

    return -bars;
}

int64_t Session::snapTicks(int64_t frame, int64_t step) const noexcept
{
    // From the start of the bar it's in (bars where the time map puts them); a negative step: bars
    const TimeMap &map { project.timeMap() };
    const double tick { project.tickAt(double(frame)) };
    int64_t bar { map.barAt(tick) };
    double at;

    if (step < 0)
    {
        const int64_t every { -step };
        bar -= ((bar % every) + every) % every;
        const double a { double(map.barTick(bar)) }, b { double(map.barTick(bar + every)) };
        at = tick - a <= b - tick ? a : b;
    }
    else
    {
        const double start { double(map.barTick(bar)) }, end { double(map.barTick(bar + 1)) };
        at = std::min(end, start + std::round((tick - start) / double(std::max<int64_t>(1, step))) * double(step));
    }

    return int64_t(std::llround(map.frameAt(at)));
}

void Session::setMarquee(Marquee m) noexcept
{
    if (m.empty())
        m = {};

    if (m.from == marquee.from && m.to == marquee.to && m.tracks == marquee.tracks)
        return;

    marquee = std::move(m);
    onMarqueeChanged.notify();
}

void Session::setCatch(bool editor, bool on) noexcept
{
    bool &which { editor ? catchEditor : catchTracks };

    if (which == on)
        return;

    which = on;
    onCatchChanged.notify();
}

void Session::setTool(ToolSlot slot, Tool tool) noexcept
{
    Tool &which { slot == ToolSlot::Left ? leftTool : slot == ToolSlot::Command ? cmdTool : rightTool };

    if (which == tool || tool == Tool::Count)
        return;

    which = tool;
    onToolChanged.notify();
}

int64_t Session::snapFrame(int64_t frame) const noexcept
{
    if (!snap || AKCanvas::Ctrl())
        return frame;

    return snapTicks(frame, gridTicks());
}

void Session::tick() noexcept
{
    // A plug-in's latency changed: the mix is compensated again
    if (project.idlePlugins())
        publish();

    // Flex: transients, pitch or flexed audio came (drawn, and played)
    if (project.flexCache().poll())
        project.onChanged.notify(Project::FlexAudio);

    const UInt64 now { CZTime::Us() };
    const float dt { m_lastTickUs ? std::min(0.25f, float(now - m_lastTickUs) * 1e-6f) : 0.016f };
    m_lastTickUs = now;
    engine.collectGarbage();

    if (m_recording)
    {
        Drain(m_takes);
        drainMidi();

        // Back at the cycle's start: a new pass
        if (const int64_t pos { playhead() }; m_recCycle.on && pos < m_recLastPos && !countingIn())
            m_recWrapped = true;

        m_recLastPos = playhead();
    }

    // Playback stops at Project End (not while recording, nor with the cycle on: like Logic)
    if (playing() && !m_recording && !project.state().cycle && playhead() >= project.loopLimit())
        stop();

    drainPluginEdits();
    writeAutomation();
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

namespace LV
{

/* ------------------------------------------ Automation ----------------------------------------- */

bool Session::autoPlays(const Track &track, const AutoTarget &target) const noexcept
{
    const AutoLane *l { track.lane(target) };
    return track.autoMode != AutoMode::Off && l && !l->off && !l->points.empty() && !l->live->touched.load(std::memory_order_relaxed);
}

float Session::autoValueNow(const Track &track, const AutoTarget &target) const
{
    if (autoPlays(track, target))
    {
        // What the audio thread plays (it knows the delay compensation), or the lane here
        const AutoLane &l { *track.lane(target) };

        if (const float v { l.live->value.load(std::memory_order_relaxed) }; v >= 0.f)
            return v;

        return AutoValueAt(l.points, playhead(), project.autoStepped(track, target));
    }

    return project.autoControlValue(track, target);
}

Session::AutoPass *Session::pass(uint64_t trackId, const AutoTarget &target) noexcept
{
    for (auto &p : m_passes)
        if (p.trackId == trackId && p.target == target)
            return &p;

    return nullptr;
}

Session::AutoPass *Session::startPass(uint64_t trackId, const AutoTarget &target, float value) noexcept
{
    AutoLane *l { project.autoLane(trackId, target) };

    if (!l)
        return nullptr;

    const int64_t at { playhead() };
    AutoPass p;
    p.trackId = trackId;
    p.target = target;
    p.from = at;
    p.before = l->points;
    p.value = value;

    // From what was there: the lane's value where it starts (a lane without points: the control's
    // value before, from the project's start, as it sounded so far)
    if (l->points.empty())
    {
        const Track *t { project.track(trackId) };
        const float was { t ? project.autoControlValue(*t, target) : value };
        p.from = 0;
        p.points.push_back({ 0, was });
        p.points.push_back({ at, was });
    }
    else if (const Track *t { project.track(trackId) })
        p.points.push_back({ at, AutoValueAt(l->points, at, project.autoStepped(*t, target)) });

    p.points.push_back({ at, value });

    // The control as the user sets it from now on, not the lane (the audio thread leaves it alone)
    l->live->touched.store(true, std::memory_order_relaxed);

    // Shown on the track's lane (like Logic: what's written is what's shown)
    if (project.autoView())
        if (const Track *t { project.track(trackId) }; t && !(t->autoShown == target) &&
            std::find(t->autoSubLanes.begin(), t->autoSubLanes.end(), target) == t->autoSubLanes.end())
            project.showAutomation(trackId, target);

    m_passes.push_back(std::move(p));
    return &m_passes.back();
}

void Session::touchControl(uint64_t trackId, const AutoTarget &target, bool down) noexcept
{
    const Track *t { project.track(trackId) };

    if (!t)
        return;

    if (down)
        autoselect(*t, target);

    if (!playing() || !AutoModeWrites(t->autoMode) || !settings.writesAutomation(target.kind))
        return;

    AutoPass *p { pass(trackId, target) };

    if (down)
    {
        if (!p)
        {
            // From what plays now: the control takes the automation's value (it moves from there)
            const float now { autoValueNow(*t, target) };

            if (autoPlays(*t, target))
            {
                const auto moved { project.controlMoved };
                project.controlMoved = nullptr;
                project.setAutoControlValue(trackId, target, now);
                project.controlMoved = moved;
            }

            p = startPass(trackId, target, now);
        }

        if (p)
            p->held = true;

        return;
    }

    if (!p)
        return;

    p->held = false;

    // Touch: back to what was there (Latch and Write go on until the transport stops)
    if (t->autoMode == AutoMode::Touch)
        finishPass(size_t(p - m_passes.data()), playhead(), true);
}

void Session::controlChanged(uint64_t trackId, const AutoTarget &target, float value) noexcept
{
    Track *t { project.track(trackId) };

    if (!t)
        return;

    // A plug-in's parameter isn't in the model, but it's saved with the project
    if (target.kind == AutoTarget::Kind::Plugin)
        project.markDirty();

    // Not held (a click, the wheel, a switch): it's chosen as it's changed
    if (!pass(trackId, target))
        autoselect(*t, target);

    if (!playing())
    {
        // Stopped: modes are ignored. A control with automation stays as it's set until playing
        // starts or the playhead moves (then it follows its automation again, like Logic's)
        if (t->autoMode != AutoMode::Off)
            if (AutoLane *l { t->lane(target) }; l && !l->points.empty() && !l->live->touched.exchange(true))
                m_stoppedHolds.push_back(l->live);

        return;
    }

    if (!AutoModeWrites(t->autoMode) || !settings.writesAutomation(target.kind))
        return;

    AutoPass *p { pass(trackId, target) };

    if (!p)
    {
        // Moved without being held (a click, the wheel, a switch): Latch and Write go on from
        // here; Touch writes it at the playhead and goes back
        p = startPass(trackId, target, value);

        if (!p)
            return;

        if (t->autoMode == AutoMode::Touch && target.kind != AutoTarget::Kind::Mute)
        {
            finishPass(size_t(p - m_passes.data()), playhead(), true);
            return;
        }
    }

    const int64_t at { std::max(playhead(), p->points.empty() ? p->from : p->points.back().frame) };

    // The old value held up to here (a switch steps; a control left still, then moved, too)
    if (!p->points.empty() && p->points.back().value != value &&
        (project.autoStepped(*t, target) || at - p->points.back().frame > int64_t(0.05 * project.sampleRate())))
        p->points.push_back({ at, p->points.back().value });

    p->points.push_back({ at, value });
    p->value = value;
}

void Session::writeAutomation() noexcept
{
    // A track turned to Write while playing: it writes from here
    if (playing() && !m_bouncing)
        for (const auto *list : { &project.tracks(), &project.auxes() })
            for (const auto &t : *list)
                if (t.autoMode == AutoMode::Write && std::find(m_writing.begin(), m_writing.end(), t.id) == m_writing.end())
                {
                    startWritePasses(false);
                    break;
                }

    if (m_passes.empty())
    {
        m_lastWritePos = -1;
        return;
    }

    // Stopped some other way (a bounce, the end): done
    if (!playing())
    {
        finishPasses();
        return;
    }

    const int64_t now { playhead() };

    // Gone back (the cycle went round, a jump): what was written ends where it got to, and what's
    // still held (or latched) goes on from here
    if (m_lastWritePos >= 0 && now < m_lastWritePos)
    {
        const int64_t end { m_lastWritePos };
        std::vector<std::tuple<uint64_t, AutoTarget, float, bool>> again;

        for (const auto &p : m_passes)
            again.emplace_back(p.trackId, p.target, p.value, p.held);

        while (!m_passes.empty())
            finishPass(m_passes.size() - 1, end, false);

        for (const auto &[trackId, target, value, held] : again)
            if (AutoPass *p { startPass(trackId, target, value) })
                p->held = held;
    }

    // The value held goes on being written (a point per tick while it changes, the last one at the end)
    for (auto &p : m_passes)
        if (!p.points.empty() && now > p.points.back().frame && p.points.back().value != p.value)
            p.points.push_back({ now, p.value });

    m_lastWritePos = now;
}

void Session::finishPass(size_t index, int64_t end, bool ramp) noexcept
{
    if (index >= m_passes.size())
        return;

    AutoPass p { std::move(m_passes[index]) };
    m_passes.erase(m_passes.begin() + long(index));
    Track *t { project.track(p.trackId) };

    if (AutoLane *l { t ? t->lane(p.target) : nullptr })
        l->live->touched.store(false, std::memory_order_relaxed);

    if (!t || p.points.empty())
        return;

    end = std::max(end, p.points.back().frame);
    std::vector<AutoPoint> points { std::move(p.points) };
    points.push_back({ end, p.value });
    int64_t to { end };

    // Touch: back to what was there, over the ramp time. Latch and Write: right there, if there's
    // more of it ahead (else the lane holds the last value)
    if (ramp && !p.before.empty())
    {
        to = end + autoRampFrames();
        points.push_back({ to, AutoValueAt(p.before, to, project.autoStepped(*t, p.target)) });
    }
    else if (!p.before.empty() && p.before.back().frame > end)
        points.push_back({ end, AutoValueAt(p.before, end, project.autoStepped(*t, p.target)) });

    // Fewer points: those on the line between their neighbours (within a hair) go
    std::vector<AutoPoint> thin;

    // The same point twice: once
    points.erase(std::unique(points.begin(), points.end(), [](const AutoPoint &a, const AutoPoint &b){
        return a.frame == b.frame && a.value == b.value; }), points.end());

    for (size_t i = 0; i < points.size(); i++)
    {
        if (i > 0 && i + 1 < points.size() && !thin.empty())
        {
            const AutoPoint &a { thin.back() }, &b { points[i] }, &c { points[i + 1] };
            const double span { double(c.frame - a.frame) };
            const float expected { span > 0.0 ? a.value + (c.value - a.value) * float(double(b.frame - a.frame) / span) : a.value };

            if (std::abs(expected - b.value) < 0.002f && b.frame != a.frame && b.frame != c.frame)
                continue;
        }

        thin.push_back(points[i]);
    }

    project.pushUndo();
    project.writeAutomation(p.trackId, p.target, p.from, to, thin);
}

void Session::finishPasses(bool stopped) noexcept
{
    const int64_t end { m_lastWritePos >= 0 ? m_lastWritePos : playhead() };

    while (!m_passes.empty())
        finishPass(m_passes.size() - 1, end, false);

    m_lastWritePos = -1;

    if (!stopped)
        return;

    // Write turns into Touch once it played (Settings › Automation › Write Mode Changes To)
    bool any { false };

    for (const uint64_t id : m_writing)
        if (Track *t { project.track(id) }; t && t->autoMode == AutoMode::Write)
        {
            t->autoMode = settings.writeModeChangesTo;
            any = true;
        }

    m_writing.clear();

    if (any)
        project.changed(Project::Automation);
}

void Session::startedPlaying() noexcept
{
    releaseStoppedHolds();
    m_lastWritePos = playhead();
    startWritePasses(true);
}

void Session::startWritePasses(bool all) noexcept
{
    // Write: every lane with points is written over from here, with its control as it is (the
    // value it plays here, until it's moved). Not @p all: the tracks that just turned to Write
    for (auto *list : { &project.tracks(), &project.auxes() })
        for (auto &t : *list)
        {
            if (t.autoMode != AutoMode::Write)
                continue;

            if (std::find(m_writing.begin(), m_writing.end(), t.id) == m_writing.end())
                m_writing.push_back(t.id);
            else if (!all)
                continue;

            std::vector<AutoTarget> targets;

            for (const auto &l : t.automation)
                if (!l.points.empty() && !l.off && settings.writesAutomation(l.target.kind))
                    targets.push_back(l.target);

            for (const AutoTarget &target : targets)
            {
                const AutoLane *l { t.lane(target) };
                const float v { AutoValueAt(l->points, playhead(), project.autoStepped(t, target)) };
                const auto moved { project.controlMoved };
                project.controlMoved = nullptr;
                project.setAutoControlValue(t.id, target, v);
                project.controlMoved = moved;
                startPass(t.id, target, v);
            }
        }
}

void Session::autoselect(const Track &track, const AutoTarget &target) noexcept
{
    // Mix › Autoselect Automation Parameter in Read Mode: the track's lane shows what was clicked
    if (!settings.autoselectParameter || track.autoMode != AutoMode::Read || !project.autoView())
        return;

    if (!(track.autoShown == target) || track.autoDisplayOff)
        later ? later([this, id = track.id, target]{ project.showAutomation(id, target); }) : project.showAutomation(track.id, target);
}

void Session::regionsMoved(const std::vector<Project::AutoMove> &moves, bool copy)
{
    using Move = Settings::MoveAutomation;

    if (settings.moveAutomation == Move::Never || !project.automationUnder(moves))
        return;

    if (settings.moveAutomation == Move::Always || !confirm)
    {
        project.moveAutomation(moves, copy, autoRampFrames());
        return;
    }

    confirm(copy ? "Do you want to copy the track automation with the regions?" : "Do you want to move the track automation with the regions?",
            "You can choose what happens from now on in Settings › Automation (Move Track Automation with Regions).",
            copy ? "Don’t Copy" : "Don’t Move", copy ? "Copy" : "Move", [this, moves, copy]{
        project.moveAutomation(moves, copy, autoRampFrames());
    });
}

double Session::autoGridStep() const noexcept
{
    const int64_t ticks { autoGridTicks() };
    return ticks < 0 ? project.framesPerBar() * double(-ticks) : double(ticks) * project.framesPerTick();
}

int64_t Session::autoGridTicks() const noexcept
{
    const int note { settings.snapAutomationNote };

    if (note <= 0)
        return gridTicks();

    if (note == 1)
        return -1;

    // A 1/n note: n of them in a whole note (four quarters); triplets, three in the space of two
    return std::max<int64_t>(1, Ppq * 4 / note * (settings.snapAutomationTriplet ? 2 : 3) / 3);
}

int64_t Session::snapAutoFrame(int64_t frame) const noexcept
{
    if (!settings.snapAutomation || AKCanvas::Ctrl())
        return frame;

    const int64_t snapped { snapTicks(frame, autoGridTicks()) };
    return std::max<int64_t>(0, project.ticksToFrames(project.framesToTicks(snapped) + settings.snapAutomationOffset));
}

void Session::releaseStoppedHolds() noexcept
{
    for (const auto &live : m_stoppedHolds)
        live->touched.store(false, std::memory_order_relaxed);

    m_stoppedHolds.clear();
}

void Session::drainPluginEdits() noexcept
{
    // What the user did in the plug-ins' own interfaces: holds and values of their parameters
    for (auto &t : project.tracks())
    {
        const auto drain { [&](ParamSource *source, uint64_t slotId) {
            if (!source)
                return;

            m_edits.clear();
            source->takeEdits(m_edits);

            // A value set in its interface, or a state it says changed: saved with the project
            if (source->takeStateChanged() || std::any_of(m_edits.begin(), m_edits.end(), [](const auto &e){ return e.type == ParamSource::Edit::Value; }))
                project.markDirty();

            for (const auto &e : m_edits)
            {
                const AutoTarget target { AutoTarget::Kind::Plugin, slotId, e.id };

                if (e.type != ParamSource::Edit::Value)
                {
                    touchControl(t.id, target, e.type == ParamSource::Edit::Begin);
                    continue;
                }

                const int index { source->paramIndexOf(e.id) };

                if (index < 0)
                    continue;

                const PluginParam &p { source->params()[size_t(index)] };
                controlChanged(t.id, target, p.max > p.min ? float(std::clamp((e.value - p.min) / (p.max - p.min), 0.0, 1.0)) : 0.f);
            }
        } };

        if (t.instrumentTrack())
            drain(t.instrument.instance.get(), 0);

        for (auto &slot : t.plugins)
            drain(slot.instance.get(), slot.id);
    }
}

}
