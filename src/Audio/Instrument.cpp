#include <Audio/Builtin.h>
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <sstream>

namespace LV
{

/* ------------------------------------------ Instrument ----------------------------------------- */

Instrument::Instrument() noexcept
{
    for (uint32_t i = 0; i < QueueSize; i++)
        m_cells[i].seq.store(i, std::memory_order_relaxed);
}

void Instrument::liveNote(uint8_t key, uint8_t velocity) noexcept
{
    if (key > 127)
        return;

    uint32_t pos { m_enqueue.load(std::memory_order_relaxed) };

    for (;;)
    {
        Cell &cell { m_cells[pos % QueueSize] };
        const uint32_t seq { cell.seq.load(std::memory_order_acquire) };
        const int32_t diff { int32_t(seq - pos) };

        if (diff == 0)
        {
            if (m_enqueue.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed))
            {
                cell.event = { 0, key, std::min<uint8_t>(velocity, 127) };
                cell.seq.store(pos + 1, std::memory_order_release);
                return;
            }
        }
        else if (diff < 0)
            return; // Full: the note is lost (hundreds waiting means nothing is rendering)
        else
            pos = m_enqueue.load(std::memory_order_relaxed);
    }
}

void Instrument::render(const NoteEvent *events, int count, float *left, float *right, int frames) noexcept
{
    if (m_panic.exchange(false, std::memory_order_acq_rel))
    {
        allNotesOff();
        regionKeys.reset();
        m_releaseRegion = false;
    }

    int n { 0 };

    // The notes the regions held, released first
    if (m_releaseRegion)
    {
        m_releaseRegion = false;

        for (int key = 0; key < 128 && n < 128; key++)
            if (regionKeys.test(size_t(key)))
                m_merged[n++] = { 0, uint8_t(key), 0 };

        regionKeys.reset();
    }

    // The live notes, at the start of the block
    for (; n < 384; )
    {
        const uint32_t pos { m_dequeue.load(std::memory_order_relaxed) };
        Cell &cell { m_cells[pos % QueueSize] };

        if (cell.seq.load(std::memory_order_acquire) != pos + 1)
            break;

        m_merged[n++] = cell.event;
        cell.seq.store(pos + QueueSize, std::memory_order_release);
        m_dequeue.store(pos + 1, std::memory_order_relaxed);
    }

    // Then the block's (sorted already, and none before the live ones' offset 0)
    for (int i = 0; i < count && n < int(std::size(m_merged)); i++)
        m_merged[n++] = events[i];

    process(m_merged, n, left, right, std::min(frames, MaxBlock));
}

/* -------------------------------------- BuiltinInstrument -------------------------------------- */

BuiltinInstrument::BuiltinInstrument(std::vector<BuiltinParam> table, int sampleRate) :
    m_rate(sampleRate),
    m_table(std::move(table)),
    m_values(std::make_unique<std::atomic<float>[]>(m_table.size()))
{
    for (size_t i = 0; i < m_table.size(); i++)
    {
        const BuiltinParam &b { m_table[i] };
        PluginParam p;
        p.id = uint32_t(i);
        p.name = b.name;
        p.module = b.module;
        p.min = b.min;
        p.max = b.max;
        p.def = b.def;
        p.stepped = b.unit == ParamUnit::Choice || b.unit == ParamUnit::Semitones;
        m_params.push_back(std::move(p));
        m_values[i].store(float(b.def), std::memory_order_relaxed);
    }
}

double BuiltinInstrument::paramValue(size_t index) const noexcept
{
    return index < m_table.size() ? double(m_values[index].load(std::memory_order_relaxed)) : 0.0;
}

