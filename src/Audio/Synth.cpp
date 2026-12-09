#include <Audio/Builtin.h>
#include <algorithm>
#include <cstring>

/*
 * Levels Synth: Levels Pro's own polyphonic synthesizer.
 *
 * Per voice: two oscillators (sine, triangle, saw or square; the saw and square band limited with
 * PolyBLEP), the second one able to frequency modulate the first (electric pianos, bells), noise, a
 * resonant low pass filter (a state variable filter) with its own envelope and key tracking, and an
 * amplitude envelope. One LFO for all of them: vibrato and filter sweeps. 16 voices; a key played
 * again takes its own voice back, and with none free the oldest one is taken.
 */

namespace LV
{

namespace
{

enum Param : size_t
{
    Osc1Wave, Osc2Wave, Osc2Pitch, Osc2Detune, OscMix, FmAmount, FmDecay, NoiseLevel,
    Cutoff, Resonance, FilterEnv, KeyTrack, FAttack, FDecay, FSustain, FRelease,
    AAttack, ADecay, ASustain, ARelease, LfoRate, Vibrato, LfoFilter, VelocitySens, Width, Volume,
    ParamCount
};

std::vector<BuiltinParam> Table()
{
    const std::vector<const char*> waves { "Sine", "Triangle", "Saw", "Square" };
    return {
        { "Osc 1 Wave", "Oscillators", 0, 3, 2, ParamUnit::Choice, waves },
        { "Osc 2 Wave", "Oscillators", 0, 3, 2, ParamUnit::Choice, waves },
        { "Osc 2 Pitch", "Oscillators", -24, 24, 0, ParamUnit::Semitones },
        { "Osc 2 Detune", "Oscillators", -50, 50, 8, ParamUnit::Cents },
        { "Osc Mix", "Oscillators", 0, 1, 0.5, ParamUnit::Percent },
        { "FM Amount", "Oscillators", 0, 1, 0, ParamUnit::Percent },
        { "FM Decay", "Oscillators", 0, 1, 0.6, ParamUnit::Time },
        { "Noise", "Oscillators", 0, 1, 0, ParamUnit::Percent },
        { "Cutoff", "Filter", 0, 1, 0.78, ParamUnit::Hz },
        { "Resonance", "Filter", 0, 1, 0.15, ParamUnit::Percent },
        { "Filter Env", "Filter", 0, 1, 0.2, ParamUnit::Percent },
        { "Key Track", "Filter", 0, 1, 0.5, ParamUnit::Percent },
        { "Filter Attack", "Filter Envelope", 0, 1, 0.1, ParamUnit::Time },
        { "Filter Decay", "Filter Envelope", 0, 1, 0.6, ParamUnit::Time },
        { "Filter Sustain", "Filter Envelope", 0, 1, 0.5, ParamUnit::Percent },
        { "Filter Release", "Filter Envelope", 0, 1, 0.6, ParamUnit::Time },
        { "Attack", "Amp Envelope", 0, 1, 0.1, ParamUnit::Time },
        { "Decay", "Amp Envelope", 0, 1, 0.6, ParamUnit::Time },
        { "Sustain", "Amp Envelope", 0, 1, 0.8, ParamUnit::Percent },
        { "Release", "Amp Envelope", 0, 1, 0.55, ParamUnit::Time },
        { "LFO Rate", "LFO", 0.05, 20, 5, ParamUnit::Plain },
        { "Vibrato", "LFO", 0, 1, 0, ParamUnit::Percent },
        { "LFO Filter", "LFO", 0, 1, 0, ParamUnit::Percent },
        { "Velocity", "Output", 0, 1, 0.6, ParamUnit::Percent },
        { "Width", "Output", 0, 1, 0.4, ParamUnit::Percent },
        { "Volume", "Output", -24, 6, 0, ParamUnit::Db } };
}

inline float PolyBlep(double t, double dt) noexcept
{
    if (t < dt)
    {
        t /= dt;
        return float(t + t - t * t - 1.0);
    }

    if (t > 1.0 - dt)
    {
        t = (t - 1.0) / dt;
        return float(t * t + t + t + 1.0);
    }

    return 0.f;
}

inline float Osc(int wave, double phase, double dt) noexcept
{
    switch (wave)
    {
    case 0: return std::sin(float(2.0 * M_PI * phase));
    case 1: return 1.f - 4.f * std::abs(float(phase) - 0.5f);
    case 2: return float(2.0 * phase - 1.0) - PolyBlep(phase, dt);
    default:
    {
        double p2 { phase + 0.5 };
        p2 -= std::floor(p2);
        return (phase < 0.5 ? 1.f : -1.f) + PolyBlep(phase, dt) - PolyBlep(p2, dt);
    }
    }
}

/// Attack (linear), decay and release (exponential), sustain.
struct Envelope
{
    enum class Stage : uint8_t { Idle, Attack, Decay, Sustain, Release } stage { Stage::Idle };
    float level { 0.f };

    void start() noexcept { stage = Stage::Attack; }
    void release() noexcept { if (stage != Stage::Idle) stage = Stage::Release; }

