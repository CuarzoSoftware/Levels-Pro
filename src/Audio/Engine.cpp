#include <Audio/Engine.h>
#include <algorithm>
#include <span>
#include <chrono>
#include <sstream>
#include <thread>
#include <cstring>
#include <ctime>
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

void Targets(ChannelParams &p, bool stereo, bool silenced, float target[2], float vca = 1.f) noexcept
{
    float l, r;
    PanGains(p.rtPanNow(), stereo, l, r);
    const float g { silenced ? 0.f : p.rtGainNow() * vca };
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
    const float target { silenced || s.bypass.load(std::memory_order_relaxed) ? 0.f :
                         s.rtAutoGain >= 0.f ? s.rtAutoGain : s.gain.load(std::memory_order_relaxed) };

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
            if (t.params->solo.load(std::memory_order_relaxed) || (t.vca && t.vca->solo.load(std::memory_order_relaxed)))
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

    if (p.rtMuteNow() || (t.vca && t.vca->mute.load(std::memory_order_relaxed)))
        return true;

    const bool soloed { p.solo.load(std::memory_order_relaxed) || (t.vca && t.vca->solo.load(std::memory_order_relaxed)) };
    return anySolo && !soloed && !AnySolo(t.downstream) && !AnySolo(t.upstream);
}

}

/* ------------------------------------------ DelayLine ------------------------------------------ */

DelayLine::DelayLine(int maxDelay) : m_maxDelay(std::max(0, maxDelay))
{
    size_t size { 1 };

    while (size < size_t(m_maxDelay) + size_t(Mixer::MaxBlock))
        size <<= 1;

    m_mask = size - 1;

    for (auto &ch : m_data)
        ch.assign(size, 0.f);
}

void DelayLine::push(const float *left, const float *right, int frames) noexcept
{
    const float *in[2] { left, right };

    for (int c = 0; c < 2; c++)
    {
        float *data { m_data[c].data() };

        for (int i = 0; i < frames; i++)
            data[(m_write + size_t(i)) & m_mask] = in[c][i];
    }

    m_write = (m_write + size_t(frames)) & m_mask;
}

void DelayLine::read(int delay, int frames, float *left, float *right) const noexcept
{
    delay = std::clamp(delay, 0, m_maxDelay);
    const size_t start { (m_write - size_t(frames) - size_t(delay)) & m_mask };
    float *out[2] { left, right };

    for (int c = 0; c < 2; c++)
    {
        const float *data { m_data[c].data() };

        for (int i = 0; i < frames; i++)
            out[c][i] = data[(start + size_t(i)) & m_mask];
    }
}

/* -------------------------------------------- Mixer -------------------------------------------- */

Mixer::Mixer() : m_buses(size_t(BusCount) * 2 * MaxBlock, 0.f) {}

int Mixer::stretches(int64_t pos, int64_t lead, int frames, Stretch *out) const noexcept
{
    int64_t from { pos + lead };

    // Pre-roll: nothing before the floor
    if (from < m_floor)
    {
        const int64_t skip { std::min<int64_t>(m_floor - from, frames) };

        if (skip >= frames)
            return 0;

        const int count { stretches(pos + skip, lead, frames - int(skip), out) };

        for (int i = 0; i < count; i++)
            out[i].at += int(skip);

        return count;
    }

    // Straight on: no cycle, or the transport itself goes round it (it splits blocks at its end)
    if (!m_cycleOn || lead <= 0 || pos >= m_cycleEnd || from + frames <= m_cycleEnd)
    {
        out[0] = { from, 0, frames, false };
        return 1;
    }

    // Past its end, what the transport will play once it went back to its start
    const int64_t length { m_cycleEnd - m_cycleStart };
    int count { 0 }, at { 0 };
    int64_t t { from };

    while (at < frames && count < MaxStretches)
    {
        int64_t mapped, room;

        if (t < m_cycleEnd)
        {
            mapped = t;
            room = m_cycleEnd - t;
        }
        else
        {
            const int64_t into { (t - m_cycleEnd) % length };
            mapped = m_cycleStart + into;
            room = length - into;
        }

        const int n { int(std::min<int64_t>(room, frames - at)) };
        out[count++] = { mapped, at, n, t >= m_cycleEnd && mapped == m_cycleStart };
        at += n;
        t += n;
    }

    return count;
}

void Mixer::renderRegions(const MixTrack &track, const Stretch &s) noexcept
{
    const int64_t pos { s.from }, end { s.from + s.frames };
    float *dl { m_track[0] + s.at }, *dr { m_track[1] + s.at };

    for (const MixRegion &r : track.regions)
    {
        if (r.position >= end)
            break;

        const int64_t rEnd { r.end };

        if (rEnd <= pos)
            continue;

        const int64_t from { std::max(pos, r.position) }, to { std::min(end, rEnd) };

        if (r.length <= 0 || r.offset + r.length > r.source->frames)
            continue;

        int64_t k { (from - r.position) % r.length }; // Into the region (it starts over when looped)
        const float *sl { r.source->channel(0) }, *sr { r.source->channel(1) };

        for (int64_t t = from; t < to; t++)
        {
            float g { r.gain };

            // Its fades (at least short ones: a region never starts or ends with a click)
            if (k < r.fadeIn)
                g *= FadeGain(float(k) / float(r.fadeIn), r.inShape, r.inCurve);

            if (r.length - 1 - k < r.fadeOut)
                g *= FadeGain(float(r.length - 1 - k) / float(r.fadeOut), r.outShape, r.outCurve);
            // Looped: the last repetition may be cut short
            else if (rEnd - 1 - t < r.fadeOut)
                g *= float(rEnd - 1 - t) / float(r.fadeOut);

            const int64_t i { r.offset + (r.reverse ? r.length - 1 - k : k) };
            dl[t - pos] += sl[i] * g;
            dr[t - pos] += sr[i] * g;

            if (++k == r.length)
                k = 0;
        }
    }
}

void Mixer::process(const MixSnapshot &snap, int64_t pos, int frames, float *const *out, int channels, float envFrom, float envTo, bool regions) noexcept
{
    frames = std::min(frames, int(MaxBlock));
    channels = std::clamp(channels, 0, MaxDeviceChannels);

    if (!snap.automated || frames <= AutoBlock)
    {
        render(snap, pos, frames, out, channels, envFrom, envTo, regions);
        return;
    }

    // Automation is read once per piece: in pieces of AutoBlock frames at most (the outputs, the
    // inputs and the envelope split with them)
    const float *const *in { m_in };
    float *pieceOut[MaxDeviceChannels];
    const float *pieceIn[MaxDeviceChannels];

    for (int done = 0; done < frames; )
    {
        const int n { std::min(frames - done, AutoBlock) };

        for (int c = 0; c < channels; c++)
            pieceOut[c] = out[c] + done;

        if (in)
        {
            for (int c = 0; c < m_inChannels; c++)
                pieceIn[c] = in[c] + done;

            m_in = pieceIn;
        }

        const float from { envFrom + (envTo - envFrom) * float(done) / float(frames) };
        const float to { envFrom + (envTo - envFrom) * float(done + n) / float(frames) };
        render(snap, pos + done, n, pieceOut, channels, from, to, regions);
        done += n;
    }

    m_in = in;
}

