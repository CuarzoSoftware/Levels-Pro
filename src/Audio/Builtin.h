#ifndef LV_BUILTIN_H
#define LV_BUILTIN_H

// Shared by Levels Pro's own instruments (Synth.cpp, Drums.cpp, Instrument.cpp): not for the rest.

#include <Audio/Instrument.h>
#include <algorithm>
#include <cmath>
#include <memory>

namespace LV
{

/// How a built-in parameter's value reads, and how its slider maps to it.
enum class ParamUnit : uint8_t
{
    Plain,     ///< min … max as it is
    Percent,   ///< 0 … 1 shown as 0 … 100 %
    Hz,        ///< 0 … 1 slider, 20 Hz … 20 kHz (log)
    Time,      ///< 0 … 1 slider, 1 ms … 10 s (log)
    Semitones, ///< Stepped
    Cents,
    Db,
    Choice,    ///< Stepped, named by its list
    Octaves,
    Factor     ///< 0 … 1 slider, ×0.25 … ×4 (log)
};

struct BuiltinParam
{
    const char *name, *module;
    double min, max, def;
    ParamUnit unit { ParamUnit::Plain };
    std::vector<const char*> choices {};
};

/// Seconds from a Time slider (1 ms … 10 s, log).
inline float SliderSeconds(float v) noexcept { return 0.001f * std::pow(10000.f, std::clamp(v, 0.f, 1.f)); }
/// Hz from an Hz slider (20 Hz … 20 kHz, log).
inline float SliderHz(float v) noexcept { return 20.f * std::pow(1000.f, std::clamp(v, 0.f, 1.f)); }
/// ×0.25 … ×4 from a Factor slider.
inline float SliderFactor(float v) noexcept { return 0.25f * std::pow(16.f, std::clamp(v, 0.f, 1.f)); }

/**
 * @brief A built-in instrument's parameters: values written by the main thread, read by the
 *        rendering one (atomics), and saved as "name=value" lines.
 */
class BuiltinInstrument : public Instrument
{
public:
    explicit BuiltinInstrument(std::vector<BuiltinParam> table, int sampleRate);

    const std::vector<PluginParam> &params() const noexcept override { return m_params; }
    double paramValue(size_t index) const noexcept override;
    std::string paramText(size_t index, double value) const override;
    void setParam(size_t index, double value) noexcept override;
    void automateParam(size_t index, uint32_t, void *, double value) noexcept override { setParam(index, value); }
    std::vector<uint8_t> saveState() const override;
    bool loadState(const std::vector<uint8_t> &state) override;

    /// The index of the parameter named so, or -1.
    int paramIndex(const char *name) const noexcept;
    ParamUnit paramUnit(size_t index) const noexcept { return m_table[index].unit; }

protected:
    /// For the rendering thread.
    float value(size_t index) const noexcept { return m_values[index].load(std::memory_order_relaxed); }

    const int m_rate;

private:
    std::vector<BuiltinParam> m_table;
    std::vector<PluginParam> m_params;
    std::unique_ptr<std::atomic<float>[]> m_values;
};

std::shared_ptr<Instrument> MakeSynth(int sampleRate);
std::shared_ptr<Instrument> MakeDrums(int sampleRate);

/* -------------------------------------------- DSP --------------------------------------------- */

/// A state variable filter (Zavalishin's topology preserving one): low, band and high pass at once.
struct Svf
{
    float a1 { 0.f }, a2 { 0.f }, a3 { 0.f }, k { 2.f };
    float ic1 { 0.f }, ic2 { 0.f };
    float low { 0.f }, band { 0.f }, high { 0.f };

    /// @param res 0 … 1 (just under self oscillation at 1).
    void set(float hz, float res, float rate) noexcept
    {
        const float g { std::tan(float(M_PI) * std::clamp(hz, 10.f, rate * 0.45f) / rate) };
        k = 2.f - 1.96f * std::clamp(res, 0.f, 1.f);
        a1 = 1.f / (1.f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    void tick(float x) noexcept
    {
        const float v3 { x - ic2 };
        const float v1 { a1 * ic1 + a2 * v3 };
        const float v2 { ic2 + a2 * ic1 + a3 * v3 };
        ic1 = 2.f * v1 - ic1;
        ic2 = 2.f * v2 - ic2;
        low = v2;
        band = v1;
        high = x - k * v1 - v2;
    }

    void reset() noexcept { ic1 = ic2 = 0.f; }
};

/// White noise, cheap (xorshift).
struct Noise
{
    uint32_t state { 0x9E3779B9u };
    float next() noexcept
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return float(int32_t(state)) * (1.f / 2147483648.f);
    }
};

}

#endif