    /// @param attackStep Level per sample; @param decay, @param release Per sample coefficients.
    float tick(float attackStep, float decay, float sustain, float release) noexcept
    {
        switch (stage)
        {
        case Stage::Attack:
            level += attackStep;
            if (level >= 1.f) { level = 1.f; stage = Stage::Decay; }
            break;
        case Stage::Decay:
            level = sustain + (level - sustain) * decay;
            if (std::abs(level - sustain) < 1e-4f) { level = sustain; stage = Stage::Sustain; }
            break;
        case Stage::Sustain:
            level = sustain;
            break;
        case Stage::Release:
            level *= release;
            if (level < 1e-4f) { level = 0.f; stage = Stage::Idle; }
            break;
        case Stage::Idle:
            break;
        }

        return level;
    }
};

struct Voice
{
    bool active { false };
    uint8_t key { 0 };
    float velocity { 0.f };
    uint64_t age { 0 };
    double phase1 { 0.0 }, phase2 { 0.0 };
    float fm { 0.f };     // The FM envelope: 1 at the start, decaying
    Envelope amp, filter;
    Svf svf;
    float panL { 1.f }, panR { 1.f };
    float steal { 1.f };  // Fades out a voice being taken for another note
    bool stolen { false };
    uint8_t nextKey { 0 }; float nextVelocity { 0.f };
};

class Synth final : public BuiltinInstrument
{
public:
    explicit Synth(int rate) : BuiltinInstrument(Table(), rate) {}

    Type type() const noexcept override { return Type::Synth; }
    std::string name() const override { return "Levels Synth"; }

protected:
    void process(const NoteEvent *events, int count, float *left, float *right, int frames) noexcept override
    {
        std::memset(left, 0, sizeof(float) * size_t(frames));
        std::memset(right, 0, sizeof(float) * size_t(frames));
        int done { 0 }, e { 0 };

        while (done < frames)
        {
            // The events due now, then up to the next one
            while (e < count && events[e].offset <= done)
                handle(events[e++]);

            const int until { e < count ? std::min(frames, std::max(events[e].offset, done + 1)) : frames };
            renderSpan(left + done, right + done, until - done);
            done = until;
        }

        while (e < count)
            handle(events[e++]);
    }

    void allNotesOff() noexcept override
    {
        for (Voice &v : m_voices)
        {
            v.amp.release();
            v.filter.release();
        }
    }

private:
    static constexpr int VoiceCount { 16 };

    void handle(const NoteEvent &e) noexcept
    {
        if (e.velocity == 0)
        {
            for (Voice &v : m_voices)
                if (v.active && v.key == e.key && v.amp.stage != Envelope::Stage::Release)
                {
                    v.amp.release();
                    v.filter.release();
                }

            return;
        }

        // The key's own voice, a free one, or the oldest (released ones first)
        Voice *pick { nullptr };

        for (Voice &v : m_voices)
            if (v.active && v.key == e.key)
                pick = &v;

        if (!pick)
            for (Voice &v : m_voices)
                if (!v.active)
                {
                    pick = &v;
                    break;
                }

        if (!pick)
        {
            for (Voice &v : m_voices)
            {
                const bool released { v.amp.stage == Envelope::Stage::Release };
                const bool pickReleased { pick && pick->amp.stage == Envelope::Stage::Release };

                if (!pick || (released && !pickReleased) || (released == pickReleased && v.age < pick->age))
                    pick = &v;
            }

            // Taken: it fades out quickly, then starts the new note
            pick->stolen = true;
            pick->nextKey = e.key;
            pick->nextVelocity = float(e.velocity) / 127.f;
            return;
        }

        start(*pick, e.key, float(e.velocity) / 127.f);
    }

    void start(Voice &v, uint8_t key, float velocity) noexcept
    {
        const bool retrigger { v.active && v.key == key };
        v.active = true;
        v.key = key;
        v.velocity = velocity;
        v.age = ++m_age;
        v.fm = 1.f;
        v.steal = 1.f;
        v.stolen = false;

        if (!retrigger)
        {
            v.phase1 = v.phase2 = 0.0;
            v.svf.reset();
            v.amp.level = 0.f;
            v.filter.level = 0.f;
        }

        v.amp.start();
        v.filter.start();

        // Spread across the stereo field by key
        const float pan { std::clamp((float(key) - 60.f) / 30.f, -1.f, 1.f) * value(Width) };
        v.panL = std::sqrt(0.5f * (1.f - pan)) * 1.41421356f;
        v.panR = std::sqrt(0.5f * (1.f + pan)) * 1.41421356f;
    }

