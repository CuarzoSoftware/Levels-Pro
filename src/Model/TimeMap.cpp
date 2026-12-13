#include <Model/TimeMap.h>
#include <algorithm>
#include <cmath>

namespace LV
{

static double FramesPerTick(int rate, double bpm) noexcept
{
    return double(rate) * 60.0 / (std::clamp(bpm, 5.0, 999.0) * double(Ppq));
}

void TimeMap::build(int sampleRate, double tempo, const std::vector<TempoChange> &tempos, int num, int den,
                    const std::vector<SignatureChange> &signatures) noexcept
{
    m_rate = std::max(1, sampleRate);
    m_tempo.clear();
    m_tempo.push_back({ 0.0, 0.0, FramesPerTick(m_rate, tempo) });

    for (const TempoChange &c : tempos)
    {
        const TempoSegment &last { m_tempo.back() };

        if (double(c.tick) <= last.tick)
        {
            // At the same tick: the later one wins
            if (double(c.tick) == last.tick && m_tempo.size() > 1)
                m_tempo.back().fpt = FramesPerTick(m_rate, c.bpm);

            continue;
        }

        m_tempo.push_back({ double(c.tick), last.frame + (double(c.tick) - last.tick) * last.fpt, FramesPerTick(m_rate, c.bpm) });
    }

    m_signatures.clear();
    m_signatures.push_back({ 0, 0, std::max(1, num), std::max(1, den) });

    for (const SignatureChange &c : signatures)
    {
        const SignatureSegment &last { m_signatures.back() };

        if (c.bar <= last.bar)
            continue;

        const int64_t barLength { Ppq * 4 * last.num / last.den };
        m_signatures.push_back({ c.bar, last.tick + (c.bar - last.bar) * barLength, std::max(1, c.num), std::max(1, c.den) });
    }
}

double TimeMap::frameAt(double tick) const noexcept
{
    // The segment it's in (before tick 0: the first one goes on backwards)
    auto it { std::upper_bound(m_tempo.begin(), m_tempo.end(), tick, [](double t, const TempoSegment &s){ return t < s.tick; }) };
    const TempoSegment &s { it == m_tempo.begin() ? m_tempo.front() : *(it - 1) };
    return s.frame + (tick - s.tick) * s.fpt;
}

double TimeMap::tickAt(double frame) const noexcept
{
    auto it { std::upper_bound(m_tempo.begin(), m_tempo.end(), frame, [](double f, const TempoSegment &s){ return f < s.frame; }) };
    const TempoSegment &s { it == m_tempo.begin() ? m_tempo.front() : *(it - 1) };
    return s.tick + (frame - s.frame) / s.fpt;
}

double TimeMap::framesPerTickAt(double tick) const noexcept
{
    auto it { std::upper_bound(m_tempo.begin(), m_tempo.end(), tick, [](double t, const TempoSegment &s){ return t < s.tick; }) };
    return (it == m_tempo.begin() ? m_tempo.front() : *(it - 1)).fpt;
}

double TimeMap::bpmAt(double tick) const noexcept
{
    return double(m_rate) * 60.0 / (framesPerTickAt(tick) * double(Ppq));
}

int64_t TimeMap::barTick(int64_t bar) const noexcept
{
    auto it { std::upper_bound(m_signatures.begin(), m_signatures.end(), bar, [](int64_t b, const SignatureSegment &s){ return b < s.bar; }) };
    const SignatureSegment &s { it == m_signatures.begin() ? m_signatures.front() : *(it - 1) };
    return s.tick + (bar - s.bar) * (Ppq * 4 * s.num / s.den);
}

int64_t TimeMap::barAt(double tick) const noexcept
{
    auto it { std::upper_bound(m_signatures.begin(), m_signatures.end(), tick, [](double t, const SignatureSegment &s){ return t < double(s.tick); }) };
    const SignatureSegment &s { it == m_signatures.begin() ? m_signatures.front() : *(it - 1) };
    const double length { double(Ppq * 4 * s.num / s.den) };
    return s.bar + int64_t(std::floor((tick - double(s.tick)) / length));
}

void TimeMap::signatureOf(int64_t bar, int &num, int &den) const noexcept
{
    auto it { std::upper_bound(m_signatures.begin(), m_signatures.end(), bar, [](int64_t b, const SignatureSegment &s){ return b < s.bar; }) };
    const SignatureSegment &s { it == m_signatures.begin() ? m_signatures.front() : *(it - 1) };
    num = s.num;
    den = s.den;
}

int64_t TimeMap::beatTicks(int64_t bar) const noexcept
{
    int num, den;
    signatureOf(bar, num, den);
    return Ppq * 4 / den;
}

int64_t TimeMap::barTicks(int64_t bar) const noexcept
{
    int num, den;
    signatureOf(bar, num, den);
    return Ppq * 4 * num / den;
}

TimeMap::Position TimeMap::positionAt(double tick) const noexcept
{
    Position p;
    const int64_t bar { barAt(tick) };
    signatureOf(bar, p.num, p.den);
    const double into { tick - double(barTick(bar)) }, beat { double(Ppq * 4 / p.den) };
    p.bar = bar + 1;
    p.beat = std::clamp(int(std::floor(into / beat)), 0, p.num - 1) + 1;
    p.ticks = into - double(p.beat - 1) * beat;
    return p;
}

}
