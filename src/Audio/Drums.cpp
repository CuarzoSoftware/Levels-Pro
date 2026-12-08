#include <Audio/Builtin.h>
#include <algorithm>
#include <cstring>

/*
 * Drum Kit: Levels Pro's own drum machine, every sound synthesized, on the General MIDI keys (like
 * Logic's drum kits: C1 kick, D1 snare, F#1 closed hi-hat…). Each hit is a voice; the closed and
 * pedal hi-hats choke the open one, as on a real kit.
 */

namespace LV
{

namespace
{

enum Param : size_t { Volume, Tune, Decay, KickPitch, KickLevel, SnareLevel, Snappy, HatLevel, TomLevel, CymbalLevel, PercLevel, ParamCount };

std::vector<BuiltinParam> Table()
{
    return {
        { "Volume", "Kit", -24, 6, 0, ParamUnit::Db },
        { "Tune", "Kit", -12, 12, 0, ParamUnit::Semitones },
        { "Decay", "Kit", 0, 1, 0.5, ParamUnit::Factor },
        { "Kick Pitch", "Kick", 0, 1, 0.5, ParamUnit::Percent },
        { "Kick", "Levels", 0, 1, 0.9, ParamUnit::Percent },
        { "Snare", "Levels", 0, 1, 0.8, ParamUnit::Percent },
        { "Snappy", "Snare", 0, 1, 0.6, ParamUnit::Percent },
        { "Hi-Hats", "Levels", 0, 1, 0.6, ParamUnit::Percent },
        { "Toms", "Levels", 0, 1, 0.75, ParamUnit::Percent },
        { "Cymbals", "Levels", 0, 1, 0.5, ParamUnit::Percent },
        { "Percussion", "Levels", 0, 1, 0.6, ParamUnit::Percent } };
}

enum class Kind : uint8_t { None, Kick, Snare, SideStick, Clap, ClosedHat, PedalHat, OpenHat, Tom, Crash, Ride, RideBell, Cowbell, Tambourine, Shaker, Claves };

struct Sound { Kind kind; float pitch; float pan; const char *name; };

/// What each key plays (General MIDI percussion, 35 … 75).
Sound SoundFor(int key) noexcept
{
    switch (key)
    {
    case 35: return { Kind::Kick, 0.8f, 0.f, "Kick 2" };
    case 36: return { Kind::Kick, 1.f, 0.f, "Kick 1" };
    case 37: return { Kind::SideStick, 1.f, 0.05f, "Side Stick" };
    case 38: return { Kind::Snare, 1.f, 0.05f, "Snare 1" };
    case 39: return { Kind::Clap, 1.f, -0.05f, "Clap" };
    case 40: return { Kind::Snare, 1.12f, 0.05f, "Snare 2" };
    case 41: return { Kind::Tom, 80.f, -0.35f, "Low Tom 2" };
    case 42: return { Kind::ClosedHat, 1.f, 0.25f, "Closed Hi-Hat" };
    case 43: return { Kind::Tom, 95.f, -0.25f, "Low Tom 1" };
    case 44: return { Kind::PedalHat, 1.f, 0.25f, "Pedal Hi-Hat" };
    case 45: return { Kind::Tom, 112.f, -0.1f, "Mid Tom 2" };
    case 46: return { Kind::OpenHat, 1.f, 0.25f, "Open Hi-Hat" };
    case 47: return { Kind::Tom, 132.f, 0.f, "Mid Tom 1" };
    case 48: return { Kind::Tom, 155.f, 0.15f, "High Tom 2" };
    case 49: return { Kind::Crash, 1.f, -0.3f, "Crash 1" };
    case 50: return { Kind::Tom, 180.f, 0.25f, "High Tom 1" };
    case 51: return { Kind::Ride, 1.f, 0.35f, "Ride 1" };
    case 53: return { Kind::RideBell, 1.f, 0.35f, "Ride Bell" };
    case 54: return { Kind::Tambourine, 1.f, 0.2f, "Tambourine" };
    case 56: return { Kind::Cowbell, 1.f, -0.2f, "Cowbell" };
    case 57: return { Kind::Crash, 1.15f, 0.3f, "Crash 2" };
    case 59: return { Kind::Ride, 1.1f, 0.35f, "Ride 2" };
    case 69: return { Kind::Shaker, 1.f, -0.25f, "Cabasa" };
    case 70: return { Kind::Shaker, 1.2f, 0.25f, "Shaker" };
    case 75: return { Kind::Claves, 1.f, 0.15f, "Claves" };
    default: return { Kind::None, 1.f, 0.f, nullptr };
    }
}

// The square waves of the metallic sounds (hi-hats, cymbals): ratios of a classic drum machine's
constexpr float MetalHz[6] { 205.3f, 304.4f, 369.6f, 522.7f, 540.f, 800.f };

struct Hit
{
    bool active { false };
    uint8_t key { 0 };
    Kind kind { Kind::None };
    float velocity { 0.f }, pitch { 1.f };
    float t { 0.f };              // Seconds since it started
    float amp { 1.f };            // Choke fade
    bool choked { false };
    double phase { 0.0 };
    double metal[6] {};
    float panL { 1.f }, panR { 1.f };
    float gain { 1.f };
    Svf filter, filter2;
};

class Drums final : public BuiltinInstrument
{
public:
    explicit Drums(int rate) : BuiltinInstrument(Table(), rate) {}