    void renderSpan(float *left, float *right, int frames) noexcept
    {
        if (frames <= 0)
            return;

        const float rate { float(m_rate) };
        const auto coeff = [rate](float seconds){ return std::exp(-1.f / std::max(1.f, seconds * rate * 0.2f)); };

        // The parameters, once per span
        const int wave1 { int(value(Osc1Wave)) }, wave2 { int(value(Osc2Wave)) };
        const double ratio2 { std::pow(2.0, (double(value(Osc2Pitch)) + double(value(Osc2Detune)) / 100.0) / 12.0) };
        const float mix { value(OscMix) }, fmAmount { value(FmAmount) * 6.f }, noise { value(NoiseLevel) };
        const float fmDecay { coeff(SliderSeconds(value(FmDecay))) };
        const float cutoff { SliderHz(value(Cutoff)) }, res { value(Resonance) };
        const float filterEnv { value(FilterEnv) * 6.f }, keyTrack { value(KeyTrack) };
        const float fAttack { 1.f / std::max(1.f, SliderSeconds(value(FAttack)) * rate) };
        const float fDecay { coeff(SliderSeconds(value(FDecay))) }, fSustain { value(FSustain) };
        const float fRelease { coeff(SliderSeconds(value(FRelease))) };
        const float aAttack { 1.f / std::max(1.f, SliderSeconds(value(AAttack)) * rate) };
        const float aDecay { coeff(SliderSeconds(value(ADecay))) }, aSustain { value(ASustain) };
        const float aRelease { coeff(SliderSeconds(value(ARelease))) };
        // The modulation wheel adds vibrato (up to half a semitone more); the pitch bend wheel ±2 semitones
        const float lfoStep { value(LfoRate) / rate }, vibrato { (value(Vibrato) + modulation()) * 0.5f /* semitones */ };
        const double bend { std::pow(2.0, double(pitchBend()) * 2.0 / 12.0) };
        const float lfoFilter { value(LfoFilter) * 2.f }, velSens { value(VelocitySens) };
        const float gain { DbToGainLocal(value(Volume)) * 0.22f };
        const float stealStep { 1.f / (0.004f * rate) };

        for (int i0 = 0; i0 < frames; i0 += 16)
        {
            const int n { std::min(16, frames - i0) };

            // The LFO, per chunk of 16 samples (smooth enough for vibrato and sweeps)
            const float lfo { std::sin(float(2.0 * M_PI) * m_lfo) };
            m_lfo += lfoStep * float(n);
            m_lfo -= std::floor(m_lfo);
            const double vib { std::pow(2.0, double(lfo * vibrato) / 12.0) * bend };

            for (Voice &v : m_voices)
            {
                if (!v.active)
                    continue;

                const double freq { 440.0 * std::pow(2.0, (double(v.key) - 69.0) / 12.0) * vib };
                const double dt1 { freq / double(rate) }, dt2 { dt1 * ratio2 };
                const float velAmp { 1.f - velSens + velSens * v.velocity };

                // The filter: its envelope (scaled by velocity), key tracking and the LFO, in octaves
                const float octaves { filterEnv * v.filter.level * (0.5f + 0.5f * v.velocity) +
                                      keyTrack * (float(v.key) - 60.f) / 12.f + lfoFilter * lfo };
                v.svf.set(cutoff * std::exp2(octaves), res, rate);

                for (int i = i0; i < i0 + n; i++)
                {
                    const float envA { v.amp.tick(aAttack, aDecay, aSustain, aRelease) };
                    v.filter.tick(fAttack, fDecay, fSustain, fRelease);

                    const float o2 { Osc(wave2, v.phase2, dt2) };
                    double p1 { v.phase1 };

                    // Osc 2 modulates Osc 1's phase
                    if (fmAmount > 0.f)
                    {
                        p1 += double(fmAmount * v.fm * (0.4f + 0.6f * v.velocity) * std::sin(float(2.0 * M_PI * v.phase2)) * 0.159f);
                        p1 -= std::floor(p1);
                        v.fm *= fmDecay;
                    }

                    const float o1 { Osc(wave1, p1, dt1) };
                    float x { o1 * (1.f - mix) + o2 * mix };

                    if (noise > 0.f)
                        x += m_noise.next() * noise;

                    v.svf.tick(x);
                    float y { v.svf.low * envA * velAmp * gain * v.steal };

                    left[i] += y * v.panL;
                    right[i] += y * v.panR;

                    v.phase1 += dt1;
                    v.phase1 -= std::floor(v.phase1);
                    v.phase2 += dt2;
                    v.phase2 -= std::floor(v.phase2);

                    if (v.stolen)
                    {
                        v.steal -= stealStep;

                        if (v.steal <= 0.f)
                        {
                            v.active = false;
                            start(v, v.nextKey, v.nextVelocity);
                            v.phase1 = v.phase2 = 0.0;
                            v.svf.reset();
                            v.amp.level = v.filter.level = 0.f;
                        }
                    }
                    else if (v.amp.stage == Envelope::Stage::Idle)
                    {
                        v.active = false;
                        break;
                    }
                }
            }
        }
    }

    static float DbToGainLocal(float db) noexcept { return std::pow(10.f, db * 0.05f); }

    Voice m_voices[VoiceCount];
    uint64_t m_age { 0 };
    float m_lfo { 0.f };
    Noise m_noise;
};

}

std::shared_ptr<Instrument> MakeSynth(int sampleRate)
{
    return std::make_shared<Synth>(sampleRate);
}

}