std::string BuiltinInstrument::paramText(size_t index, double v) const
{
    if (index >= m_table.size())
        return {};

    const BuiltinParam &b { m_table[index] };
    char buf[48];

    switch (b.unit)
    {
    case ParamUnit::Percent:
        snprintf(buf, sizeof(buf), "%.0f %%", v * 100.0);
        break;
    case ParamUnit::Hz:
    {
        const double hz { SliderHz(float(v)) };
        hz >= 1000.0 ? snprintf(buf, sizeof(buf), "%.2f kHz", hz / 1000.0) : snprintf(buf, sizeof(buf), "%.0f Hz", hz);
        break;
    }
    case ParamUnit::Time:
    {
        const double s { SliderSeconds(float(v)) };
        s >= 1.0 ? snprintf(buf, sizeof(buf), "%.2f s", s) : snprintf(buf, sizeof(buf), "%.0f ms", s * 1000.0);
        break;
    }
    case ParamUnit::Semitones:
        snprintf(buf, sizeof(buf), "%+d st", int(std::lround(v)));
        break;
    case ParamUnit::Cents:
        snprintf(buf, sizeof(buf), "%+.0f ct", v);
        break;
    case ParamUnit::Db:
        snprintf(buf, sizeof(buf), "%+.1f dB", v);
        break;
    case ParamUnit::Choice:
    {
        const size_t c { size_t(std::clamp<long>(std::lround(v), 0, long(b.choices.size()) - 1)) };
        return b.choices.empty() ? std::string() : b.choices[c];
    }
    case ParamUnit::Octaves:
        snprintf(buf, sizeof(buf), "%+.1f oct", v);
        break;
    case ParamUnit::Factor:
        snprintf(buf, sizeof(buf), "×%.2f", double(SliderFactor(float(v))));
        break;
    case ParamUnit::Plain:
        snprintf(buf, sizeof(buf), "%.2f", v);
        break;
    }

    return buf;
}

void BuiltinInstrument::setParam(size_t index, double value) noexcept
{
    if (index >= m_table.size())
        return;

    const BuiltinParam &b { m_table[index] };
    value = std::clamp(value, b.min, b.max);

    if (b.unit == ParamUnit::Choice || b.unit == ParamUnit::Semitones)
        value = std::round(value);

    m_values[index].store(float(value), std::memory_order_relaxed);
}

int BuiltinInstrument::paramIndex(const char *name) const noexcept
{
    for (size_t i = 0; i < m_table.size(); i++)
        if (strcmp(m_table[i].name, name) == 0)
            return int(i);

    return -1;
}

std::vector<uint8_t> BuiltinInstrument::saveState() const
{
    std::string text;

    for (size_t i = 0; i < m_table.size(); i++)
    {
        char buf[32];
        snprintf(buf, sizeof(buf), "%.6g", paramValue(i));
        text += std::string(m_table[i].name) + "=" + buf + "\n";
    }

    return { text.begin(), text.end() };
}

bool BuiltinInstrument::loadState(const std::vector<uint8_t> &state)
{
    std::istringstream in(std::string(state.begin(), state.end()));
    std::string line;
    bool any { false };

    while (std::getline(in, line))
    {
        const size_t eq { line.find('=') };

        if (eq == std::string::npos)
            continue;

        if (const int i { paramIndex(line.substr(0, eq).c_str()) }; i >= 0)
        {
            setParam(size_t(i), atof(line.c_str() + eq + 1));
            any = true;
        }
    }

    return any;
}

/* -------------------------------------------- Patches ------------------------------------------ */

