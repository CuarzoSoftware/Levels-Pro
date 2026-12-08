#include <Audio/Engine.h>
#include <algorithm>
#include <chrono>
#include <sstream>
#include <thread>
#include <cstring>
#include <pipewire/pipewire.h>
#include <pipewire/extensions/metadata.h>
#include <spa/param/audio/format-utils.h>
#include <spa/param/audio/raw-types.h>
#include <spa/utils/dict.h>

#if defined(__SSE__)
#include <xmmintrin.h>
#endif

namespace LV
{

/* -------------------------------------------- Mixer -------------------------------------------- */

namespace
{

// Gains of the left and right outputs for a pan position
inline void PanGains(float pan, bool stereo, float &l, float &r) noexcept
{
    pan = std::clamp(pan, -1.f, 1.f);

    if (stereo)
    {
        // Balance: the centre leaves both sides alone, each side then fades the opposite one
        l = pan > 0.f ? 1.f - pan : 1.f;
        r = pan < 0.f ? 1.f + pan : 1.f;
    }
    else
    {
        // -3 dB at the centre, unity hard panned (a quadratic close to equal power)
        constexpr float Scale { -0.831783138f };
        const float pr { (pan + 1.f) * 0.5f }, pl { 1.f - pr };
        l = pl * (Scale * pl + 1.f - Scale);
        r = pr * (Scale * pr + 1.f - Scale);
    }
}

inline void RaisePeak(std::atomic<float> &peak, float value) noexcept
{
    if (value > peak.load(std::memory_order_relaxed))
        peak.store(value, std::memory_order_relaxed);
}

// Multiplies buf by a gain gliding towards target (a one pole low pass at 25 Hz: no zipper noise)
inline float Glide(float *buf, int frames, float current, float target, float coeff, float &peak) noexcept
{
    float pk { 0.f };

    if (std::abs(current - target) < 1e-5f)
    {
        current = target;

        for (int i = 0; i < frames; i++)
        {
            buf[i] *= current;
            pk = std::max(pk, std::abs(buf[i]));
        }
    }
    else
    {
        for (int i = 0; i < frames; i++)
        {
            buf[i] *= current;
            current += coeff * (target - current);
            pk = std::max(pk, std::abs(buf[i]));
        }

        if (std::abs(current - target) < 1e-5f)
            current = target;
    }

    peak = pk;
    return current;
}

// Adds src × a gain gliding towards target (and the declick envelope) to dest. Returns the gain reached
inline float AddGliding(float *dest, const float *src, int frames, float current, float target, float coeff, float envFrom, float envStep) noexcept
{
    float e { envFrom };

    for (int i = 0; i < frames; i++, e += envStep)
    {
        dest[i] += src[i] * current * e;
        current += coeff * (target - current);
    }

    return std::abs(current - target) < 1e-5f ? target : current;
}

void Targets(ChannelParams &p, bool stereo, bool silenced, float target[2]) noexcept
{
    float l, r;
    PanGains(p.pan.load(std::memory_order_relaxed), stereo, l, r);
    const float g { silenced ? 0.f : p.gain.load(std::memory_order_relaxed) };
    target[0] = g * l;
    target[1] = g * r;

    if (!p.rtPrimed)
    {
        p.rtGain[0] = target[0];
        p.rtGain[1] = target[1];
        p.rtFader = g;
        p.rtPrimed = true;
    }
}

// A send's level: nothing while its channel is silenced
float SendTarget(SendParams &s, bool silenced) noexcept
{
    const float target { silenced ? 0.f : s.gain.load(std::memory_order_relaxed) };

    if (!s.rtPrimed)
    {
        s.rtGain = target;
        s.rtPrimed = true;
    }

    return target;
}

bool AnySolo(const MixSnapshot &snap) noexcept
{
    for (const auto *list : { &snap.tracks, &snap.auxes })
        for (const auto &t : *list)
            if (t.params->solo.load(std::memory_order_relaxed))
                return true;

    return false;
}

bool AnySolo(const std::vector<const ChannelParams*> &list) noexcept
{
    for (const ChannelParams *p : list)
        if (p->solo.load(std::memory_order_relaxed))
            return true;

    return false;
}

// Muted, or another channel is soloed and this one neither is nor plays a part in one that is
bool Silenced(const MixTrack &t, bool anySolo) noexcept
{
    const ChannelParams &p { *t.params };

    if (p.mute.load(std::memory_order_relaxed))
        return true;

    return anySolo && !p.solo.load(std::memory_order_relaxed) && !AnySolo(t.downstream) && !AnySolo(t.upstream);
}

}

Mixer::Mixer() : m_buses(size_t(BusCount) * 2 * MaxBlock, 0.f) {}

void Mixer::process(const MixSnapshot &snap, int64_t pos, int frames, float *const *out, int channels, float envFrom, float envTo, bool regions) noexcept
{
    frames = std::min(frames, int(MaxBlock));
    channels = std::clamp(channels, 0, MaxDeviceChannels);
    const float coeff { std::min(1.f, 156.825f / float(snap.sampleRate)) };
    const bool anySolo { AnySolo(snap) };

    for (int c = 0; c < channels; c++)
        std::memset(out[c], 0, sizeof(float) * size_t(frames));

    std::memset(m_sum[0], 0, sizeof(float) * size_t(frames));
    std::memset(m_sum[1], 0, sizeof(float) * size_t(frames));

    for (int b = 0; b < BusCount; b++)
        if (snap.buses & (1u << b))
            for (int c = 0; c < 2; c++)
                std::memset(bus(b, c), 0, sizeof(float) * size_t(frames));

    // The tracks first, then the auxes (each after those feeding it: the snapshot comes sorted)
    for (const MixTrack &track : snap.tracks)
        channel(track, anySolo, pos, frames, coeff, envFrom, envTo, regions, out, channels);

    for (const MixTrack &aux : snap.auxes)
        channel(aux, anySolo, pos, frames, coeff, 1.f, 1.f, regions, out, channels);

    // Stereo Out: its inserts, then its fader, to outputs 1-2
    for (const auto &plugin : snap.masterPlugins)
        plugin->process(m_sum[0], m_sum[1], frames);

    ChannelParams &m { *snap.master };
    float target[2];
    Targets(m, true, m.mute.load(std::memory_order_relaxed), target);

    for (int c = 0; c < 2; c++)
    {
        float peak;
        m.rtGain[c] = Glide(m_sum[c], frames, m.rtGain[c], target[c], coeff, peak);
        RaisePeak(m.peak[c], peak);

        if (c < channels)
            for (int i = 0; i < frames; i++)
                out[c][i] += m_sum[c][i];
    }
}

void Mixer::channel(const MixTrack &track, bool anySolo, int64_t pos, int frames, float coeff, float envFrom, float envTo,
                    bool regions, float *const *out, int channels) noexcept
{
    ChannelParams &p { *track.params };
    const int64_t end { pos + frames };
    const bool silenced { Silenced(track, anySolo) };
    float target[2];
    Targets(p, track.stereo, silenced, target);
    const float faderTarget { silenced ? 0.f : p.gain.load(std::memory_order_relaxed) };

    // Nothing to hear and nothing fading out (sends: a pre fader one may be heard with the fader
    // down). Instruments always play: their notes must start and stop when they should
    if (target[0] == 0.f && target[1] == 0.f && p.rtGain[0] == 0.f && p.rtGain[1] == 0.f && track.plugins.empty() &&
        track.sends.empty() && !track.instrument)
        return;

    bool any { false };

    if (track.instrument)
    {
        // A software instrument track: its instrument plays the notes of the block
        const int count { regions ? collectNotes(track, pos, frames) : 0 };
        track.instrument->render(m_events, count, m_track[0], m_track[1], frames);
        any = true;
    }

    if (track.inputBus >= 0)
    {
        // An aux: what its bus got
        for (int c = 0; c < 2; c++)
            std::memcpy(m_track[c], bus(track.inputBus, c), sizeof(float) * size_t(frames));

        any = true;
    }

    for (const MixRegion &r : track.regions)
    {
        if (!regions || r.position >= end)
            break;

        const int64_t rEnd { r.end };

        if (rEnd <= pos)
            continue;

        if (!any)
        {
            std::memset(m_track[0], 0, sizeof(float) * size_t(frames));
            std::memset(m_track[1], 0, sizeof(float) * size_t(frames));
            any = true;
        }

        const int64_t from { std::max(pos, r.position) }, to { std::min(end, rEnd) };

        if (r.length <= 0 || r.offset + r.length > r.source->frames)
            continue;

        int64_t k { (from - r.position) % r.length }; // Into the region (it starts over when looped)
        const float *sl { r.source->channel(0) }, *sr { r.source->channel(1) };

        for (int64_t t = from; t < to; t++)
        {
            float g { r.gain };

            // Short fades at both ends: a region never starts or ends with a click
            if (k < r.fadeIn)
                g *= float(k) / float(r.fadeIn);

            if (r.length - 1 - k < r.fadeOut)
                g *= float(r.length - 1 - k) / float(r.fadeOut);

            m_track[0][t - pos] += sl[r.offset + k] * g;
            // Looped: the last repetition may be cut short
            if (rEnd - 1 - t < r.fadeOut)
                g *= float(rEnd - 1 - t) / float(r.fadeOut);

            m_track[1][t - pos] += sr[r.offset + k] * g;

            if (++k == r.length)
                k = 0;
        }
    }

    // Mono: one channel, both sides of a stereo input summed (a mono input is the same on both)
    if (any && !track.stereo)
        for (int i = 0; i < frames; i++)
            m_track[0][i] = m_track[1][i] = (m_track[0][i] + m_track[1][i]) * 0.5f;

    // Its inserts, before the fader. They run with silence too: they may still have something to say
    if (!track.plugins.empty())
    {
        if (!any)
        {
            std::memset(m_track[0], 0, sizeof(float) * size_t(frames));
            std::memset(m_track[1], 0, sizeof(float) * size_t(frames));
            any = true;
        }

        for (const auto &plugin : track.plugins)
            plugin->process(m_track[0], m_track[1], frames);
    }

    if (!any)
    {
        // Still glide the gains, so they're where they should when its regions come
        p.rtGain[0] = target[0];
        p.rtGain[1] = target[1];
        p.rtFader = faderTarget;

        for (const MixSend &send : track.sends)
            send.params->rtGain = SendTarget(*send.params, silenced);

        return;
    }

    const bool envelope { envFrom != 1.f || envTo != 1.f };
    const float step { (envTo - envFrom) / float(frames) };

    // Sends before the fader, and after it but before the pan (the fader alone, gliding)
    bool postPan { false };

    for (const MixSend &send : track.sends)
    {
        if (send.mode == SendMode::PostPan)
        {
            postPan = true;
            continue;
        }

        SendParams &sp { *send.params };
        const float sendTarget { SendTarget(sp, silenced) };
        float g { sp.rtGain };

        for (int c = 0; c < 2; c++)
        {
            if (send.mode == SendMode::PreFader)
                g = AddGliding(bus(send.bus, c), m_track[c], frames, sp.rtGain, sendTarget, coeff, envFrom, step);
            else
            {
                // The fader's glide times the send's: per sample
                float f { p.rtFader }, s { sp.rtGain }, e { envFrom };
                float *dest { bus(send.bus, c) };

                for (int i = 0; i < frames; i++, e += step)
                {
                    dest[i] += m_track[c][i] * f * s * e;
                    f += coeff * (faderTarget - f);
                    s += coeff * (sendTarget - s);
                }

                g = s;
            }
        }

        sp.rtGain = std::abs(g - sendTarget) < 1e-5f ? sendTarget : g;
    }

    // The fader alone keeps gliding (post fader sends follow it)
    {
        float f { p.rtFader };

        for (int i = 0; i < frames; i++)
            f += coeff * (faderTarget - f);

        p.rtFader = std::abs(f - faderTarget) < 1e-5f ? faderTarget : f;
    }

    // Where it goes
    float *dest[2] {};

    switch (track.output.kind)
    {
    case Route::Master:
        dest[0] = m_sum[0];
        dest[1] = m_sum[1];
        break;
    case Route::Bus:
        if (track.output.index >= 0 && track.output.index < BusCount)
        {
            dest[0] = bus(track.output.index, 0);
            dest[1] = bus(track.output.index, 1);
        }
        break;
    case Route::Device:
        for (int c = 0; c < 2; c++)
            if (track.output.index + c >= 0 && track.output.index + c < channels)
                dest[c] = out[track.output.index + c];
        break;
    case Route::None:
        break;
    }

    for (int c = 0; c < 2; c++)
    {
        float peak;
        p.rtGain[c] = Glide(m_track[c], frames, p.rtGain[c], target[c], coeff, peak);
        RaisePeak(p.peak[c], peak);

        if (!dest[c])
            continue;

        // Transport declick (the tracks: what auxes and Stereo Out get is already faded)
        if (envelope)
        {
            float e { envFrom };

            for (int i = 0; i < frames; i++, e += step)
                dest[c][i] += m_track[c][i] * e;
        }
        else
        {
            for (int i = 0; i < frames; i++)
                dest[c][i] += m_track[c][i];
        }
    }

    // Sends after the fader and the pan: what the channel outputs
    if (postPan)
        for (const MixSend &send : track.sends)
        {
            if (send.mode != SendMode::PostPan)
                continue;

            SendParams &sp { *send.params };
            const float sendTarget { SendTarget(sp, silenced) };
            float g { sp.rtGain };

            for (int c = 0; c < 2; c++)
                g = AddGliding(bus(send.bus, c), m_track[c], frames, sp.rtGain, sendTarget, coeff, envFrom, step);

            sp.rtGain = g;
        }
}

int Mixer::collectNotes(const MixTrack &track, int64_t pos, int frames) noexcept
{
    const int64_t end { pos + frames };
    Instrument &instrument { *track.instrument };
    int n { 0 };

    const auto add = [&](int64_t at, uint8_t key, uint8_t velocity) {
        if (n >= MaxEvents)
            return;

        // In order: by offset, note offs first (a note played again right as it ends)
        NoteEvent e { int(at - pos), key, velocity };
        int i { n++ };

        while (i > 0 && (m_events[i - 1].offset > e.offset || (m_events[i - 1].offset == e.offset && m_events[i - 1].velocity > 0 && velocity == 0)))
        {
            m_events[i] = m_events[i - 1];
            i--;
        }

        m_events[i] = e;
        instrument.regionKeys.set(key, velocity > 0);
    };

    for (const MixMidiRegion &r : track.midi)
    {
        if (r.position >= end)
            break;

        if (r.end <= pos || r.length <= 0)
            continue;

        // Each repetition (one, if it isn't looped) overlapping the block
        for (int64_t k { std::max<int64_t>(0, (pos - r.position) / r.length) }; ; k++)
        {
            const int64_t windowStart { r.position + k * r.length };

            if (windowStart >= end || windowStart >= r.end)
                break;

            const int64_t windowEnd { std::min(windowStart + r.length, r.end) };
            const int64_t origin { windowStart - r.offset }; // Where the content's start falls

            // The first note that may still be sounding in the block
            const int64_t from { pos - origin - r.longest };
            auto it { std::lower_bound(r.notes.begin(), r.notes.end(), from, [](const MixNote &note, int64_t t){ return note.start < t; }) };

            for (; it != r.notes.end(); ++it)
            {
                const int64_t on { origin + it->start };

                if (on >= end || on >= windowEnd)
                    break;

                // Only what's inside the region plays
                if (it->start < r.offset)
                    continue;

                const int64_t off { std::min(origin + it->end, windowEnd) };

                if (off <= on)
                    continue;

                if (on >= pos)
                    add(on, it->pitch, it->velocity);

                // An end on the block's end (a region's last frame, say) goes on its last sample:
                // the next block may not reach this region anymore
                if (off >= pos && off <= end)
                    add(std::min(off, end - 1), it->pitch, 0);
            }
        }
    }

    return n;
}

void Mixer::ReleaseNotes(const MixSnapshot &snap) noexcept
{
    for (const MixTrack &t : snap.tracks)
        if (t.instrument)
            t.instrument->releaseRegionNotes();
}

void Mixer::idle(const MixSnapshot &snap, int) noexcept
{
    const bool anySolo { AnySolo(snap) };

    for (const auto *list : { &snap.tracks, &snap.auxes })
        for (const MixTrack &track : *list)
        {
            ChannelParams &p { *track.params };
            float target[2];
            const bool silenced { Silenced(track, anySolo) };
            Targets(p, track.stereo, silenced, target);
            p.rtGain[0] = target[0];
            p.rtGain[1] = target[1];
            p.rtFader = silenced ? 0.f : p.gain.load(std::memory_order_relaxed);

            for (const MixSend &send : track.sends)
                send.params->rtGain = SendTarget(*send.params, silenced);
        }

    ChannelParams &m { *snap.master };
    float target[2];
    Targets(m, true, m.mute.load(std::memory_order_relaxed), target);
    m.rtGain[0] = target[0];
    m.rtGain[1] = target[1];
}

/* -------------------------------------------- Engine ------------------------------------------- */

Engine::Engine() noexcept
{
    pw_init(nullptr, nullptr);
}

Engine::~Engine() noexcept
{
    stop();
    delete m_pending.exchange(nullptr);
    delete m_current;
    collectGarbage();
}

bool Engine::waitForSwap(int timeoutMs) noexcept
{
    if (!running())
        return true;

    for (int waited = 0; waited < timeoutMs; waited++)
    {
        if (!m_pending.load(std::memory_order_acquire))
            return true;

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    return false;
}

void Engine::OnProcess(void *data)
{
    auto &self { *static_cast<Engine*>(data) };
    pw_buffer *b { pw_stream_dequeue_buffer(self.m_stream) };

    if (!b)
        return;

    spa_buffer *buf { b->buffer };
    auto *dst { static_cast<float*>(buf->datas[0].data) };

    if (dst)
    {
        const uint32_t Stride { uint32_t(sizeof(float)) * uint32_t(self.m_channels) };
        uint32_t frames { buf->datas[0].maxsize / Stride };

        if (b->requested)
            frames = std::min<uint32_t>(frames, uint32_t(b->requested));

        self.process(dst, int(frames));
        buf->datas[0].chunk->offset = 0;
        buf->datas[0].chunk->stride = Stride;
        buf->datas[0].chunk->size = frames * Stride;
    }

    pw_stream_queue_buffer(self.m_stream, b);
}

void Engine::interleave(float *out, int frames) noexcept
{
    const int n { m_channels };

    for (int c = 0; c < n; c++)
    {
        const float *src { m_bufs[c] };

        for (int i = 0; i < frames; i++)
            out[size_t(i) * size_t(n) + size_t(c)] = src[i];
    }
}

void Engine::process(float *out, int frames) noexcept
{
#if defined(__SSE__)
    // Denormals (the tails of the gain glides) are flushed to zero: they are very slow to compute
    _mm_setcsr(_mm_getcsr() | 0x8040);
#endif

    // The newest snapshot, if there's one. The old one goes back to the main thread to be freed
    if (MixSnapshot *next { m_pending.exchange(nullptr, std::memory_order_acq_rel) })
    {
        if (m_current)
        {
            bool queued { false };

            for (auto &slot : m_garbage)
            {
                MixSnapshot *expected { nullptr };

                if (slot.compare_exchange_strong(expected, m_current, std::memory_order_acq_rel))
                {
                    queued = true;
                    break;
                }
            }

            // Never happens unless the main thread is stuck: leaking beats freeing here
            (void)queued;
        }

        m_current = next;

        // The notes may have changed: those the regions were holding stop
        Mixer::ReleaseNotes(*m_current);
    }

    const bool playing { m_playing.load(std::memory_order_relaxed) };
    int64_t pos { m_position.load(std::memory_order_relaxed) };

    if (const int64_t seek { m_seek.exchange(-1, std::memory_order_acq_rel) }; seek >= 0)
    {
        pos = seek;
        m_fadeIn = true;

        if (m_current)
            Mixer::ReleaseNotes(*m_current);
    }

    if (!m_current || (!playing && !m_wasPlaying))
    {
        if (m_current && m_current->hasPlugins)
        {
            // Stopped, with plug-ins: they keep running on silence (tails ring out, parameter changes arrive)
            for (int done = 0; done < frames; )
            {
                const int n { std::min(frames - done, int(Mixer::MaxBlock)) };
                m_mixer.process(*m_current, pos, n, m_bufs, m_channels, 1.f, 1.f, false);
                interleave(out + size_t(done) * size_t(m_channels), n);

                done += n;
            }
        }
        else
        {
            std::memset(out, 0, sizeof(float) * size_t(m_channels) * size_t(frames));

            if (m_current)
                m_mixer.idle(*m_current, frames);
        }

        m_wasPlaying = false;
        return;
    }

    if (playing && !m_wasPlaying)
        m_fadeIn = true;

    int done { 0 };

    while (done < frames)
    {
        int n { std::min(frames - done, int(Mixer::MaxBlock)) };

        // The cycle's end falls inside this block: play up to it, then go on from its start
        const bool cycle { m_cycle.load(std::memory_order_relaxed) };
        const int64_t cStart { m_cycleStart.load(std::memory_order_relaxed) }, cEnd { m_cycleEnd.load(std::memory_order_relaxed) };

        if (cycle && playing && cEnd > cStart)
        {
            if (pos >= cEnd)
            {
                pos = cStart;
                Mixer::ReleaseNotes(*m_current); // Before the cycle's start plays again
            }

            if (pos + n > cEnd)
                n = int(cEnd - pos);
        }

        // Starting fades in, stopping plays one last block fading out
        float from { 1.f }, to { 1.f };

        if (!playing)
            to = 0.f;
        else if (m_fadeIn)
            from = 0.f;

        m_fadeIn = false;
        m_mixer.process(*m_current, pos, n, m_bufs, m_channels, from, to);
        interleave(out + size_t(done) * size_t(m_channels), n);

        pos += n;
        done += n;

        if (!playing)
        {
            Mixer::ReleaseNotes(*m_current); // Stopped: the notes being played stop (their release rings)

            // The rest of the buffer after the fade out
            std::memset(out + size_t(done) * size_t(m_channels), 0, sizeof(float) * size_t(m_channels) * size_t(frames - done));
            pos -= n; // The playhead stays where it was stopped
            break;
        }
    }

    m_wasPlaying = playing;

    // Unless the main thread moved it meanwhile (its locate() wins)
    if (m_seek.load(std::memory_order_relaxed) < 0)
        m_position.store(pos, std::memory_order_relaxed);
}

/* ------------------------------------------- Devices ------------------------------------------- */

namespace
{

// The default output and input devices: their names and channels (asked to PipeWire once, at start)
struct DeviceQuery
{
    struct Node
    {
        DeviceQuery *query;
        std::string name, mediaClass, position;
        int channels { 0 };
        pw_proxy *proxy {};
        spa_hook listener {};
    };

    pw_main_loop *loop {};
    pw_core *core {};
    pw_registry *registry {};
    pw_proxy *metadata {};
    spa_hook coreListener {}, registryListener {}, metadataListener {};
    std::vector<std::unique_ptr<Node>> nodes;
    std::string defaultSink, defaultSource;
    int seq { 0 }, rounds { 0 };

    const Node *find(const std::string &name, const char *mediaClass) const
    {
        const Node *first {};

        for (const auto &n : nodes)
            if (n->mediaClass == mediaClass)
            {
                if (n->name == name)
                    return n.get();

                if (!first)
                    first = n.get();
            }

        return first;
    }
};

// {"name":"alsa_output…"} → alsa_output…
std::string MetadataName(const char *value)
{
    const std::string v { value ? value : "" };
    const size_t key { v.find("\"name\"") };

    if (key == std::string::npos)
        return {};

    const size_t open { v.find('"', v.find(':', key) + 1) };

    if (open == std::string::npos)
        return {};

    const size_t close { v.find('"', open + 1) };
    return close == std::string::npos ? std::string() : v.substr(open + 1, close - open - 1);
}

const pw_node_events NodeEvents {
    .version = PW_VERSION_NODE_EVENTS,
    .info = [](void *data, const pw_node_info *info) {
        auto &node { *static_cast<DeviceQuery::Node*>(data) };

        if (!info->props)
            return;

        if (const char *ch { spa_dict_lookup(info->props, "audio.channels") })
            node.channels = atoi(ch);

        if (const char *pos { spa_dict_lookup(info->props, "audio.position") })
            node.position = pos;
    },
    .param = nullptr
};

const pw_metadata_events MetadataEvents {
    .version = PW_VERSION_METADATA_EVENTS,
    .property = [](void *data, uint32_t, const char *key, const char *, const char *value) -> int {
        auto &q { *static_cast<DeviceQuery*>(data) };

        if (key && strcmp(key, "default.audio.sink") == 0)
            q.defaultSink = MetadataName(value);
        else if (key && strcmp(key, "default.audio.source") == 0)
            q.defaultSource = MetadataName(value);

        return 0;
    }
};

const pw_registry_events RegistryEvents {
    .version = PW_VERSION_REGISTRY_EVENTS,
    .global = [](void *data, uint32_t id, uint32_t, const char *type, uint32_t, const spa_dict *props) {
        auto &q { *static_cast<DeviceQuery*>(data) };

        if (!props)
            return;

        if (strcmp(type, PW_TYPE_INTERFACE_Node) == 0)
        {
            const char *mediaClass { spa_dict_lookup(props, PW_KEY_MEDIA_CLASS) };

            if (!mediaClass || (strcmp(mediaClass, "Audio/Sink") != 0 && strcmp(mediaClass, "Audio/Source") != 0))
                return;

            auto node { std::make_unique<DeviceQuery::Node>() };
            node->query = &q;
            node->mediaClass = mediaClass;

            if (const char *name { spa_dict_lookup(props, PW_KEY_NODE_NAME) })
                node->name = name;

            node->proxy = static_cast<pw_proxy*>(pw_registry_bind(q.registry, id, type, PW_VERSION_NODE, 0));

            if (node->proxy)
            {
                pw_node_add_listener(reinterpret_cast<pw_node*>(node->proxy), &node->listener, &NodeEvents, node.get());
                q.nodes.emplace_back(std::move(node));
            }
        }
        else if (strcmp(type, PW_TYPE_INTERFACE_Metadata) == 0 && !q.metadata)
        {
            const char *name { spa_dict_lookup(props, "metadata.name") };

            if (!name || strcmp(name, "default") != 0)
                return;

            q.metadata = static_cast<pw_proxy*>(pw_registry_bind(q.registry, id, type, PW_VERSION_METADATA, 0));

            if (q.metadata)
                pw_metadata_add_listener(reinterpret_cast<pw_metadata*>(q.metadata), &q.metadataListener, &MetadataEvents, &q);
        }
    },
    .global_remove = nullptr
};

const pw_core_events CoreEvents {
    .version = PW_VERSION_CORE_EVENTS,
    .info = nullptr,
    .done = [](void *data, uint32_t id, int seq) {
        auto &q { *static_cast<DeviceQuery*>(data) };

        if (id != PW_ID_CORE || seq != q.seq)
            return;

        // First round: the globals (nodes bound). Second: their info and the metadata
        if (++q.rounds < 2)
            q.seq = pw_core_sync(q.core, PW_ID_CORE, 0);
        else
            pw_main_loop_quit(q.loop);
    },
    .ping = nullptr, .error = nullptr, .remove_id = nullptr, .bound_id = nullptr,
    .add_mem = nullptr, .remove_mem = nullptr, .bound_props = nullptr
};

struct DeviceInfo
{
    std::string sink;
    std::vector<uint32_t> positions; ///< Of the sink's channels
    int inputs { 2 };
};

DeviceInfo QueryDevices()
{
    DeviceInfo info;
    DeviceQuery q;
    q.loop = pw_main_loop_new(nullptr);

    if (!q.loop)
        return info;

    pw_context *context { pw_context_new(pw_main_loop_get_loop(q.loop), nullptr, 0) };
    q.core = context ? pw_context_connect(context, nullptr, 0) : nullptr;

    if (q.core)
    {
        pw_core_add_listener(q.core, &q.coreListener, &CoreEvents, &q);
        q.registry = pw_core_get_registry(q.core, PW_VERSION_REGISTRY, 0);
        pw_registry_add_listener(q.registry, &q.registryListener, &RegistryEvents, &q);
        q.seq = pw_core_sync(q.core, PW_ID_CORE, 0);

        // Never more than a second, whatever happens
        spa_source *timeout { pw_loop_add_timer(pw_main_loop_get_loop(q.loop), [](void *data, uint64_t) {
            pw_main_loop_quit(static_cast<pw_main_loop*>(data));
        }, q.loop) };
        timespec value { 1, 0 };
        pw_loop_update_timer(pw_main_loop_get_loop(q.loop), timeout, &value, nullptr, false);
        pw_main_loop_run(q.loop);

        if (const DeviceQuery::Node *sink { q.find(q.defaultSink, "Audio/Sink") })
        {
            info.sink = sink->name;
            std::string list { sink->position };

            for (char &c : list)
                if (c == ',' || c == '[' || c == ']')
                    c = ' ';

            std::istringstream names { list };

            for (std::string name; names >> name && info.positions.size() < size_t(MaxDeviceChannels); )
                info.positions.push_back(spa_type_audio_channel_from_short_name(name.c_str()));

            if (int(info.positions.size()) != sink->channels && sink->channels > 0)
                info.positions.clear();

            // Channels but no positions: numbered ones
            for (int i = 0; info.positions.empty() && i < std::min(sink->channels, MaxDeviceChannels); i++)
                info.positions.push_back(SPA_AUDIO_CHANNEL_AUX0 + uint32_t(i));
        }

        if (const DeviceQuery::Node *source { q.find(q.defaultSource, "Audio/Source") }; source && source->channels > 0)
            info.inputs = std::min(source->channels, MaxDeviceChannels);

        for (auto &n : q.nodes)
        {
            spa_hook_remove(&n->listener);
            pw_proxy_destroy(n->proxy);
        }

        if (q.metadata)
        {
            spa_hook_remove(&q.metadataListener);
            pw_proxy_destroy(q.metadata);
        }

        spa_hook_remove(&q.registryListener);
        pw_proxy_destroy(reinterpret_cast<pw_proxy*>(q.registry));
        spa_hook_remove(&q.coreListener);
        pw_core_disconnect(q.core);
    }

    if (context)
        pw_context_destroy(context);

    pw_main_loop_destroy(q.loop);

    // A mono device (or none found): stereo, PipeWire mixes it down
    if (info.positions.size() < 2)
        info.positions = { SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR };

    return info;
}

}

bool Engine::start(int sampleRate) noexcept
{
    stop();
    m_rate = sampleRate;

    // As many channels as the default output device: outputs past 1-2 are its other outputs
    const DeviceInfo device { QueryDevices() };
    m_channels = int(device.positions.size());
    m_inputs = device.inputs;
    m_buf.assign(size_t(m_channels) * Mixer::MaxBlock, 0.f);

    for (int c = 0; c < m_channels; c++)
        m_bufs[c] = m_buf.data() + size_t(c) * Mixer::MaxBlock;

    m_loop = pw_thread_loop_new("levels-audio", nullptr);

    if (!m_loop)
        return false;

    static pw_stream_events events {};
    events.version = PW_VERSION_STREAM_EVENTS;
    events.process = &Engine::OnProcess;

    const std::string latency { "1024/" + std::to_string(sampleRate) };
    auto *props { pw_properties_new(
        PW_KEY_MEDIA_TYPE, "Audio",
        PW_KEY_MEDIA_CATEGORY, "Playback",
        PW_KEY_MEDIA_ROLE, "Production",
        PW_KEY_APP_NAME, "Levels Pro",
        PW_KEY_APP_ID, "org.cuarzo.LevelsPro",
        PW_KEY_NODE_NAME, "Levels Pro",
        PW_KEY_NODE_LATENCY, latency.c_str(),
        nullptr) };

    if (!device.sink.empty())
        pw_properties_set(props, PW_KEY_TARGET_OBJECT, device.sink.c_str());

    pw_thread_loop_lock(m_loop);
    m_stream = pw_stream_new_simple(pw_thread_loop_get_loop(m_loop), "Levels Pro", props, &events, this);
    bool ok { m_stream != nullptr };

    if (ok)
    {
        uint8_t buffer[1024];
        spa_pod_builder builder;
        spa_pod_builder_init(&builder, buffer, sizeof(buffer));
        spa_audio_info_raw info {};
        info.format = SPA_AUDIO_FORMAT_F32;
        info.rate = uint32_t(sampleRate);
        info.channels = uint32_t(m_channels);

        for (int c = 0; c < m_channels; c++)
            info.position[c] = device.positions[size_t(c)];
        const spa_pod *params[1] { spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info) };

        ok = pw_stream_connect(m_stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
            pw_stream_flags(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS),
            params, 1) >= 0;
    }

    pw_thread_loop_unlock(m_loop);

    if (ok)
        ok = pw_thread_loop_start(m_loop) >= 0;

    if (!ok)
        stop();

    return ok;
}

void Engine::stop() noexcept
{
    if (m_loop)
        pw_thread_loop_stop(m_loop);

    if (m_stream)
        pw_stream_destroy(m_stream);

    if (m_loop)
        pw_thread_loop_destroy(m_loop);

    m_stream = nullptr;
    m_loop = nullptr;
    m_wasPlaying = false;
}

void Engine::publish(std::unique_ptr<MixSnapshot> snapshot) noexcept
{
    // One the audio thread never got to take is freed here
    delete m_pending.exchange(snapshot.release(), std::memory_order_acq_rel);
}

void Engine::collectGarbage() noexcept
{
    for (auto &slot : m_garbage)
        delete slot.exchange(nullptr, std::memory_order_acq_rel);
}

void Engine::setCycle(bool enabled, int64_t start, int64_t end) noexcept
{
    m_cycleStart.store(start);
    m_cycleEnd.store(end);
    m_cycle.store(enabled && end > start);
}

}