    Type type() const noexcept override { return Type::Drums; }
    std::string name() const override { return "Drum Kit"; }

    std::string keyName(int key) const override
    {
        const Sound s { SoundFor(key) };
        return s.name ? s.name : std::string();
    }

protected:
    void process(const NoteEvent *events, int count, float *left, float *right, int frames) noexcept override
    {
        std::memset(left, 0, sizeof(float) * size_t(frames));
        std::memset(right, 0, sizeof(float) * size_t(frames));
        int done { 0 }, e { 0 };

        while (done < frames)
        {
            while (e < count && events[e].offset <= done)
                trigger(events[e++]);

            const int until { e < count ? std::min(frames, std::max(events[e].offset, done + 1)) : frames };

            for (Hit &h : m_hits)
                if (h.active)
                    render(h, left + done, right + done, until - done);

            done = until;
        }

        while (e < count)
            trigger(events[e++]);
    }

    void allNotesOff() noexcept override
    {
        // Drums ring out (a note off doesn't stop a hit), but a panic does
        for (Hit &h : m_hits)
            h.choked = true;
    }

private:
    static constexpr int HitCount { 32 };

    void trigger(const NoteEvent &e) noexcept
    {
        if (e.velocity == 0)
            return; // Hits play to their end

        const Sound s { SoundFor(e.key) };

        if (s.kind == Kind::None)
            return;

        // The closed and pedal hi-hats choke the open one
        if (s.kind == Kind::ClosedHat || s.kind == Kind::PedalHat)
            for (Hit &h : m_hits)
                if (h.active && h.kind == Kind::OpenHat)
                    h.choked = true;

        // A free voice, or the oldest
        Hit *pick { &m_hits[0] };

        for (Hit &h : m_hits)
        {
            if (!h.active) { pick = &h; break; }
            if (h.t > pick->t) pick = &h;
        }

        Hit &h { *pick };
        h = Hit {};
        h.active = true;
        h.key = e.key;
        h.kind = s.kind;
        h.velocity = float(e.velocity) / 127.f;
        h.pitch = s.pitch * std::exp2(value(Tune) / 12.f);
        h.panL = std::sqrt(0.5f * (1.f - s.pan)) * 1.41421356f;
        h.panR = std::sqrt(0.5f * (1.f + s.pan)) * 1.41421356f;

        const float rate { float(m_rate) };

        switch (s.kind)
        {
        case Kind::Kick: h.gain = value(KickLevel); break;
        case Kind::Snare: case Kind::SideStick: case Kind::Clap:
            h.gain = value(SnareLevel);
            h.filter.set(s.kind == Kind::Clap ? 1200.f : s.kind == Kind::SideStick ? 2400.f : 1800.f * h.pitch, s.kind == Kind::Clap ? 0.55f : 0.2f, rate);
            break;
        case Kind::ClosedHat: case Kind::PedalHat: case Kind::OpenHat:
            h.gain = value(HatLevel);
            h.filter.set(7500.f, 0.3f, rate);
            h.filter2.set(10500.f, 0.1f, rate);
            break;
        case Kind::Tom: h.gain = value(TomLevel); break;
        case Kind::Crash: case Kind::Ride: case Kind::RideBell:
            h.gain = value(CymbalLevel);
            h.filter.set(s.kind == Kind::Crash ? 5000.f : s.kind == Kind::Ride ? 4200.f : 2600.f, 0.35f, rate);
            break;
        case Kind::Cowbell:
            h.gain = value(PercLevel);
            h.filter.set(2600.f, 0.6f, rate);
            break;
        case Kind::Tambourine: case Kind::Shaker:
            h.gain = value(PercLevel);
            h.filter.set(s.kind == Kind::Tambourine ? 8500.f : 6000.f, 0.25f, rate);
            break;
        case Kind::Claves: h.gain = value(PercLevel); break;
        case Kind::None: break;
        }

        h.gain *= std::pow(10.f, value(Volume) * 0.05f) * (0.25f + 0.75f * h.velocity);
    }