const std::vector<Patch> &BuiltinPatches()
{
    using T = Instrument::Type;

    // Values in the units the parameters show: seconds, Hz, 0 … 1 for percentages
    static const std::vector<Patch> patches {
        { "Electric Piano", "Keyboards", T::Synth, {
            { "Osc 1 Wave", 0 }, { "Osc 2 Wave", 0 }, { "Osc Mix", 0.0 }, { "FM Amount", 0.32 }, { "FM Decay", 0.9 },
            { "Cutoff", 9000 }, { "Attack", 0.002 }, { "Decay", 2.6 }, { "Sustain", 0.0 }, { "Release", 0.35 },
            { "Velocity", 0.85 }, { "Width", 0.35 } } },
        { "Bell Piano", "Keyboards", T::Synth, {
            { "Osc 1 Wave", 0 }, { "Osc 2 Wave", 0 }, { "Osc 2 Pitch", 19 }, { "Osc Mix", 0.0 }, { "FM Amount", 0.45 },
            { "FM Decay", 1.6 }, { "Cutoff", 12000 }, { "Attack", 0.001 }, { "Decay", 3.5 }, { "Sustain", 0.0 },
            { "Release", 1.0 }, { "Velocity", 0.7 }, { "Width", 0.5 } } },
        { "Drawbar Organ", "Keyboards", T::Synth, {
            { "Osc 1 Wave", 0 }, { "Osc 2 Wave", 0 }, { "Osc 2 Pitch", 12 }, { "Osc Mix", 0.42 }, { "Cutoff", 14000 },
            { "Attack", 0.004 }, { "Decay", 0.1 }, { "Sustain", 1.0 }, { "Release", 0.06 }, { "LFO Rate", 6.2 },
            { "Vibrato", 0.12 }, { "Velocity", 0.15 }, { "Width", 0.3 } } },
        { "Classic Lead", "Synthesizer", T::Synth, {
            { "Osc 1 Wave", 2 }, { "Osc 2 Wave", 3 }, { "Osc 2 Detune", 7 }, { "Osc Mix", 0.4 }, { "Cutoff", 2400 },
            { "Resonance", 0.3 }, { "Filter Env", 0.35 }, { "Filter Decay", 0.3 }, { "Filter Sustain", 0.4 },
            { "Attack", 0.004 }, { "Decay", 0.25 }, { "Sustain", 0.8 }, { "Release", 0.2 }, { "LFO Rate", 5.5 },
            { "Vibrato", 0.08 } } },
        { "Soft Lead", "Synthesizer", T::Synth, {
            { "Osc 1 Wave", 1 }, { "Osc 2 Wave", 0 }, { "Osc 2 Pitch", 12 }, { "Osc Mix", 0.3 }, { "Cutoff", 5000 },
            { "Attack", 0.02 }, { "Decay", 0.3 }, { "Sustain", 0.85 }, { "Release", 0.35 }, { "LFO Rate", 5.0 },
            { "Vibrato", 0.1 } } },
        { "Sub Bass", "Bass", T::Synth, {
            { "Osc 1 Wave", 0 }, { "Osc 2 Wave", 1 }, { "Osc 2 Pitch", 12 }, { "Osc Mix", 0.2 }, { "Cutoff", 1500 },
            { "Attack", 0.003 }, { "Decay", 0.3 }, { "Sustain", 0.9 }, { "Release", 0.08 }, { "Width", 0.0 },
            { "Velocity", 0.4 } } },
        { "Acid Bass", "Bass", T::Synth, {
            { "Osc 1 Wave", 2 }, { "Osc Mix", 0.0 }, { "Cutoff", 280 }, { "Resonance", 0.78 }, { "Filter Env", 0.6 },
            { "Filter Decay", 0.18 }, { "Filter Sustain", 0.0 }, { "Attack", 0.002 }, { "Decay", 0.3 },
            { "Sustain", 0.9 }, { "Release", 0.05 }, { "Width", 0.0 } } },
        { "Synth Bass", "Bass", T::Synth, {
            { "Osc 1 Wave", 3 }, { "Osc 2 Wave", 2 }, { "Osc 2 Pitch", -12 }, { "Osc Mix", 0.5 }, { "Cutoff", 650 },
            { "Resonance", 0.3 }, { "Filter Env", 0.45 }, { "Filter Decay", 0.25 }, { "Filter Sustain", 0.2 },
            { "Attack", 0.002 }, { "Decay", 0.4 }, { "Sustain", 0.8 }, { "Release", 0.08 }, { "Width", 0.0 } } },
        { "Warm Pad", "Pads", T::Synth, {
            { "Osc 1 Wave", 2 }, { "Osc 2 Wave", 2 }, { "Osc 2 Detune", 12 }, { "Osc Mix", 0.5 }, { "Cutoff", 1700 },
            { "Resonance", 0.1 }, { "Filter Env", 0.2 }, { "Filter Attack", 1.2 }, { "Filter Decay", 2.0 },
            { "Filter Sustain", 0.6 }, { "Attack", 0.8 }, { "Decay", 1.0 }, { "Sustain", 0.85 }, { "Release", 1.6 },
            { "LFO Rate", 0.3 }, { "LFO Filter", 0.15 }, { "Width", 0.85 }, { "Velocity", 0.3 } } },
        { "String Pad", "Pads", T::Synth, {
            { "Osc 1 Wave", 2 }, { "Osc 2 Wave", 2 }, { "Osc 2 Detune", -9 }, { "Osc Mix", 0.5 }, { "Cutoff", 4200 },
            { "Attack", 0.35 }, { "Decay", 0.6 }, { "Sustain", 0.9 }, { "Release", 1.0 }, { "LFO Rate", 5.2 },
            { "Vibrato", 0.05 }, { "Width", 0.7 } } },
        { "Pluck", "Plucked", T::Synth, {
            { "Osc 1 Wave", 2 }, { "Osc 2 Wave", 3 }, { "Osc Mix", 0.35 }, { "Cutoff", 900 }, { "Resonance", 0.25 },
            { "Filter Env", 0.55 }, { "Filter Decay", 0.15 }, { "Filter Sustain", 0.0 }, { "Attack", 0.001 },
            { "Decay", 0.5 }, { "Sustain", 0.0 }, { "Release", 0.3 }, { "Width", 0.5 } } },
        { "Mallets", "Plucked", T::Synth, {
            { "Osc 1 Wave", 0 }, { "Osc 2 Wave", 0 }, { "Osc 2 Pitch", 24 }, { "Osc Mix", 0.0 }, { "FM Amount", 0.25 },
            { "FM Decay", 0.15 }, { "Attack", 0.001 }, { "Decay", 0.6 }, { "Sustain", 0.0 }, { "Release", 0.5 },
            { "Width", 0.5 } } },
        { "Electronic Kit", "Drum Kit", T::Drums, {} },
        { "Tight Kit", "Drum Kit", T::Drums, { { "Decay", 0.6 }, { "Tune", 2 } } },
        { "Deep Kit", "Drum Kit", T::Drums, { { "Decay", 1.6 }, { "Tune", -3 }, { "Kick Pitch", 0.6 } } } };

    return patches;
}