void Mixer::render(const MixSnapshot &snap, int64_t pos, int frames, float *const *out, int channels, float envFrom, float envTo, bool regions) noexcept
{
    const float coeff { std::min(1.f, 156.825f / float(snap.sampleRate)) };
    const bool anySolo { AnySolo(snap) };

    for (int c = 0; c < channels; c++)
        std::memset(out[c], 0, sizeof(float) * size_t(frames));

    std::memset(m_sum[0], 0, sizeof(float) * size_t(frames));
    std::memset(m_sum[1], 0, sizeof(float) * size_t(frames));

    for (int b = 0; b < BusCount; b++)
        if (snap.buses[size_t(b)])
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
    Targets(m, true, m.rtMuteNow(), target);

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
    automate(track, pos);
    const bool silenced { Silenced(track, anySolo) };
    const float vca { track.vca ? track.vca->gain.load(std::memory_order_relaxed) : 1.f };
    float target[2];
    Targets(p, track.stereo, silenced, target, vca);
    const float faderTarget { silenced ? 0.f : p.rtGainNow() * vca };

    // Nothing to hear and nothing fading out (sends: a pre fader one may be heard with the fader
    // down). Instruments always play: their notes must start and stop when they should
    if (target[0] == 0.f && target[1] == 0.f && p.rtGain[0] == 0.f && p.rtGain[1] == 0.f && track.plugins.empty() &&
        track.sends.empty() && !track.instrument && !track.monitor)
        return;

    bool any { false };

    // What it plays: early by its compensation, going round the cycle ahead of the transport
    Stretch stretch[MaxStretches];
    const int stretchCount { regions ? stretches(pos, track.lead, frames, stretch) : 0 };

    if (track.instrument)
    {
        // A software instrument track: its instrument plays the notes of the block
        int count { 0 };

        for (int i = 0; i < stretchCount; i++)
        {
            // Back at the cycle's start: the notes still held stop there
            if (stretch[i].wrapped)
                for (int key = 0; key < 128 && count < MaxEvents; key++)
                    if (track.instrument->regionKeys.test(size_t(key)))
                    {
                        m_events[count++] = { stretch[i].at, uint8_t(key), 0 };
                        track.instrument->regionKeys.reset(size_t(key));
                    }

            count = collectNotes(track, stretch[i].from, stretch[i].frames, stretch[i].at, count);
        }

        track.instrument->render(m_events, count, m_track[0], m_track[1], frames);
        any = true;

        // A multi-output instrument: its other outputs go to their auxes' buses, before this
        // channel's inserts and fader (they have their own)
        for (size_t i = 0; i < track.portBuses.size(); i++)
        {
            const int b { track.portBuses[i] };

            if (b < 0 || b >= BusCount)
                continue;

            for (int c = 0; c < 2; c++)
                if (const float *src { track.instrument->output(i + 1, c) })
                {
                    float *dst { bus(b, c) };

                    for (int f = 0; f < frames; f++)
                        dst[f] += src[f];
                }
        }
    }

    if (track.inputBus >= 0)
    {
        // An aux: what its bus got
        for (int c = 0; c < 2; c++)
            std::memcpy(m_track[c], bus(track.inputBus, c), sizeof(float) * size_t(frames));

        any = true;
    }

    if (regions && !track.regions.empty())
    {
        if (!any)
        {
            std::memset(m_track[0], 0, sizeof(float) * size_t(frames));
            std::memset(m_track[1], 0, sizeof(float) * size_t(frames));
            any = true;
        }

        for (int i = 0; i < stretchCount; i++)
            renderRegions(track, stretch[i]);
    }

    // Its input, live (input monitoring): a mono track takes one input, a stereo one a pair
    if (track.monitor && track.input >= 0 && m_in)
    {
        if (!any)
        {
            std::memset(m_track[0], 0, sizeof(float) * size_t(frames));
            std::memset(m_track[1], 0, sizeof(float) * size_t(frames));
            any = true;
        }

        for (int c = 0; c < 2; c++)
        {
            const int ch { track.input + (track.stereo ? c : 0) };

            if (ch < m_inChannels)
                for (int i = 0; i < frames; i++)
                    m_track[c][i] += m_in[ch][i];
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

    if (!any && track.delay)
    {
        // Its delay line goes on (silence), or it would play what it had when sound comes back
        std::memset(m_track[0], 0, sizeof(float) * size_t(frames));
        std::memset(m_track[1], 0, sizeof(float) * size_t(frames));
        any = true;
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

    // Compensation: its output and its sends may each come later. m_track: the output's, pre: as
    // it is now
    const float *pre[2] { m_track[0], m_track[1] };

    if (track.delay)
    {
        track.delay->push(m_track[0], m_track[1], frames);

        if (track.outputDelay > 0)
        {
            std::memcpy(m_pre[0], m_track[0], sizeof(float) * size_t(frames));
            std::memcpy(m_pre[1], m_track[1], sizeof(float) * size_t(frames));
            pre[0] = m_pre[0];
            pre[1] = m_pre[1];
            track.delay->read(track.outputDelay, frames, m_track[0], m_track[1]);
        }
    }

    // What a send takes (before the fader): delayed as it needs to be
    const auto sendSource { [&](const MixSend &send, const float **src) {
        if (send.delay == track.outputDelay)
        {
            src[0] = m_track[0];
            src[1] = m_track[1];
        }
        else if (send.delay == 0 || !track.delay)
        {
            src[0] = pre[0];
            src[1] = pre[1];
        }
        else
        {
            track.delay->read(send.delay, frames, m_tmp[0], m_tmp[1]);
            src[0] = m_tmp[0];
            src[1] = m_tmp[1];
        }
    } };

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
        const float *src[2];
        sendSource(send, src);

        for (int c = 0; c < 2; c++)
        {
            if (send.mode == SendMode::PreFader)
                g = AddGliding(bus(send.bus, c), src[c], frames, sp.rtGain, sendTarget, coeff, envFrom, step);
            else
            {
                // The fader's glide times the send's: per sample
                float f { p.rtFader }, s { sp.rtGain }, e { envFrom };
                float *dest { bus(send.bus, c) };

                for (int i = 0; i < frames; i++, e += step)
                {
                    dest[i] += src[c][i] * f * s * e;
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

            // Delayed otherwise than the output: from before the fader, at the gains it ended the block with
            if (send.delay != track.outputDelay && track.delay)
            {
                const float *src[2];
                sendSource(send, src);

                for (int c = 0; c < 2; c++)
                {
                    float *tmp { m_tmp[c] };

                    for (int i = 0; i < frames; i++)
                        tmp[i] = src[c][i] * p.rtGain[c];
                }

                for (int c = 0; c < 2; c++)
                    g = AddGliding(bus(send.bus, c), m_tmp[c], frames, sp.rtGain, sendTarget, coeff, envFrom, step);

                sp.rtGain = g;
                continue;
            }

            for (int c = 0; c < 2; c++)
                g = AddGliding(bus(send.bus, c), m_track[c], frames, sp.rtGain, sendTarget, coeff, envFrom, step);

            sp.rtGain = g;
        }
}

int Mixer::collectNotes(const MixTrack &track, int64_t pos, int frames, int at0, int n) noexcept
{
    const int64_t end { pos + frames };
    Instrument &instrument { *track.instrument };

    const auto add = [&](int64_t at, uint8_t key, uint8_t velocity) {
        if (n >= MaxEvents)
            return;

        // In order: by offset, note offs first (a note played again right as it ends)
        NoteEvent e { int(at - pos) + at0, key, velocity };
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

void Mixer::automate(const MixTrack &track, int64_t pos) noexcept
{
    ChannelParams &p { *track.params };
    p.rtAutoGain = -1.f;
    p.rtAutoPan = NAN;
    p.rtAutoMute = -1;

    if (track.automation.empty())
        return;

    for (const MixSend &send : track.sends)
        send.params->rtAutoGain = -1.f;

    for (const MixAuto &a : track.automation)
    {
        // Held by the user (writing it): the control is as they set it
        if (a.live->touched.load(std::memory_order_relaxed))
            continue;

        // What the channel plays then (its compensation), going round the cycle like it does
        int64_t at { pos + a.offset };

        if (m_cycleOn && pos < m_cycleEnd && at >= m_cycleEnd)
            at = m_cycleStart + (at - m_cycleEnd) % (m_cycleEnd - m_cycleStart);

        const float v { AutoValueAt(a.points, at, a.stepped, &a.hint) };

        if (v < 0.f)
            continue;

        a.live->value.store(v, std::memory_order_relaxed);

        switch (a.kind)
        {
        case AutoTarget::Kind::Volume:
            p.rtAutoGain = DbToGain(FaderToDb(v));
            break;
        case AutoTarget::Kind::Pan:
            p.rtAutoPan = std::clamp(v * 2.f - 1.f, -1.f, 1.f);
            break;
        case AutoTarget::Kind::Mute:
            p.rtAutoMute = v >= 0.5f ? 1 : 0;
            break;
        case AutoTarget::Kind::Send:
            if (a.index >= 0 && size_t(a.index) < track.sends.size())
                track.sends[size_t(a.index)].params->rtAutoGain = DbToGain(FaderToDb(v));
            break;
        case AutoTarget::Kind::Plugin:
        {
            ParamSource *source { a.index < 0 ? static_cast<ParamSource*>(track.instrument.get()) :
                                  size_t(a.index) < track.plugins.size() ? track.plugins[size_t(a.index)].get() : nullptr };

            if (!source)
                break;

            double value { a.min + double(v) * (a.max - a.min) };

            if (a.stepped)
                value = std::round(value);

            // Sent when it changes (a plug-in gets it as an event at the start of its next block)
            if (float(value) != a.live->rtSent)
            {
                a.live->rtSent = float(value);
                source->automateParam(a.param, a.paramId, a.cookie, value);
            }
            break;
        }
        }
    }
}

void Mixer::ReleaseNotes(const MixSnapshot &snap, bool leading) noexcept
{
    for (const MixTrack &t : snap.tracks)
        if (t.instrument && (leading || t.lead <= 0))
            t.instrument->releaseRegionNotes();
}

void Mixer::idle(const MixSnapshot &snap, int64_t pos, int) noexcept
{
    const bool anySolo { AnySolo(snap) };

    // The automation as it is at the playhead first: a mute there silences in the solo chains too
    for (const auto *list : { &snap.tracks, &snap.auxes })
        for (const MixTrack &track : *list)
            automate(track, pos);

    for (const auto *list : { &snap.tracks, &snap.auxes })
        for (const MixTrack &track : *list)
        {
            ChannelParams &p { *track.params };
            float target[2];
            const bool silenced { Silenced(track, anySolo) };
            const float vca { track.vca ? track.vca->gain.load(std::memory_order_relaxed) : 1.f };
            Targets(p, track.stereo, silenced, target, vca);
            p.rtGain[0] = target[0];
            p.rtGain[1] = target[1];
            p.rtFader = silenced ? 0.f : p.rtGainNow() * vca;

            for (const MixSend &send : track.sends)
                send.params->rtGain = SendTarget(*send.params, silenced);
        }

    ChannelParams &m { *snap.master };
    float target[2];
    Targets(m, true, m.rtMuteNow(), target);
    m.rtGain[0] = target[0];
    m.rtGain[1] = target[1];
}

/* ----------------------------------------- RecordBuffer ---------------------------------------- */

RecordBuffer::RecordBuffer(int ch, int in, int capacity) :
    channels(std::clamp(ch, 1, 2)), input(in), m_capacity(size_t(std::max(1024, capacity)))
{
    m_data.assign(m_capacity * size_t(channels), 0.f);
}

void RecordBuffer::write(const float *const *in, int inChannels, int frames, int64_t pos, int backlog) noexcept
{
    const uint64_t w { m_write.load(std::memory_order_relaxed) }, r { m_read.load(std::memory_order_acquire) };
    const uint64_t space { m_capacity - (w - r) };
    const uint64_t n { std::min<uint64_t>(uint64_t(std::max(frames, 0)), space) };

    if (n < uint64_t(std::max(frames, 0)))
        m_dropped.fetch_add(uint64_t(frames) - n, std::memory_order_relaxed);

    if (m_start.load(std::memory_order_relaxed) < 0)
    {
        m_backlog.store(backlog, std::memory_order_relaxed);
        m_start.store(pos, std::memory_order_release);
    }

    for (int c = 0; c < channels; c++)
    {
        const int ch { input + c };
        const float *src { ch >= 0 && ch < inChannels ? in[ch] : nullptr };

        for (uint64_t i = 0; i < n; i++)
            m_data[((w + i) % m_capacity) * size_t(channels) + size_t(c)] = src ? src[i] : 0.f;
    }

    m_write.store(w + n, std::memory_order_release);
}

void RecordBuffer::read(RecordedAudio &out)
{
    const uint64_t r { m_read.load(std::memory_order_relaxed) }, w { m_write.load(std::memory_order_acquire) };

    for (uint64_t i = r; i < w; )
    {
        float *dst[2];
        const int64_t n { out.prepare(int64_t(w - i), dst) };

        for (int c = 0; c < channels && c < out.channels(); c++)
            for (int64_t k = 0; k < n; k++)
                dst[c][k] = m_data[((i + uint64_t(k)) % m_capacity) * size_t(channels) + size_t(c)];

        out.commit(n);
        i += uint64_t(n);
    }

    m_read.store(w, std::memory_order_release);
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

        self.m_quantum.store(int(frames), std::memory_order_relaxed);
        self.process(dst, int(frames));
        buf->datas[0].chunk->offset = 0;
        buf->datas[0].chunk->stride = Stride;
        buf->datas[0].chunk->size = frames * Stride;
    }

    pw_stream_queue_buffer(self.m_stream, b);
}

void Engine::OnCapture(void *data)
{
    auto &self { *static_cast<Engine*>(data) };
    pw_buffer *b { pw_stream_dequeue_buffer(self.m_capture) };

    if (!b)
        return;

    const spa_data &d { b->buffer->datas[0] };
    const int ch { self.m_inputs };

    if (d.data && d.chunk && ch > 0)
    {
        const uint32_t stride { uint32_t(sizeof(float)) * uint32_t(ch) };
        const uint32_t offset { std::min(d.chunk->offset, d.maxsize) };
        const uint32_t size { std::min(d.chunk->size, d.maxsize - offset) };
        const auto *src { reinterpret_cast<const float*>(static_cast<const uint8_t*>(d.data) + offset) };

        const uint64_t w { self.m_inWrite.load(std::memory_order_relaxed) }, r { self.m_inRead.load(std::memory_order_acquire) };
        const uint64_t frames { std::min<uint64_t>(size / stride, InputRingFrames - (w - r)) }; // What doesn't fit is lost

        for (uint64_t i = 0; i < frames; i++)
            std::memcpy(&self.m_inRing[((w + i) & (InputRingFrames - 1)) * size_t(ch)], src + i * uint64_t(ch), stride);

        self.m_inWrite.store(w + frames, std::memory_order_release);
    }

    pw_stream_queue_buffer(self.m_capture, b);
}

void Engine::pullInput(int frames, int quantum) noexcept
{
    const int ch { m_inputs };
    const auto silence { [&]{
        for (int c = 0; c < ch; c++)
            std::memset(m_inBufs[c], 0, sizeof(float) * size_t(frames));
    } };

    if (!m_inputOn.load(std::memory_order_acquire))
    {
        // Closed: whatever it left is stale
        m_inRead.store(m_inWrite.load(std::memory_order_acquire), std::memory_order_release);
        m_inPrimed = false;
        silence();
        return;
    }

    // The input device's buffers and ours don't come in a known order (nor, with two devices, at
    // exactly the same rate): read a buffer behind what it wrote, and never fall further behind
    const uint64_t w { m_inWrite.load(std::memory_order_acquire) };
    uint64_t r { m_inRead.load(std::memory_order_relaxed) };
    uint64_t available { w - r };
    const uint64_t target { uint64_t(frames) + uint64_t(std::max(quantum, frames)) };

    if (!m_inPrimed && available < target)
    {
        silence();
        return;
    }

    m_inPrimed = true;

    if (available < uint64_t(frames))
    {
        m_inPrimed = false; // Underrun: wait for a buffer again
        silence();
        return;
    }

    if (available > target + uint64_t(std::max(quantum, frames)) * 3)
    {
        r = w - target;
        available = target;
    }

    for (int i = 0; i < frames; i++)
    {
        const float *frame { &m_inRing[((r + uint64_t(i)) & (InputRingFrames - 1)) * size_t(ch)] };

        for (int c = 0; c < ch; c++)
            m_inBufs[c][i] = frame[c];
    }

    m_inRead.store(r + uint64_t(frames), std::memory_order_release);
    m_inBacklog = int(available - uint64_t(frames));
    m_inLate.store(m_inBacklog, std::memory_order_relaxed);
    tapTuner(frames);
}

void Engine::tapTuner(int frames) noexcept
{
    const int input { m_tunerInput.load(std::memory_order_acquire) };

    if (input < 0 || input >= m_inputs)
        return;

    const bool stereo { m_tunerStereo.load(std::memory_order_relaxed) && input + 1 < m_inputs };
    const float *a { m_inBufs[input] }, *b { stereo ? m_inBufs[input + 1] : nullptr };
    const uint64_t w { m_tunerWrite.load(std::memory_order_relaxed) };

    for (int i = 0; i < frames; i++)
        m_tunerRing[(w + uint64_t(i)) & (TunerRingFrames - 1)] = b ? 0.5f * (a[i] + b[i]) : a[i];

    m_tunerWrite.store(w + uint64_t(frames), std::memory_order_release);

    if (m_tunerMute.load(std::memory_order_relaxed))
    {
        std::memset(m_inBufs[input], 0, sizeof(float) * size_t(frames));

        if (stereo)
            std::memset(m_inBufs[input + 1], 0, sizeof(float) * size_t(frames));
    }
}

uint64_t Engine::readTuner(float *out, int frames) const noexcept
{
    frames = std::clamp(frames, 0, int(TunerRingFrames / 2));
    const uint64_t w { m_tunerWrite.load(std::memory_order_acquire) };
    const uint64_t fresh { w - m_tunerRead };
    m_tunerRead = w;

    for (int i = 0; i < frames; i++)
        out[i] = w >= uint64_t(frames - i) ? m_tunerRing[(w - uint64_t(frames - i)) & (TunerRingFrames - 1)] : 0.f;

    return fresh;
}

void Engine::click(int64_t pos, int frames, int64_t origin) noexcept
{
    if (!m_current)
        return;

    // The count-in (and a snapshot without the timeline's beats): steady beats from @p origin
    // (no allocation: the audio thread)
    MixSnapshot::ClickSegment steady {};
    const MixSnapshot::ClickSegment *first { m_current->clicks.data() };
    size_t count { m_current->clicks.size() };

    if (origin != 0 || count == 0)
    {
        const double fpb { m_current->framesPerBeat };

        if (fpb < 16.0)
            return;

        steady = { double(origin), 0.0, fpb / double(Ppq), 0.0, double(Ppq), std::max(1, m_current->beatsPerBar) };
        first = &steady;
        count = 1;
    }

    const std::span<const MixSnapshot::ClickSegment> segs { first, count };
    const int length { m_rate / 16 }; // About 60 ms

    // The first beat at or after @p from, and whether it starts a bar
    const auto nextBeat { [&segs](int64_t from, bool &accent) -> int64_t {
        size_t i { 0 };

        while (i + 1 < segs.size() && segs[i + 1].frame <= double(from))
            i++;

        for (; i < segs.size(); i++)
        {
            const MixSnapshot::ClickSegment &s { segs[i] };

            if (s.beatTicks <= 0.0 || s.fpt <= 0.0)
                continue;

            const double start { i == 0 ? double(from) : std::max(double(from), s.frame) };
            const double tick { s.tick + (start - s.frame) / s.fpt };
            int64_t k { int64_t(std::ceil((tick - s.barTick) / s.beatTicks - 1e-9)) };
            int64_t at { std::llround(s.frame + (s.barTick + double(k) * s.beatTicks - s.tick) * s.fpt) };

            if (at < from)
                at = std::llround(s.frame + (s.barTick + double(++k) * s.beatTicks - s.tick) * s.fpt);

            // Past the next piece's start: its beats
            if (i + 1 < segs.size() && double(at) >= segs[i + 1].frame)
                continue;

            accent = ((k % s.beatsPerBar) + s.beatsPerBar) % s.beatsPerBar == 0;
            return at;
        }

        return INT64_MAX;
    } };

    bool accent { false };
    int64_t next { nextBeat(pos, accent) };

    for (int i = 0; i < frames; i++)
    {
        if (pos + i == next)
        {
            m_clickAge = 0;
            m_clickAccent = accent;
            next = nextBeat(pos + i + 1, accent);
        }

        if (m_clickAge < 0)
        {
            // Nothing until the next beat
            if (next >= pos + frames)
                break;

            i = int(next - pos) - 1;
            continue;
        }

        if (m_clickAge >= length)
        {
            m_clickAge = -1;
            continue;
        }

        // A short, bright tick: a decaying sine, higher on the bar's first beat
        const float t { float(m_clickAge) / float(m_rate) };
        const float freq { m_clickAccent ? 1568.f : 1046.5f };
        const float v { std::sin(6.2831853f * freq * t) * std::exp(-t * 70.f) * (m_clickAccent ? 0.5f : 0.33f) * m_clickGain.load(std::memory_order_relaxed) };

        m_bufs[0][i] += v;

        if (m_channels > 1)
            m_bufs[1][i] += v;

        m_clickAge++;
    }
}

void Engine::record(int64_t countIn) noexcept
{
    m_countInTotal.store(std::max<int64_t>(0, countIn));
    m_countIn.store(std::max<int64_t>(0, countIn));
    m_recording.store(true);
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

/* --------------------------------------------- MIDI -------------------------------------------- */

std::bitset<128> Engine::midiKeys() const noexcept
{
    std::bitset<128> keys;

    for (int half = 0; half < 2; half++)
    {
        const uint64_t bits { m_midiDown[half].load(std::memory_order_relaxed) };

        for (int k = 0; k < 64; k++)
            if (bits & (uint64_t(1) << k))
                keys.set(size_t(half * 64 + k));
    }

    return keys;
}

int Engine::readRecordedMidi(RecordedMidi *out, int max) noexcept
{
    const uint32_t write { m_recordedWrite.load(std::memory_order_acquire) };
    uint32_t read { m_recordedRead.load(std::memory_order_relaxed) };
    int n { 0 };

    while (read != write && n < max)
        out[n++] = m_recorded[read++ % RecordedRingSize];

    m_recordedRead.store(read, std::memory_order_release);
    return n;
}

void Engine::sendMidi(const MidiMessage &message) noexcept
{
    const uint32_t write { m_sentWrite.load(std::memory_order_relaxed) };

    if (write - m_sentRead.load(std::memory_order_acquire) >= SentRingSize)
        return;

    m_sent[write % SentRingSize] = message;
    m_sentWrite.store(write + 1, std::memory_order_release);
}

bool Engine::routeMidi(int64_t pos, bool record) noexcept
{
    // The MIDI keyboards', then what the app played
    MidiMessage messages[384];
    MidiInput *input { m_midiInput.load(std::memory_order_acquire) };
    int count { input ? input->read(messages, 256) : 0 };

    {
        const uint32_t write { m_sentWrite.load(std::memory_order_acquire) };
        uint32_t read { m_sentRead.load(std::memory_order_relaxed) };

        while (read != write && count < int(std::size(messages)))
            messages[count++] = m_sent[read++ % SentRingSize];

        m_sentRead.store(read, std::memory_order_release);
    }

    if (count == 0)
        return false;

    // What plays: the selected track's instrument, and those of the tracks monitored
    Instrument *targets[MaxMidiTargets];
    int targetCount { 0 };

    if (m_current)
    {
        const uint64_t id { m_midiTrack.load(std::memory_order_relaxed) };

        for (const auto &t : m_current->tracks)
            if (t.instrument && (t.id == id || t.midiMonitor) && targetCount < MaxMidiTargets)
                targets[targetCount++] = t.instrument.get();
    }

    uint64_t down[2] { m_midiDown[0].load(std::memory_order_relaxed), m_midiDown[1].load(std::memory_order_relaxed) };

    for (int i = 0; i < count; i++)
    {
        const MidiMessage &m { messages[i] };
        const uint8_t type { uint8_t(m.status & 0xF0) };
        const int key { m.data1 };
        const bool noteOn { type == 0x90 && m.data2 > 0 };
        const bool noteOff { type == 0x80 || (type == 0x90 && m.data2 == 0) };
        const bool pedal { type == 0xB0 && key == 64 };

        // Recorded: notes and the pedal, for the tracks recording
        if (record && m_current && (noteOn || noteOff || pedal))
            for (const auto &t : m_current->tracks)
            {
                if (!t.midiRecord)
                    continue;

                const uint32_t write { m_recordedWrite.load(std::memory_order_relaxed) };

                if (write - m_recordedRead.load(std::memory_order_acquire) >= RecordedRingSize)
                    break;

                m_recorded[write % RecordedRingSize] = { t.id, pos, m };
                m_recordedWrite.store(write + 1, std::memory_order_release);
            }

        if (noteOn)
        {
            // A key held again (or still sounding on the pedal): its notes stop first
            midiNoteOff(key);

            if (targetCount == 0)
                continue;

            HeldKey &held { m_midiHeld[key] };

            for (int t = 0; t < targetCount; t++)
            {
                held.targets[t] = targets[t];
                targets[t]->liveNote(uint8_t(key), m.data2);
            }

            held.count = targetCount;
            m_midiSustained.reset(size_t(key));
            down[key / 64] |= uint64_t(1) << (key % 64);
        }
        else if (noteOff)
        {
            down[key / 64] &= ~(uint64_t(1) << (key % 64));

            if (m_sustain && m_midiHeld[key].count > 0)
                m_midiSustained.set(size_t(key));
            else
                midiNoteOff(key);
        }
        else if (pedal)
        {
            // Sustain pedal: released notes keep sounding until it's let go
            m_sustain = m.data2 >= 64;

            if (!m_sustain)
            {
                for (int k = 0; k < 128; k++)
                    if (m_midiSustained.test(size_t(k)))
                        midiNoteOff(k);

                m_midiSustained.reset();
            }
        }
        else if (type == 0xE0)
        {
            // Pitch bend: 14 bits, 8192 in the middle
            const float bend { float((int(m.data2) << 7 | int(m.data1)) - 8192) / 8192.f };

            for (int t = 0; t < targetCount; t++)
                targets[t]->setPitchBend(bend);
        }
        else if (type == 0xB0 && key == 1)
        {
            for (int t = 0; t < targetCount; t++)
                targets[t]->setModulation(float(m.data2) / 127.f);
        }
        else if (type == 0xB0 && (key == 120 || key == 123))
        {
            // All Sound Off, All Notes Off
            for (int k = 0; k < 128; k++)
                midiNoteOff(k);

            m_midiSustained.reset();
            down[0] = down[1] = 0;
        }
    }

    m_midiDown[0].store(down[0], std::memory_order_relaxed);
    m_midiDown[1].store(down[1], std::memory_order_relaxed);
    return true;
}

void Engine::midiNoteOff(int key) noexcept
{
    HeldKey &held { m_midiHeld[key] };

    for (int t = 0; t < held.count; t++)
        held.targets[t]->liveNote(uint8_t(key), 0);

    held.count = 0;
}

void Engine::dropMidiTargets(const MixSnapshot &next) noexcept
{
    // The held instruments are all in m_current (still alive here): those that aren't in next
    // get their note offs, in case something else keeps them, and are forgotten
    for (int key = 0; key < 128; key++)
    {
        HeldKey &held { m_midiHeld[key] };
        int kept { 0 };

        for (int t = 0; t < held.count; t++)
        {
            Instrument *target { held.targets[t] };
            bool found { false };

            for (const auto &track : next.tracks)
                if (track.instrument.get() == target)
                {
                    found = true;
                    break;
                }

            if (found)
                held.targets[kept++] = target;
            else
                target->liveNote(uint8_t(key), 0);
        }

        held.count = kept;
    }
}

float Engine::Shifter::process(float x, double ratio) noexcept
{
    buf[write] = x;

    // The delay glides by (1 - ratio) a frame: read faster (shorter delay) for a higher pitch.
    // Two taps half a window apart, each faded in and out over the window (sin², adding up to 1)
    delay += 1.0 - ratio;

    while (delay < 0.0)
        delay += Window;

    while (delay >= Window)
        delay -= Window;

    float y { 0.f };

    for (const double d : { delay, delay + Window * 0.5 >= Window ? delay - Window * 0.5 : delay + Window * 0.5 })
    {
        const double at { double(write) - d - 4.0 };
        const double f { std::floor(at) };
        const float t { float(at - f) };
        const int i0 { (int(f) % Size + Size) % Size }, i1 { (i0 + 1) % Size };
        const float s { buf[i0] + (buf[i1] - buf[i0]) * t };
        const float w { float(std::sin(3.14159265358979 * d / Window)) };
        y += s * w * w;
    }

    write = (write + 1) % Size;
    return y;
}

void Engine::process(float *out, int frames) noexcept
{
    const double rate { m_vsRate.load(std::memory_order_relaxed) };

    // Varispeed while playing (not recording, counting in nor filling the plug-ins first)
    const bool vs { rate != 1.0 && m_playing.load(std::memory_order_relaxed) && m_wasPlaying && !m_recording.load(std::memory_order_relaxed) &&
                    m_countIn.load(std::memory_order_relaxed) <= 0 && m_prerollLeft <= 0 && frames <= VsMaxFrames &&
                    !m_vsIn.empty() && m_seek.load(std::memory_order_relaxed) < 0 };

    if (!vs)
    {
        m_vsActive = false;
        processDirect(out, frames);
        return;
    }

    const int ch { m_channels };

    if (!m_vsActive)
    {
        // A frame of silence behind the first one read (the interpolation looks one back)
        m_vsActive = true;
        m_vsFill = 1;
        m_vsPhase = 1.0;
        std::memset(m_vsIn.data(), 0, sizeof(float) * size_t(ch));
    }

    // Enough of the timeline rendered for this buffer (two frames past the last one read)
    const int need { int(std::floor(m_vsPhase + double(frames - 1) * rate)) + 3 };

    if (need > m_vsFill)
    {
        processDirect(m_vsIn.data() + size_t(m_vsFill) * size_t(ch), need - m_vsFill);
        m_vsFill = need;
    }

    const auto at { [this, ch](int frame, int c) { return m_vsIn[size_t(frame) * size_t(ch) + size_t(c)]; } };

    for (int i = 0; i < frames; i++)
    {
        const double pos { m_vsPhase + double(i) * rate };
        const int k { int(pos) };
        const float t { float(pos - double(k)) };

        for (int c = 0; c < ch; c++)
        {
            const float y0 { at(k - 1, c) }, y1 { at(k, c) }, y2 { at(k + 1, c) }, y3 { at(k + 2, c) };
            const float a { -0.5f * y0 + 1.5f * y1 - 1.5f * y2 + 0.5f * y3 };
            const float b { y0 - 2.5f * y1 + 2.f * y2 - 0.5f * y3 };
            const float cc { -0.5f * y0 + 0.5f * y2 };
            out[size_t(i) * size_t(ch) + size_t(c)] = ((a * t + b) * t + cc) * t + y1;
        }
    }

    // What was read goes (all but the frame behind the next one)
    const double next { m_vsPhase + double(frames) * rate };
    const int used { std::max(0, std::min(m_vsFill, int(next) - 1)) };
    std::memmove(m_vsIn.data(), m_vsIn.data() + size_t(used) * size_t(ch), sizeof(float) * size_t(m_vsFill - used) * size_t(ch));
    m_vsFill -= used;
    m_vsPhase = next - used;

    // Speed Only: the pitch put back
    if (m_vsKeepPitch.load(std::memory_order_relaxed))
        for (int c = 0; c < ch && c < int(m_vsShift.size()); c++)
            for (int i = 0; i < frames; i++)
            {
                float &v { out[size_t(i) * size_t(ch) + size_t(c)] };
                v = m_vsShift[size_t(c)].process(v, 1.0 / rate);
            }
}

void Engine::processDirect(float *out, int frames) noexcept
{
#if defined(__SSE__)
    // Denormals (the tails of the gain glides) are flushed to zero: they are very slow to compute
    _mm_setcsr(_mm_getcsr() | 0x8040);
#endif

    // The newest snapshot, if there's one. The old one goes back to the main thread to be freed
    if (MixSnapshot *next { m_pending.exchange(nullptr, std::memory_order_acq_rel) })
    {
        dropMidiTargets(*next);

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
        m_quietFrames = 0; // E.g. a plug-in added: it runs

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
        {
            Mixer::ReleaseNotes(*m_current);

            // Moved while playing: the plug-ins with latency are filled again from there
            if (playing && m_wasPlaying)
                m_prerollLeft = m_current->latency;
        }
    }

    // Stopped during a pre-roll: nothing was heard yet, nothing fades out
    if (!playing && m_prerollLeft > 0)
    {
        m_prerollLeft = 0;
        m_wasPlaying = false;

        if (m_current)
            Mixer::ReleaseNotes(*m_current);
    }

    const bool midi { routeMidi(pos, playing && m_recording.load(std::memory_order_relaxed) && m_countIn.load(std::memory_order_relaxed) <= 0) };

    // Something that may make the plug-ins sound: they're awake (see below)
    const uint32_t activity { PluginInstance::Activity().load(std::memory_order_acquire) };

    if (playing || midi || activity != m_seenActivity || m_keepAwake.load(std::memory_order_relaxed) || (m_current && m_current->live))
        m_quietFrames = 0;

    m_seenActivity = activity;

    if (!m_current || (!playing && !m_wasPlaying))
    {
        // Stopped. Plug-ins keep running on silence (tails ring out, parameter changes arrive) and
        // monitored inputs are heard. Like Logic's, they sleep once nothing has been heard for a
        // while (tails over): they cost nothing then. Woken by playing, MIDI, a monitored input, a
        // parameter change, a plug-in asking for it, or a change in the mix.
        const bool asleep { m_quietFrames >= int64_t(QuietSeconds) * int64_t(m_rate) };
        const bool run { m_current && (m_current->hasPlugins || m_current->live) && !asleep };
        m_quiet.store(!run, std::memory_order_relaxed);

        for (int done = 0; done < frames; )
        {
            const int n { std::min(frames - done, int(Mixer::MaxBlock)) };
            pullInput(n, frames);

            if (run)
            {
                m_mixer.setCycle(false);
                m_mixer.setInputs(m_inBufs, m_inputs);
                m_mixer.process(*m_current, pos, n, m_bufs, m_channels, 1.f, 1.f, false);
                float *chunk { out + size_t(done) * size_t(m_channels) };
                interleave(chunk, n);

                // Heard: still awake
                bool quiet { true };

                for (size_t i = 0; i < size_t(n) * size_t(m_channels) && quiet; i++)
                    quiet = std::fabs(chunk[i]) < QuietLevel;

                m_quietFrames = quiet ? m_quietFrames + n : 0;
            }
            else
                std::memset(out + size_t(done) * size_t(m_channels), 0, sizeof(float) * size_t(m_channels) * size_t(n));

            done += n;
        }

        if (m_current && !run)
            m_mixer.idle(*m_current, pos, frames);

        m_wasPlaying = false;
        return;
    }

    m_quiet.store(false, std::memory_order_relaxed);

    if (playing && !m_wasPlaying)
    {
        m_fadeIn = true;
        m_prerollLeft = m_current->latency;
    }

    int done { 0 };

    const bool recording { m_recording.load(std::memory_order_relaxed) };

    if (m_prerollLeft > 0)
    {
        const bool cycle { m_cycle.load(std::memory_order_relaxed) };
        const int64_t cStart { m_cycleStart.load(std::memory_order_relaxed) }, cEnd { m_cycleEnd.load(std::memory_order_relaxed) };
        const bool cycling { cycle && cEnd > cStart };

        // Where it'll play from (past the cycle's end: its start)
        if (cycling && pos >= cEnd)
            pos = cStart;

        // More to render than the count-in leaves time for: silent, faster than real time
        const int64_t countIn { std::max<int64_t>(0, m_countIn.load(std::memory_order_relaxed)) };

        if (preroll(pos, countIn, frames, cycling, cStart, cEnd))
        {
            std::memset(out, 0, sizeof(float) * size_t(m_channels) * size_t(frames));
            m_wasPlaying = true;

            if (m_seek.load(std::memory_order_relaxed) < 0)
                m_position.store(pos, std::memory_order_relaxed);

            return;
        }
    }

    while (done < frames)
    {
        int n { std::min(frames - done, int(Mixer::MaxBlock)) };

        // Count-in: only the click (and the inputs being monitored), the playhead held
        if (const int64_t left { m_countIn.load(std::memory_order_relaxed) }; playing && left > 0)
        {
            n = int(std::min<int64_t>(n, left));
            pullInput(n, frames);
            m_mixer.setCycle(false);

            if (m_prerollLeft > 0 && left <= m_prerollLeft)
            {
                // Its last frames are the pre-roll's (unheard): the frames as far before the playhead
                const bool cycle { m_cycle.load(std::memory_order_relaxed) };
                const int64_t cStart { m_cycleStart.load(std::memory_order_relaxed) }, cEnd { m_cycleEnd.load(std::memory_order_relaxed) };
                m_mixer.setCycle(cycle && cEnd > cStart && pos < cEnd, cStart, cEnd);
                m_mixer.setFloor(pos);
                m_mixer.setInputs(nullptr, 0);
                m_mixer.process(*m_current, pos - left, n, m_bufs, m_channels);
                m_mixer.setFloor(INT64_MIN);
                m_prerollLeft = left - n;

                for (int c = 0; c < m_channels; c++)
                    std::memset(m_bufs[c], 0, sizeof(float) * size_t(n));
            }
            else
            {
                m_mixer.setInputs(m_inBufs, m_inputs);
                m_mixer.process(*m_current, pos, n, m_bufs, m_channels, 1.f, 1.f, false);
            }

            click(m_countInTotal.load(std::memory_order_relaxed) - left, n, 0);
            interleave(out + size_t(done) * size_t(m_channels), n);

            // Unless the main thread stopped it meanwhile
            int64_t expected { left };
            m_countIn.compare_exchange_strong(expected, left - n, std::memory_order_relaxed);
            done += n;
            continue;
        }

        // The cycle's end falls inside this block: play up to it, then go on from its start.
        // While recording too (Logic's cycle recording): what's recorded goes on in one piece, the
        // Session cuts it into the passes
        const bool cycle { m_cycle.load(std::memory_order_relaxed) };
        const int64_t cStart { m_cycleStart.load(std::memory_order_relaxed) }, cEnd { m_cycleEnd.load(std::memory_order_relaxed) };

        if (cycle && playing && cEnd > cStart)
        {
            if (pos >= cEnd)
            {
                pos = cStart;
                // Before the cycle's start plays again. Not those of tracks playing early: they went
                // round already (Mixer::stretches())
                Mixer::ReleaseNotes(*m_current, false);
            }

            if (pos + n > cEnd)
                n = int(cEnd - pos);
        }

        m_mixer.setCycle(cycle && playing && cEnd > cStart && pos < cEnd, cStart, cEnd);

        // Starting fades in, stopping plays one last block fading out
        float from { 1.f }, to { 1.f };

        if (!playing)
            to = 0.f;
        else if (m_fadeIn)
            from = 0.f;

        m_fadeIn = false;
        pullInput(n, frames);
        m_mixer.setInputs(m_inBufs, m_inputs);
        m_mixer.process(*m_current, pos, n, m_bufs, m_channels, from, to);

        // What the record enabled tracks get, as it's played. Tracks recording the same input
        // share a buffer (see Session::TakeAudio): written once
        if (recording && playing)
        {
            const auto &tracks { m_current->tracks };

            for (size_t i = 0; i < tracks.size(); i++)
            {
                const auto &buffer { tracks[i].record };

                if (!buffer)
                    continue;

                bool written { false };

                for (size_t j = 0; j < i && !written; j++)
                    written = tracks[j].record == buffer;

                if (!written)
                    buffer->write(m_inBufs, m_inputs, n, pos, m_inBacklog);
            }
        }

        if (playing && (recording ? m_clickRecording : m_metronome).load(std::memory_order_relaxed))
            click(pos, n, 0);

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

bool Engine::preroll(int64_t pos, int64_t until, int frames, bool cycle, int64_t cStart, int64_t cEnd) noexcept
{
    if (m_prerollLeft <= until)
        return false;

    // What came from the input meanwhile isn't needed: its ring keeps moving
    pullInput(std::min(frames, int(Mixer::MaxBlock)), frames);

    timespec start;
    clock_gettime(CLOCK_MONOTONIC, &start);
    const double budget { 0.5 * double(frames) / double(m_rate) };

    m_mixer.setCycle(cycle && pos < cEnd, cStart, cEnd);
    m_mixer.setFloor(pos);
    m_mixer.setInputs(nullptr, 0);

    while (m_prerollLeft > until)
    {
        const int n { int(std::min<int64_t>({ int64_t(Mixer::MaxBlock), int64_t(std::max(frames, 256)), m_prerollLeft - until })) };
        m_mixer.process(*m_current, pos - m_prerollLeft, n, m_bufs, m_channels);
        m_prerollLeft -= n;

        timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);

        if (double(now.tv_sec - start.tv_sec) + double(now.tv_nsec - start.tv_nsec) * 1e-9 > budget)
            break;
    }

    m_mixer.setFloor(INT64_MIN);
    return m_prerollLeft > until;
}

/* ------------------------------------------- Devices ------------------------------------------- */

namespace
{

// PipeWire's audio devices: their names, channels and the defaults (asked with a round trip)
struct DeviceQuery
{
    struct Node
    {
        DeviceQuery *query;
        std::string name, description, mediaClass, position;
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
};

bool IsOutput(const std::string &mediaClass) { return mediaClass == "Audio/Sink" || mediaClass == "Audio/Duplex"; }
bool IsInput(const std::string &mediaClass) { return mediaClass == "Audio/Source" || mediaClass == "Audio/Source/Virtual" || mediaClass == "Audio/Duplex"; }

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

            if (!mediaClass || (!IsOutput(mediaClass) && !IsInput(mediaClass)))
                return;

            auto node { std::make_unique<DeviceQuery::Node>() };
            node->query = &q;
            node->mediaClass = mediaClass;

            if (const char *name { spa_dict_lookup(props, PW_KEY_NODE_NAME) })
                node->name = name;

            if (const char *description { spa_dict_lookup(props, PW_KEY_NODE_DESCRIPTION) })
                node->description = description;
            else if (const char *nick { spa_dict_lookup(props, PW_KEY_NODE_NICK) })
                node->description = nick;
            else
                node->description = node->name;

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

struct FoundNode
{
    std::string name, description, mediaClass, position;
    int channels { 0 };
};

struct Found
{
    std::vector<FoundNode> nodes;
    std::string defaultSink, defaultSource;

    // The one named @p name, else the default, else the first (null: none)
    const FoundNode *pick(const std::string &name, bool output) const
    {
        const FoundNode *def {}, *first {};

        for (const auto &n : nodes)
        {
            if (output ? !IsOutput(n.mediaClass) : !IsInput(n.mediaClass))
                continue;

            if (!name.empty() && n.name == name)
                return &n;

            if (n.name == (output ? defaultSink : defaultSource))
                def = &n;

            if (!first)
                first = &n;
        }

        return def ? def : first;
    }
};

Found QueryPipeWire()
{
    pw_init(nullptr, nullptr); // Counted: Devices() may come before any Engine
    Found found;
    DeviceQuery q;
    q.loop = pw_main_loop_new(nullptr);

    if (!q.loop)
        return found;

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

        found.defaultSink = q.defaultSink;
        found.defaultSource = q.defaultSource;

        for (auto &n : q.nodes)
        {
            found.nodes.push_back({ n->name, n->description, n->mediaClass, n->position, n->channels });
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
    return found;
}

// The channel positions of a device ("[ FL, FR ]"), numbered ones if it doesn't say, stereo for
// mono devices or none (PipeWire mixes it down)
std::vector<uint32_t> Positions(const FoundNode *node)
{
    std::vector<uint32_t> positions;

    if (node)
    {
        std::string list { node->position };

        for (char &c : list)
            if (c == ',' || c == '[' || c == ']')
                c = ' ';

        std::istringstream names { list };

        for (std::string name; names >> name && positions.size() < size_t(MaxDeviceChannels); )
            positions.push_back(spa_type_audio_channel_from_short_name(name.c_str()));

        if (int(positions.size()) != node->channels && node->channels > 0)
            positions.clear();

        for (int i = 0; positions.empty() && i < std::min(node->channels, MaxDeviceChannels); i++)
            positions.push_back(SPA_AUDIO_CHANNEL_AUX0 + uint32_t(i));
    }

    if (positions.size() < 2)
        positions = { SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR };

    return positions;
}

const spa_pod *AudioFormat(spa_pod_builder &builder, int rate, const std::vector<uint32_t> &positions)
{
    spa_audio_info_raw info {};
    info.format = SPA_AUDIO_FORMAT_F32;
    info.rate = uint32_t(rate);
    info.channels = uint32_t(positions.size());

    for (size_t c = 0; c < positions.size() && c < SPA_AUDIO_MAX_CHANNELS; c++)
        info.position[c] = positions[c];

    return spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info);
}

}

AudioDevices Engine::Devices() noexcept
{
    const Found found { QueryPipeWire() };
    AudioDevices devices;
    devices.defaultOutput = found.defaultSink;
    devices.defaultInput = found.defaultSource;

    for (const auto &n : found.nodes)
    {
        const AudioDevice d { n.name, n.description, n.channels };

        if (IsOutput(n.mediaClass))
            devices.outputs.push_back(d);

        if (IsInput(n.mediaClass))
            devices.inputs.push_back(d);
    }

    const auto byName { [](const AudioDevice &a, const AudioDevice &b){ return a.description < b.description; } };
    std::sort(devices.outputs.begin(), devices.outputs.end(), byName);
    std::sort(devices.inputs.begin(), devices.inputs.end(), byName);
    return devices;
}

bool Engine::start(int sampleRate, const AudioSetup &setup) noexcept
{
    stop();
    m_rate = sampleRate;
    m_setup = setup;
    m_setup.bufferSize = std::clamp(setup.bufferSize, 16, 8192);
    m_quantum.store(0);

    // As many channels as the output device: outputs past 1-2 are its other outputs
    const Found found { QueryPipeWire() };
    const FoundNode *sink { found.pick(setup.output, true) }, *source { found.pick(setup.input, false) };
    const std::vector<uint32_t> positions { Positions(sink) };
    m_channels = int(positions.size());
    m_sourcePositions = Positions(source);
    m_source = source ? source->name : std::string();
    m_inputs = int(m_sourcePositions.size());

    m_buf.assign(size_t(m_channels) * Mixer::MaxBlock, 0.f);
    m_vsIn.assign(size_t(2 * VsMaxFrames + 8) * size_t(m_channels), 0.f);
    m_vsShift.assign(size_t(m_channels), Shifter {});
    m_vsActive = false;

    for (int c = 0; c < m_channels; c++)
        m_bufs[c] = m_buf.data() + size_t(c) * Mixer::MaxBlock;

    m_inBuf.assign(size_t(m_inputs) * Mixer::MaxBlock, 0.f);

    for (int c = 0; c < m_inputs; c++)
        m_inBufs[c] = m_inBuf.data() + size_t(c) * Mixer::MaxBlock;

    m_inRing.assign(size_t(m_inputs) * InputRingFrames, 0.f);
    m_inWrite.store(0);
    m_inRead.store(0);
    m_inPrimed = false;

    m_loop = pw_thread_loop_new("levels-audio", nullptr);

    if (!m_loop)
        return false;

    static pw_stream_events events {};
    events.version = PW_VERSION_STREAM_EVENTS;
    events.process = &Engine::OnProcess;

    const std::string latency { latencyProperty() };
    auto *props { pw_properties_new(
        PW_KEY_MEDIA_TYPE, "Audio",
        PW_KEY_MEDIA_CATEGORY, "Playback",
        PW_KEY_MEDIA_ROLE, "Production",
        PW_KEY_APP_NAME, "Levels Pro",
        PW_KEY_APP_ID, "org.cuarzo.LevelsPro",
        PW_KEY_NODE_NAME, "Levels Pro",
        PW_KEY_NODE_LATENCY, latency.c_str(),
        nullptr) };

    if (sink)
        pw_properties_set(props, PW_KEY_TARGET_OBJECT, sink->name.c_str());

    pw_thread_loop_lock(m_loop);
    m_stream = pw_stream_new_simple(pw_thread_loop_get_loop(m_loop), "Levels Pro", props, &events, this);
    bool ok { m_stream != nullptr };

    if (ok)
    {
        uint8_t buffer[1024];
        spa_pod_builder builder;
        spa_pod_builder_init(&builder, buffer, sizeof(buffer));
        const spa_pod *params[1] { AudioFormat(builder, sampleRate, positions) };

        ok = pw_stream_connect(m_stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
            pw_stream_flags(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS),
            params, 1) >= 0;
    }

    pw_thread_loop_unlock(m_loop);

    if (ok)
        ok = pw_thread_loop_start(m_loop) >= 0;

    if (!ok)
        stop();
    else if (m_wantCapture)
        setCapture(true);

    return ok;
}

std::string Engine::latencyProperty() const
{
    const int frames { m_lowLatency ? m_setup.bufferSize : std::max(m_setup.bufferSize, RelaxedBuffer) };
    return std::to_string(frames) + "/" + std::to_string(m_rate);
}

void Engine::setLowLatency(bool low) noexcept
{
    if (low == m_lowLatency)
        return;

    m_lowLatency = low;

    if (!m_loop)
        return;

    const std::string latency { latencyProperty() };
    const spa_dict_item item { SPA_DICT_ITEM_INIT(PW_KEY_NODE_LATENCY, latency.c_str()) };
    const spa_dict dict { SPA_DICT_INIT(&item, 1) };
    pw_thread_loop_lock(m_loop);

    for (pw_stream *stream : { m_stream, m_capture })
        if (stream)
            pw_stream_update_properties(stream, &dict);

    pw_thread_loop_unlock(m_loop);
}

void Engine::setCapture(bool capture) noexcept
{
    m_wantCapture = capture;

    if (!m_loop || capture == (m_capture != nullptr))
        return;

    if (!capture)
    {
        m_inputOn.store(false, std::memory_order_release);
        pw_thread_loop_lock(m_loop);
        pw_stream_destroy(m_capture);
        pw_thread_loop_unlock(m_loop);
        m_capture = nullptr;
        return;
    }

    static pw_stream_events events {};
    events.version = PW_VERSION_STREAM_EVENTS;
    events.process = &Engine::OnCapture;

    const std::string latency { latencyProperty() };
    auto *props { pw_properties_new(
        PW_KEY_MEDIA_TYPE, "Audio",
        PW_KEY_MEDIA_CATEGORY, "Capture",
        PW_KEY_MEDIA_ROLE, "Production",
        PW_KEY_APP_NAME, "Levels Pro",
        PW_KEY_APP_ID, "org.cuarzo.LevelsPro",
        PW_KEY_NODE_NAME, "Levels Pro Input",
        PW_KEY_NODE_LATENCY, latency.c_str(),
        nullptr) };

    if (!m_source.empty())
        pw_properties_set(props, PW_KEY_TARGET_OBJECT, m_source.c_str());

    pw_thread_loop_lock(m_loop);
    m_capture = pw_stream_new_simple(pw_thread_loop_get_loop(m_loop), "Levels Pro Input", props, &events, this);

    if (m_capture)
    {
        uint8_t buffer[1024];
        spa_pod_builder builder;
        spa_pod_builder_init(&builder, buffer, sizeof(buffer));
        const spa_pod *params[1] { AudioFormat(builder, m_rate, m_sourcePositions) };

        if (pw_stream_connect(m_capture, PW_DIRECTION_INPUT, PW_ID_ANY,
                pw_stream_flags(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS),
                params, 1) < 0)
        {
            pw_stream_destroy(m_capture);
            m_capture = nullptr;
        }
    }

    pw_thread_loop_unlock(m_loop);
    m_inputOn.store(m_capture != nullptr, std::memory_order_release);
}

Engine::Latency Engine::latency() const noexcept
{
    const auto seconds { [this](pw_stream *stream) -> double {
        pw_time t {};

        if (!stream || pw_stream_get_time_n(stream, &t, sizeof(t)) < 0 || t.rate.denom == 0)
            return 0.0;

        return double(t.delay) * double(t.rate.num) / double(t.rate.denom) + double(t.buffered) / double(m_rate);
    } };

    Latency l;
    l.output = seconds(m_stream);

    if (m_capture)
        l.input = seconds(m_capture) + double(m_inLate.load(std::memory_order_relaxed)) / double(m_rate);

    return l;
}

void Engine::stop() noexcept
{
    if (m_loop)
        pw_thread_loop_stop(m_loop);

    if (m_capture)
        pw_stream_destroy(m_capture);

    if (m_stream)
        pw_stream_destroy(m_stream);

    m_capture = nullptr;
    m_inputOn.store(false);

    if (m_loop)
        pw_thread_loop_destroy(m_loop);

    m_stream = nullptr;
    m_loop = nullptr;
    m_wasPlaying = false;

    // The audio thread is gone: the keys it held are let go
    for (int key = 0; key < 128; key++)
        midiNoteOff(key);

    m_midiSustained.reset();
    m_sustain = false;
    m_midiDown[0].store(0);
    m_midiDown[1].store(0);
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