    float metal(Hit &h, float base) noexcept
    {
        float x { 0.f };

        for (int k = 0; k < 6; k++)
        {
            h.metal[k] += double(MetalHz[k] * base * h.pitch) / double(m_rate);
            h.metal[k] -= std::floor(h.metal[k]);
            x += h.metal[k] < 0.5 ? 1.f : -1.f;
        }

        return x / 6.f;
    }

    void render(Hit &h, float *left, float *right, int frames) noexcept
    {
        const float rate { float(m_rate) }, dt { 1.f / rate };
        const float decay { SliderFactor(value(Decay)) };
        const float snappy { value(Snappy) };

        for (int i = 0; i < frames; i++)
        {
            const float t { h.t };
            float y { 0.f }, length { 1.f };

            switch (h.kind)
            {
            case Kind::Kick:
            {
                // A sine sweeping down, and a click
                const float top { 110.f + 140.f * value(KickPitch) }, bottom { 48.f * h.pitch };
                const float f { bottom + (top * h.pitch - bottom) * std::exp(-t / 0.035f) };
                h.phase += double(f * dt);
                y = std::sin(float(2.0 * M_PI * h.phase)) * std::exp(-t / (0.32f * decay));
                y += m_noise.next() * std::exp(-t / 0.002f) * 0.35f;
                y = std::tanh(y * 1.4f);
                length = 1.6f * decay;
                break;
            }
            case Kind::Snare:
            {
                h.phase += double(185.f * h.pitch * dt);
                const float tone { (std::sin(float(2.0 * M_PI * h.phase)) + 0.5f * std::sin(float(2.0 * M_PI * h.phase * 1.78))) * std::exp(-t / 0.05f) };
                h.filter.tick(m_noise.next());
                const float noise { (h.filter.high + h.filter.band) * std::exp(-t / (0.11f * decay)) };
                y = tone * (1.f - 0.5f * snappy) * 0.8f + noise * (0.4f + snappy) * 0.9f;
                length = 0.8f * decay;
                break;
            }
            case Kind::SideStick:
            {
                h.phase += double(820.f * h.pitch * dt);
                h.filter.tick(m_noise.next());
                y = (std::sin(float(2.0 * M_PI * h.phase)) * 0.6f + h.filter.band * 2.f) * std::exp(-t / 0.012f);
                length = 0.12f;
                break;
            }
            case Kind::Clap:
            {
                // Three quick bursts, then a tail
                h.filter.tick(m_noise.next());
                float env { std::exp(-t / (0.14f * decay)) * 0.6f };

                for (const float at : { 0.f, 0.011f, 0.023f })
                    if (t >= at)
                        env += std::exp(-(t - at) / 0.0045f);

                y = h.filter.band * env * 2.2f;
                length = 0.9f * decay;
                break;
            }
            case Kind::ClosedHat: case Kind::PedalHat: case Kind::OpenHat:
            {
                const float tau { h.kind == Kind::OpenHat ? 0.32f * decay : h.kind == Kind::PedalHat ? 0.025f : 0.045f * decay };
                h.filter.tick(metal(h, 1.f) + m_noise.next() * 0.3f);
                h.filter2.tick(h.filter.high);
                y = h.filter2.high * std::exp(-t / tau) * 1.6f;
                length = tau * 8.f;
                break;
            }
            case Kind::Tom:
            {
                const float f { h.pitch * (1.f + 0.6f * std::exp(-t / 0.05f)) };
                h.phase += double(f * dt);
                y = std::sin(float(2.0 * M_PI * h.phase)) * std::exp(-t / (0.26f * decay));
                y += m_noise.next() * std::exp(-t / 0.004f) * 0.15f;
                length = 1.4f * decay;
                break;
            }
            case Kind::Crash: case Kind::Ride: case Kind::RideBell:
            {
                const float tau { h.kind == Kind::Crash ? 1.2f * decay : h.kind == Kind::Ride ? 0.9f * decay : 0.7f * decay };
                const float m { metal(h, h.kind == Kind::RideBell ? 2.2f : 1.45f) };
                h.filter.tick(m + m_noise.next() * (h.kind == Kind::Crash ? 0.8f : 0.25f));
                y = (h.kind == Kind::RideBell ? h.filter.band * 2.f : h.filter.high + h.filter.band * 0.5f) * std::exp(-t / tau);
                length = tau * 6.f;
                break;
            }
            case Kind::Cowbell:
            {
                h.metal[0] += double(587.f * h.pitch * dt);
                h.metal[1] += double(845.f * h.pitch * dt);
                h.metal[0] -= std::floor(h.metal[0]);
                h.metal[1] -= std::floor(h.metal[1]);
                h.filter.tick((h.metal[0] < 0.5 ? 1.f : -1.f) + (h.metal[1] < 0.5 ? 1.f : -1.f));
                y = h.filter.band * (0.7f * std::exp(-t / 0.012f) + 0.5f * std::exp(-t / (0.12f * decay)));
                length = 0.8f * decay;
                break;
            }
            case Kind::Tambourine: case Kind::Shaker:
            {
                h.filter.tick(m_noise.next() + (h.kind == Kind::Tambourine ? metal(h, 3.f) * 0.5f : 0.f));
                const float tau { h.kind == Kind::Tambourine ? 0.12f : 0.05f };
                const float attack { std::min(1.f, t / 0.004f) };
                y = h.filter.high * attack * std::exp(-t / (tau * decay)) * 1.2f;
                length = tau * 8.f * decay;
                break;
            }
            case Kind::Claves:
            {
                h.phase += double(2500.f * h.pitch * dt);
                y = std::sin(float(2.0 * M_PI * h.phase)) * std::exp(-t / 0.025f);
                length = 0.2f;
                break;
            }
            case Kind::None:
                h.active = false;
                return;
            }

            if (h.choked)
            {
                h.amp -= 1.f / (0.006f * rate);

                if (h.amp <= 0.f)
                {
                    h.active = false;
                    return;
                }
            }

            y *= h.gain * h.amp * 0.5f;
            left[i] += y * h.panL;
            right[i] += y * h.panR;
            h.t += dt;

            if (h.t > length)
            {
                h.active = false;
                return;
            }
        }
    }

    Hit m_hits[HitCount];
    Noise m_noise;
};

}

std::shared_ptr<Instrument> MakeDrums(int sampleRate)
{
    return std::make_shared<Drums>(sampleRate);
}

}