const Patch *FindPatch(const std::string &name) noexcept
{
    for (const Patch &p : BuiltinPatches())
        if (p.name == name)
            return &p;

    return nullptr;
}

void ApplyPatch(Instrument &instrument, const Patch &patch)
{
    auto *b { dynamic_cast<BuiltinInstrument*>(&instrument) };

    if (!b)
        return;

    for (size_t i = 0; i < b->params().size(); i++)
        b->setParam(i, b->params()[i].def);

    for (const auto &[name, value] : patch.values)
    {
        const int i { b->paramIndex(name) };

        if (i < 0)
            continue;

        // From the units the patch is written in to the slider's
        double v { value };

        switch (b->paramUnit(size_t(i)))
        {
        case ParamUnit::Time:   v = std::log10(std::max(value, 0.001) / 0.001) / 4.0; break;
        case ParamUnit::Hz:     v = std::log10(std::max(value, 20.0) / 20.0) / 3.0; break;
        case ParamUnit::Factor: v = std::log(std::max(value, 0.25) / 0.25) / std::log(16.0); break;
        default: break;
        }

        b->setParam(size_t(i), v);
    }
}

std::shared_ptr<Instrument> CreateBuiltin(Instrument::Type type, int sampleRate, const Patch *patch)
{
    auto instrument { type == Instrument::Type::Drums ? MakeDrums(sampleRate) : MakeSynth(sampleRate) };

    if (patch && patch->type == type)
        ApplyPatch(*instrument, *patch);

    return instrument;
}

/* ---------------------------------------- CLAP instrument -------------------------------------- */

namespace
{

class ClapInstrument final : public Instrument
{
public:
    explicit ClapInstrument(std::shared_ptr<PluginInstance> plugin) : m_plugin(std::move(plugin)) {}

    Type type() const noexcept override { return Type::Clap; }
    std::string name() const override { return m_plugin->name(); }
    const std::vector<PluginParam> &params() const noexcept override { return m_plugin->params(); }
    uint32_t paramsGeneration() const noexcept override { return m_plugin->paramsGeneration(); }
    double paramValue(size_t i) const noexcept override { return m_plugin->paramValue(i); }
    std::string paramText(size_t i, double v) const override { return m_plugin->paramText(i, v); }
    void setParam(size_t i, double v) noexcept override { m_plugin->setParam(i, v); }
    void automateParam(size_t i, uint32_t id, void *cookie, double v) noexcept override { m_plugin->automateParam(i, id, cookie, v); }
    void takeEdits(std::vector<Edit> &out) override { m_plugin->takeEdits(out); }
    bool takeStateChanged() noexcept override { return m_plugin->takeStateChanged(); }
    std::vector<uint8_t> saveState() const override { return m_plugin->saveState(); }
    bool loadState(const std::vector<uint8_t> &state) override { return m_plugin->loadState(state); }
    bool idle() override { return m_plugin->idle(); }
    uint32_t latency() const noexcept override { return m_plugin->latency(); }
    std::shared_ptr<PluginInstance> plugin() const noexcept override { return m_plugin; }
    size_t outputPorts() const noexcept override { return std::max<size_t>(m_plugin->outputPorts(), 1); }
    std::string outputName(size_t port) const override { return port < m_plugin->outputPorts() ? m_plugin->outputName(port) : Instrument::outputName(port); }
    const float *output(size_t port, int channel) const noexcept override { return m_plugin->output(port, channel); }

protected:
    void process(const NoteEvent *events, int count, float *left, float *right, int frames) noexcept override
    {
        // Every key it holds stopped first, if asked
        int n { 0 };

        if (m_allOff)
        {
            m_allOff = false;

            for (int key = 0; key < 128; key++)
                if (m_held.test(size_t(key)))
                    m_events[n++] = { 0, uint8_t(key), 0 };

            m_held.reset();
        }

        for (int i = 0; i < count && n < int(std::size(m_events)); i++)
        {
            m_events[n++] = events[i];
            m_held.set(events[i].key, events[i].velocity > 0);
        }

        // The wheels, as MIDI, when they moved
        uint8_t midi[2][3];
        int midiCount { 0 };

        if (const float bend { pitchBend() }; bend != m_sentBend)
        {
            m_sentBend = bend;
            const int value { std::clamp(int(std::lround(8192.f + bend * 8192.f)), 0, 16383) };
            midi[midiCount][0] = 0xE0;
            midi[midiCount][1] = uint8_t(value & 0x7F);
            midi[midiCount++][2] = uint8_t(value >> 7);
        }

        if (const float mod { modulation() }; mod != m_sentMod)
        {
            m_sentMod = mod;
            midi[midiCount][0] = 0xB0;
            midi[midiCount][1] = 1;
            midi[midiCount++][2] = uint8_t(std::lround(mod * 127.f));
        }

        std::memset(left, 0, sizeof(float) * size_t(frames));
        std::memset(right, 0, sizeof(float) * size_t(frames));
        m_plugin->process(left, right, frames, m_events, n, midi, midiCount);
    }

    void allNotesOff() noexcept override { m_allOff = true; }

private:
    std::shared_ptr<PluginInstance> m_plugin;
    float m_sentBend { 0.f }, m_sentMod { 0.f }; // Rendering thread: what the plug-in was told
    std::bitset<128> m_held;
    bool m_allOff { false };
    NoteEvent m_events[640];
};

}

std::shared_ptr<Instrument> CreateClapInstrument(const std::string &path, const std::string &id, int sampleRate, std::string &error)
{
    auto plugin { PluginInstance::Create(path, id, sampleRate, error) };

    if (!plugin)
        return nullptr;

    if (!plugin->takesNotes())
    {
        error = "It doesn't take notes: it isn't an instrument";
        return nullptr;
    }

    return std::make_shared<ClapInstrument>(std::move(plugin));
}

}
