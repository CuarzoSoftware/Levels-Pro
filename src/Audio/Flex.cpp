#include <Audio/Flex.h>
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstring>
#include <numeric>

using namespace LV;

namespace
{

using cfloat = std::complex<float>;
constexpr double Pi { 3.14159265358979323846 };

bool Cancelled(const std::atomic<bool> *cancel) noexcept
{
    return cancel && cancel->load(std::memory_order_relaxed);
}

/* ---------------------------------------------- FFT --------------------------------------------- */

/// An in-place radix-2 complex FFT of a fixed size (a power of two).
class Fft
{
public:
    explicit Fft(int n) : m_n(n), m_rev(static_cast<size_t>(n)), m_tw(size_t(n / 2))
    {
        int bits { 0 };

        while ((1 << bits) < n)
            bits++;

        for (int i = 0; i < n; i++)
        {
            int r { 0 };

            for (int b = 0; b < bits; b++)
                r |= ((i >> b) & 1) << (bits - 1 - b);

            m_rev[size_t(i)] = r;
        }

        for (int i = 0; i < n / 2; i++)
            m_tw[size_t(i)] = std::polar(1.f, float(-2.0 * Pi * i / n));
    }

    int size() const noexcept { return m_n; }

    void run(cfloat *x, bool inverse) const noexcept
    {
        for (int i = 0; i < m_n; i++)
            if (const int r { m_rev[size_t(i)] }; r > i)
                std::swap(x[i], x[r]);

        for (int len = 2; len <= m_n; len <<= 1)
        {
            const int half { len >> 1 }, step { m_n / len };

            for (int i = 0; i < m_n; i += len)
                for (int j = 0; j < half; j++)
                {
                    cfloat w { m_tw[size_t(j * step)] };

                    if (inverse)
                        w = std::conj(w);

                    const cfloat u { x[i + j] }, v { x[i + j + half] * w };
                    x[i + j] = u + v;
                    x[i + j + half] = u - v;
                }
        }

        if (inverse)
        {
            const float k { 1.f / float(m_n) };

            for (int i = 0; i < m_n; i++)
                x[i] *= k;
        }
    }

private:
    int m_n;
    std::vector<int> m_rev;
    std::vector<cfloat> m_tw;
};

int Pow2Near(double frames) noexcept
{
    int n { 64 };

    while (n * 1.5 < frames)
        n <<= 1;

    return n;
}

/// The periodic Hann window (its copies @p n / 2 apart add up to 1).
std::vector<float> Hann(int n)
{
    std::vector<float> w(static_cast<size_t>(n));

    for (int i = 0; i < n; i++)
        w[size_t(i)] = float(0.5 - 0.5 * std::cos(2.0 * Pi * i / n));

    return w;
}

std::vector<float> Mono(const Source &s)
{
    std::vector<float> m(size_t(std::max<int64_t>(0, s.frames)));

    if (s.channels < 2)
    {
        std::memcpy(m.data(), s.channel(0), sizeof(float) * m.size());
        return m;
    }

    const float *l { s.channel(0) }, *r { s.channel(1) };

    for (size_t i = 0; i < m.size(); i++)
        m[i] = 0.5f * (l[i] + r[i]);

    return m;
}

inline float At(const float *d, int64_t n, int64_t i) noexcept
{
    return i >= 0 && i < n ? d[i] : 0.f;
}

/// A sample between samples (Catmull-Rom).
inline float Sample(const float *d, int64_t n, double pos) noexcept
{
    const double f { std::floor(pos) };
    const int64_t i { int64_t(f) };

    if (i < -2 || i > n + 1)
        return 0.f;

    const float t { float(pos - f) };
    const float y0 { At(d, n, i - 1) }, y1 { At(d, n, i) }, y2 { At(d, n, i + 1) }, y3 { At(d, n, i + 2) };
    const float a { -0.5f * y0 + 1.5f * y1 - 1.5f * y2 + 0.5f * y3 };
    const float b { y0 - 2.5f * y1 + 2.f * y2 - 0.5f * y3 };
    const float c { -0.5f * y0 + 0.5f * y2 };
    return ((a * t + b) * t + c) * t + y1;
}

float Median(std::vector<float> v)
{
    if (v.empty())
        return 0.f;

    const size_t mid { v.size() / 2 };
    std::nth_element(v.begin(), v.begin() + long(mid), v.end());
    return v[mid];
}

float FreqToMidi(double f) noexcept
{
    return float(69.0 + 12.0 * std::log2(f / 440.0));
}

}

/* --------------------------------------------- Warp -------------------------------------------- */

Warp::Warp(std::vector<WarpPoint> points)
{
    std::sort(points.begin(), points.end(), [](const WarpPoint &a, const WarpPoint &b){ return a.o < b.o; });

    for (const WarpPoint &p : points)
    {
        // Both coordinates rise: a point that would play the audio backwards is left out
        if (!m_points.empty() && (p.o <= m_points.back().o || p.s <= m_points.back().s))
            continue;

        m_points.push_back(p);
    }
}

double Warp::src(double o) const noexcept
{
    if (m_points.empty())
        return o;

    if (o <= m_points.front().o)
        return m_points.front().s + (o - m_points.front().o);

    if (o >= m_points.back().o)
        return m_points.back().s + (o - m_points.back().o);

    const auto it { std::upper_bound(m_points.begin(), m_points.end(), o, [](double v, const WarpPoint &p){ return v < p.o; }) };
    const WarpPoint &b { *it }, &a { *(it - 1) };
    return a.s + (o - a.o) * (b.s - a.s) / (b.o - a.o);
}

double Warp::dst(double s) const noexcept
{
    if (m_points.empty())
        return s;

    if (s <= m_points.front().s)
        return m_points.front().o + (s - m_points.front().s);

    if (s >= m_points.back().s)
        return m_points.back().o + (s - m_points.back().s);

    const auto it { std::upper_bound(m_points.begin(), m_points.end(), s, [](double v, const WarpPoint &p){ return v < p.s; }) };
    const WarpPoint &b { *it }, &a { *(it - 1) };
    return a.o + (s - a.s) * (b.o - a.o) / (b.s - a.s);
}

double Warp::ratio(double o) const noexcept
{
    if (m_points.size() < 2 || o < m_points.front().o || o >= m_points.back().o)
        return 1.0;

    const auto it { std::upper_bound(m_points.begin(), m_points.end(), o, [](double v, const WarpPoint &p){ return v < p.o; }) };
    const WarpPoint &b { *it }, &a { *(it - 1) };
    return (b.o - a.o) / (b.s - a.s);
}

bool Warp::identity() const noexcept
{
    return std::all_of(m_points.begin(), m_points.end(), [](const WarpPoint &p){ return std::abs(p.o - p.s) < 0.5; });
}

/* ------------------------------------------ Transients ----------------------------------------- */

std::vector<Transient> LV::DetectTransients(const Source &source, const std::atomic<bool> *cancel)
{
    std::vector<Transient> out;

    if (source.frames <= 0 || source.sampleRate <= 0)
        return out;

    const std::vector<float> mono { Mono(source) };
    const int64_t n { int64_t(mono.size()) };
    const int rate { source.sampleRate };
    const int N { rate > 60000 ? 2048 : 1024 }, H { N / 4 }, bins { N / 2 + 1 };
    const Fft fft { N };
    const std::vector<float> win { Hann(N) };
    const int64_t count { n / H + 1 };

    std::vector<float> flux(size_t(count), 0.f), energy(size_t(count), 0.f);
    std::vector<float> prev(size_t(bins), 0.f), mag(static_cast<size_t>(bins));
    std::vector<cfloat> buf(static_cast<size_t>(N));

    for (int64_t f = 0; f < count; f++)
    {
        if ((f & 255) == 0 && Cancelled(cancel))
            return {};

        const int64_t start { f * H - N / 2 };
        float e { 0.f };

        for (int i = 0; i < N; i++)
        {
            const float x { At(mono.data(), n, start + i) };
            e += x * x;
            buf[size_t(i)] = { x * win[size_t(i)], 0.f };
        }

        fft.run(buf.data(), false);
        float sum { 0.f };

        for (int b = 0; b < bins; b++)
        {
            // Log-compressed magnitudes: quiet attacks count, not only loud ones
            mag[size_t(b)] = std::log1p(100.f * std::abs(buf[size_t(b)]));
            sum += std::max(0.f, mag[size_t(b)] - prev[size_t(b)]);
        }

        std::swap(prev, mag);
        flux[size_t(f)] = sum;
        energy[size_t(f)] = e / float(N);
    }

    // Peaks of the flux over its local median
    constexpr int MedianSpan { 10 }, PeakSpan { 3 };
    std::vector<std::pair<int64_t, float>> peaks;

    for (int64_t f = 1; f + 1 < count; f++)
    {
        bool peak { true };

        for (int64_t k = std::max<int64_t>(0, f - PeakSpan); k <= std::min(count - 1, f + PeakSpan) && peak; k++)
            if (k != f && (flux[size_t(k)] > flux[size_t(f)] || (flux[size_t(k)] == flux[size_t(f)] && k < f)))
                peak = false;

        // Silence has no attacks
        if (!peak || energy[size_t(f)] < 1e-7f)
            continue;

        std::vector<float> around;

        for (int64_t k = std::max<int64_t>(0, f - MedianSpan); k <= std::min(count - 1, f + MedianSpan); k++)
            around.push_back(flux[size_t(k)]);

        const float v { flux[size_t(f)] - Median(std::move(around)) };

        if (v > 0.f)
            peaks.emplace_back(f, v);
    }

    if (peaks.empty())
        return out;

    // Strengths relative to the strongest (not one outlier: the 98th percentile)
    std::vector<float> values;

    for (const auto &p : peaks)
        values.push_back(p.second);

    std::sort(values.begin(), values.end());
    const float ref { std::max(1e-6f, values[size_t(double(values.size() - 1) * 0.98)]) };
    const int64_t minGap { int64_t(rate) * 30 / 1000 };

    for (const auto &[f, v] : peaks)
    {
        const float strength { std::min(1.f, v / ref) };

        if (strength < ComplexThreshold)
            continue;

        // Where the attack starts: the steepest rise of the energy in 64 frame blocks around it
        constexpr int Block { 64 };
        const int64_t c { f * H };
        const int64_t a0 { std::max<int64_t>(0, c - N) }, a1 { std::min(n, c + N / 2) };
        const int blocks { int((a1 - a0) / Block) };
        int64_t frame { c };

        if (blocks > 3)
        {
            std::vector<float> rms(static_cast<size_t>(blocks));

            for (int b = 0; b < blocks; b++)
            {
                float e { 0.f };

                for (int i = 0; i < Block; i++)
                    e += mono[size_t(a0 + b * Block + i)] * mono[size_t(a0 + b * Block + i)];

                rms[size_t(b)] = std::sqrt(e / Block);
            }

            float best { -1.f };

            for (int b = 2; b < blocks; b++)
                if (const float rise { rms[size_t(b)] - rms[size_t(b - 2)] }; rise > best)
                {
                    best = rise;
                    frame = a0 + int64_t(b - 1) * Block;
                }
        }

        frame = std::clamp<int64_t>(frame, 0, n - 1);

        if (!out.empty() && frame - out.back().frame < minGap)
        {
            if (strength > out.back().strength)
                out.back() = { std::max(frame, out.back().frame), strength };

            continue;
        }

        out.push_back({ frame, strength });
    }

    return out;
}

/* --------------------------------------------- Pitch -------------------------------------------- */

float PitchTrack::at(double f) const noexcept
{
    if (pitch.empty() || hop <= 0)
        return 0.f;

    const double h { f / hop };
    const int64_t i { int64_t(std::floor(h)) };

    if (i < 0 || i >= int64_t(pitch.size()))
        return 0.f;

    const float a { pitch[size_t(i)] };
    const float b { i + 1 < int64_t(pitch.size()) ? pitch[size_t(i + 1)] : a };

    if (a <= 0.f || b <= 0.f)
        return h - double(i) < 0.5 ? a : b;

    return a + float(h - double(i)) * (b - a);
}

PitchTrack LV::TrackPitch(const Source &source, const std::atomic<bool> *cancel)
{
    PitchTrack out;

    if (source.frames <= 0 || source.sampleRate <= 0)
        return out;

    const int rate { source.sampleRate };
    const std::vector<float> mono { Mono(source) };

    // Down to about 8 kHz (a low pass first): enough for voices and instruments' fundamentals
    const int D { std::max(1, rate / 8000) };
    const double r { double(rate) / D };
    std::vector<float> x;

    if (D == 1)
        x = mono;
    else
    {
        const int taps { 8 * D + 1 }, half { taps / 2 };
        std::vector<float> h(static_cast<size_t>(taps));
        const double cutoff { 0.45 / D };
        double sum { 0.0 };

        for (int i = 0; i < taps; i++)
        {
            const double t { double(i - half) };
            const double sinc { t == 0.0 ? 2.0 * cutoff : std::sin(2.0 * Pi * cutoff * t) / (Pi * t) };
            const double w { 0.5 - 0.5 * std::cos(2.0 * Pi * (i + 0.5) / taps) };
            h[size_t(i)] = float(sinc * w);
            sum += sinc * w;
        }

        for (float &v : h)
            v = float(v / sum);

        const int64_t m { int64_t(mono.size()) / D };
        x.resize(static_cast<size_t>(m));

        for (int64_t i = 0; i < m; i++)
        {
            float acc { 0.f };
            const int64_t c { i * D };

            for (int k = 0; k < taps; k++)
                acc += h[size_t(k)] * At(mono.data(), int64_t(mono.size()), c + k - half);

            x[size_t(i)] = acc;
        }
    }

    const int64_t n { int64_t(x.size()) };
    const int hopD { std::max(1, int(std::lround(0.01 * r))) };
    out.hop = hopD * D;
    const int W { Pow2Near(0.06 * r) };      // 64 ms at 8 kHz: down to about 30 Hz
    const int half { W / 2 };
    const int M { W * 2 };
    const Fft fft { M };
    const int tauMin { std::max(2, int(r / 1500.0)) }, tauMax { half - 1 };
    const int64_t count { int64_t(source.frames) / out.hop + 1 };
    out.pitch.assign(size_t(count), 0.f);
    out.level.assign(size_t(count), 0.f);

    // Prefix sums of the squares: the energies YIN's difference needs
    std::vector<double> sq(size_t(n + 1), 0.0);

    for (int64_t i = 0; i < n; i++)
        sq[size_t(i + 1)] = sq[size_t(i)] + double(x[size_t(i)]) * double(x[size_t(i)]);

    const auto energy { [&sq, n](int64_t a, int64_t b) {
        a = std::clamp<int64_t>(a, 0, n);
        b = std::clamp<int64_t>(b, 0, n);
        return sq[size_t(b)] - sq[size_t(a)];
    } };

    std::vector<cfloat> z(static_cast<size_t>(M));
    std::vector<double> d(static_cast<size_t>(half)), cm(static_cast<size_t>(half));
    int voicedCount { 0 }, heardCount { 0 };
    double claritySum { 0.0 };
    const double silence { std::pow(10.0, -50.0 / 20.0) };

    for (int64_t f = 0; f < count; f++)
    {
        if ((f & 255) == 0 && Cancelled(cancel))
            return {};

        const int64_t start { f * hopD - half };

        // Both signals in one FFT: the frame (real part) and its first half (imaginary part)
        for (int i = 0; i < M; i++)
        {
            const float a { i < W ? At(x.data(), n, start + i) : 0.f };
            const float b { i < half ? a : 0.f };
            z[size_t(i)] = { a, b };
        }

        fft.run(z.data(), false);

        for (int k = 0; k <= M / 2; k++)
        {
            const cfloat zk { z[size_t(k)] }, zn { std::conj(z[size_t((M - k) % M)]) };
            const cfloat A { (zk + zn) * 0.5f }, B { (zk - zn) * cfloat(0.f, -0.5f) };
            const cfloat c { std::conj(B) * A };
            z[size_t(k)] = c;

            if (k > 0 && k < M / 2)
                z[size_t(M - k)] = std::conj(c);
        }

        fft.run(z.data(), true);

        const double e0 { energy(start, start + half) };
        const double level { std::sqrt(energy(start + half - hopD / 2, start + half + hopD / 2) / std::max(1, hopD)) };
        out.level[size_t(f)] = float(level);

        if (level < silence)
            continue;

        heardCount++;
        double running { 0.0 };
        cm[0] = 1.0;

        for (int tau = 1; tau < half; tau++)
        {
            d[size_t(tau)] = std::max(0.0, e0 + energy(start + tau, start + tau + half) - 2.0 * double(z[size_t(tau)].real()));
            running += d[size_t(tau)];
            cm[size_t(tau)] = running > 0.0 ? d[size_t(tau)] * tau / running : 1.0;
        }

        // The first dip under the threshold (the lowest of it), else the lowest of all
        int best { -1 };

        for (int tau = tauMin; tau < tauMax; tau++)
            if (cm[size_t(tau)] < 0.12)
            {
                while (tau + 1 < tauMax && cm[size_t(tau + 1)] < cm[size_t(tau)])
                    tau++;

                best = tau;
                break;
            }

        if (best < 0)
        {
            best = tauMin;

            for (int tau = tauMin; tau < tauMax; tau++)
                if (cm[size_t(tau)] < cm[size_t(best)])
                    best = tau;

            if (cm[size_t(best)] > 0.3)
                continue;
        }

        double tau { double(best) };

        if (best > 1 && best + 1 < half)
        {
            const double a { cm[size_t(best - 1)] }, b { cm[size_t(best)] }, c { cm[size_t(best + 1)] };
            const double den { a - 2.0 * b + c };

            if (std::abs(den) > 1e-12)
                tau += std::clamp(0.5 * (a - c) / den, -1.0, 1.0);
        }

        out.pitch[size_t(f)] = FreqToMidi(r / tau);
        voicedCount++;
        claritySum += 1.0 - cm[size_t(best)];
    }

    out.voiced = heardCount ? float(voicedCount) / float(heardCount) : 0.f;
    out.clarity = voicedCount ? float(claritySum / voicedCount) : 0.f;

    // A median of 5 takes away octave jumps of a hop or two
    std::vector<float> p { out.pitch };

    for (int64_t f = 2; f + 2 < count; f++)
    {
        if (out.pitch[size_t(f)] <= 0.f)
            continue;

        std::vector<float> w;

        for (int64_t k = f - 2; k <= f + 2; k++)
            if (out.pitch[size_t(k)] > 0.f)
                w.push_back(out.pitch[size_t(k)]);

        if (w.size() >= 3)
            p[size_t(f)] = Median(w);
    }

    out.pitch = p;

    // Notes: runs of pitch that stay around a value. A new one starts after a gap, when the
    // pitch moves away and stays there, or with a new attack
    constexpr int Gap { 3 }, Settle { 4 }, MinNote { 5 };
    int64_t f { 0 };

    while (f < count)
    {
        if (p[size_t(f)] <= 0.f)
        {
            f++;
            continue;
        }

        const int64_t first { f };
        std::vector<float> values { p[size_t(f)] };
        int64_t last { f }, away { 0 };
        float levelSum { out.level[size_t(f)] };
        f++;

        while (f < count)
        {
            if (p[size_t(f)] <= 0.f)
            {
                if (f - last > Gap)
                    break;

                f++;
                continue;
            }

            const float center { Median(values) };

            // Averaged over a few hops, so vibrato doesn't split notes
            float avg { 0.f };
            int k { 0 };

            for (int64_t j = f; j < std::min(count, f + 6); j++)
                if (p[size_t(j)] > 0.f)
                {
                    avg += p[size_t(j)];
                    k++;
                }

            avg = k ? avg / float(k) : p[size_t(f)];

            if (std::abs(avg - center) > 0.75f)
            {
                if (++away >= Settle)
                {
                    f -= away - 1;
                    break;
                }
            }
            else
                away = 0;

            // A new attack: the level jumps
            if (f >= 2 && f - first > MinNote && out.level[size_t(f)] > 2.2f * out.level[size_t(f - 2)] &&
                out.level[size_t(f)] > 1.2f * levelSum / float(f - first))
                break;

            values.push_back(p[size_t(f)]);
            levelSum += out.level[size_t(f)];
            last = f;
            f++;
        }

        if (last - first + 1 >= MinNote)
        {
            DetectedNote note;
            note.start = std::max<int64_t>(0, first * out.hop - out.hop / 2);
            note.end = std::min<int64_t>(source.frames, (last + 1) * out.hop - out.hop / 2);
            note.pitch = Median(values);
            note.level = levelSum / float(last - first + 1);

            if (note.end > note.start)
                out.notes.push_back(note);
        }

        f = std::max(f, last + 1);
    }

    return out;
}

FlexMode LV::AutomaticFlexMode(const PitchTrack &pitch, const std::vector<Transient> &transients, int64_t frames, int rate) noexcept
{
    if (pitch.voiced > 0.6f && pitch.clarity > 0.75f)
        return FlexMode::Monophonic;

    const double seconds { std::max(0.1, double(frames) / std::max(1, rate)) };
    const auto strong { std::count_if(transients.begin(), transients.end(), [](const Transient &t){ return t.strength >= TransientThreshold; }) };

    if (double(strong) / seconds > 1.5 && pitch.voiced < 0.35f)
        return FlexMode::Slicing;

    return FlexMode::Polyphonic;
}

/* ------------------------------------------ Smart Tempo ---------------------------------------- */

namespace
{

/// The mean of @p curve at @p phase, @p phase + @p period… (hops, between them interpolated)
/// from @p from to @p to, and how many beats that was.
double CombMean(const std::vector<float> &curve, double phase, double period, int64_t from, int64_t to) noexcept
{
    double sum { 0.0 };
    int count { 0 };

    for (double at = double(from) + phase; at < double(to) - 1.0; at += period)
    {
        const int64_t i { int64_t(at) };
        const double f { at - double(i) };
        sum += double(curve[size_t(i)]) * (1.0 - f) + double(curve[size_t(i + 1)]) * f;
        count++;
    }

    return count ? sum / count : 0.0;
}

/// The best phase of a beat of @p period (hops) over [from, to): its mean there, and the phase.
std::pair<double, double> BestPhase(const std::vector<float> &curve, double period, int64_t from, int64_t to, double step) noexcept
{
    double best { -1.0 }, bestPhase { 0.0 };

    for (double phase = 0.0; phase < period; phase += step)
        if (const double m { CombMean(curve, phase, period, from, to) }; m > best)
        {
            best = m;
            bestPhase = phase;
        }

    return { best, bestPhase };
}

}

TempoAnalysis LV::DetectTempo(const Source &source, int beatsPerBar, const std::atomic<bool> *cancel)
{
    TempoAnalysis out;

    if (source.frames <= 0 || source.sampleRate <= 0)
        return out;

    // A loop too short to find its beat in: as many bars as fit its length, the
    // tempo nearest 110 between 70 and 160 (Logic's, from a region's length)
    const double seconds { double(source.frames) / source.sampleRate };
    const auto fromLength { [seconds, beatsPerBar](float confidence) {
        TempoAnalysis t;
        t.confidence = confidence;

        if (seconds > 20.0 || seconds < 0.5)
            return t;

        for (const int bars : { 1, 2, 4, 8, 16 })
        {
            const double bpm { double(bars * std::clamp(beatsPerBar, 1, 16)) * 60.0 / seconds };

            if (bpm >= 70.0 && bpm <= 160.0 && (t.bpm == 0.0 || std::abs(bpm - 110.0) < std::abs(t.bpm - 110.0)))
                t.bpm = std::round(bpm * 100.0) / 100.0;
        }

        return t;
    } };

    // The onsets' curve: log spectral flux, all of it and below ~200 Hz (kicks: the downbeats)
    const std::vector<float> mono { Mono(source) };
    const int64_t n { int64_t(mono.size()) };
    const int rate { source.sampleRate };
    const int N { rate > 60000 ? 2048 : 1024 }, H { N / 4 }, bins { N / 2 + 1 };
    const int lowBins { std::max(2, int(200.0 * N / rate)) };
    const Fft fft { N };
    const std::vector<float> win { Hann(N) };
    const int64_t count { n / H + 1 };
    const double hopsPerSecond { double(rate) / H };

    if (count < int64_t(hopsPerSecond * 4.0))
        return fromLength(0.f); // Shorter than a few beats

    std::vector<float> flux(size_t(count), 0.f), low(size_t(count), 0.f);
    std::vector<float> prev(size_t(bins), 0.f), mag(static_cast<size_t>(bins));
    std::vector<cfloat> buf(static_cast<size_t>(N));

    for (int64_t f = 0; f < count; f++)
    {
        if ((f & 255) == 0 && Cancelled(cancel))
            return {};

        const int64_t start { f * H - N / 2 };

        for (int i = 0; i < N; i++)
            buf[size_t(i)] = { At(mono.data(), n, start + i) * win[size_t(i)], 0.f };

        fft.run(buf.data(), false);
        float sum { 0.f }, lowSum { 0.f };

        for (int b = 0; b < bins; b++)
        {
            mag[size_t(b)] = std::log1p(100.f * std::abs(buf[size_t(b)]));
            const float rise { std::max(0.f, mag[size_t(b)] - prev[size_t(b)]) };
            sum += rise;

            if (b < lowBins)
                lowSum += rise;
        }

        std::swap(prev, mag);
        flux[size_t(f)] = sum;
        low[size_t(f)] = lowSum;
    }

    // Only what stands out of its surroundings (half a second): attacks, not loudness
    const auto highPass { [count, hopsPerSecond](std::vector<float> &curve) {
        const int64_t half { int64_t(hopsPerSecond * 0.25) };
        std::vector<double> prefix(size_t(count) + 1, 0.0);

        for (int64_t i = 0; i < count; i++)
            prefix[size_t(i) + 1] = prefix[size_t(i)] + curve[size_t(i)];

        std::vector<float> outCurve(static_cast<size_t>(count));

        for (int64_t i = 0; i < count; i++)
        {
            const int64_t a { std::max<int64_t>(0, i - half) }, b { std::min(count, i + half + 1) };
            outCurve[size_t(i)] = std::max(0.f, curve[size_t(i)] - float((prefix[size_t(b)] - prefix[size_t(a)]) / double(b - a)));
        }

        curve = std::move(outCurve);
    } };

    highPass(flux);
    highPass(low);

    // (As found: an attack rises over many bins at once, a held tone's ripple doesn't)
    const std::vector<float> raw { flux };

    // The kicks count as much as the rest (broadband hi-hats would rule the flux)
    const double fluxMean { std::accumulate(flux.begin(), flux.end(), 0.0) / double(count) };
    const double lowMean { std::accumulate(low.begin(), low.end(), 0.0) / double(count) };

    if (fluxMean <= 1e-9)
        return out; // Silence

    for (int64_t i = 0; i < count; i++)
        flux[size_t(i)] = float(flux[size_t(i)] / fluxMean + (lowMean > 1e-9 ? low[size_t(i)] / lowMean : 0.0));

    // A few huge ones (the file's very start, a crash) don't make a beat: clipped
    {
        std::vector<float> sorted { flux };
        const size_t at { std::min(sorted.size() - 1, sorted.size() * 99 / 100) };
        std::nth_element(sorted.begin(), sorted.begin() + long(at), sorted.end());
        const float ceiling { std::max(sorted[at], 1e-6f) };

        for (float &v : flux)
            v = std::min(v, ceiling);
    }

    const double mean { std::accumulate(flux.begin(), flux.end(), 0.0) / double(count) };

    // From the first attack on
    int64_t first { 0 };

    while (first < count && flux[size_t(first)] < mean)
        first++;

    const int64_t span { std::min<int64_t>(count - first, int64_t(hopsPerSecond * 30.0)) };

    if (span < int64_t(hopsPerSecond * 4.0))
        return fromLength(0.f);

    // Every tempo on half a second of the first 30 s, the likelier ones (around 120) preferred:
    // a beat twice as fast (or half) also lines up with the attacks
    const auto periodOf { [hopsPerSecond](double bpm){ return hopsPerSecond * 60.0 / bpm; } };
    double best { 0.0 }, bestScore { -1.0 };

    for (double bpm = 60.0; bpm < 200.0; bpm += 0.25)
    {
        if (Cancelled(cancel))
            return {};

        const double score { BestPhase(flux, periodOf(bpm), first, first + span, 1.0).first };
        const double octaves { std::log2(bpm / 120.0) };
        const double weighted { score * std::exp(-0.5 * octaves * octaves / (1.4 * 1.4)) };

        if (weighted > bestScore)
        {
            bestScore = weighted;
            best = bpm;
        }
    }

    // Finer, over up to three minutes: the longer, the more exact
    const int64_t longSpan { std::min<int64_t>(count - first, int64_t(hopsPerSecond * 180.0)) };
    double fine { best }, fineScore { -1.0 }, phase { 0.0 };

    for (double bpm = best - 0.3; bpm <= best + 0.3 + 1e-9; bpm += 0.01)
    {
        if (Cancelled(cancel))
            return {};

        const auto [score, ph] { BestPhase(flux, periodOf(bpm), first, first + longSpan, 0.5) };

        if (score > fineScore)
        {
            fineScore = score;
            fine = bpm;
            phase = ph;
        }
    }

    const double period { periodOf(fine) };

    // How clear it is: how far the beat's phase stands out of the others' (deviations)
    double sum { 0.0 }, sum2 { 0.0 };
    int phases { 0 };

    for (double ph = 0.0; ph < period; ph += 1.0)
    {
        const double m { CombMean(flux, ph, period, first, first + longSpan) };
        sum += m;
        sum2 += m * m;
        phases++;
    }

    const double phaseMean { sum / phases }, deviation { std::sqrt(std::max(1e-12, sum2 / phases - phaseMean * phaseMean)) };
    const double z { (fineScore - phaseMean) / deviation };
    out.confidence = float(std::clamp((z - 3.0) / 5.0, 0.0, 1.0));

    // Most beats on an attack (not one, the file's start, with nothing else to compare)
    int beatsCounted { 0 }, beatsHit { 0 };

    for (double at = double(first) + phase; at < double(first + longSpan) - 3.0; at += period)
    {
        const int64_t i { int64_t(at) };
        float peak { 0.f };

        float rawPeak { 0.f };

        for (int64_t k = std::max<int64_t>(0, i - 2); k <= i + 3 && k < count; k++)
        {
            peak = std::max(peak, flux[size_t(k)]);
            rawPeak = std::max(rawPeak, raw[size_t(k)]);
        }

        beatsCounted++;
        beatsHit += double(peak) > mean * 2.0 && rawPeak > 10.f ? 1 : 0;
    }

    // Steady attacks well over the rest (noise lines up with some tempo, a little)
    if (z < 4.0 || fineScore < mean * 4.0 || beatsHit * 2 < beatsCounted)
        return { 0.0, 0, out.confidence };

    out.bpm = std::round(fine * 100.0) / 100.0;

    // The downbeat: the beat of the bar with the most low end (beats from the first attack's)
    const int bar { std::clamp(beatsPerBar, 1, 16) };
    double firstBeat { double(first) + phase };

    while (firstBeat - period >= 0.0)
        firstBeat -= period;

    // (Kicks on 1 and 3 alike: the first attack's beat wins, a loop starts on a bar)
    int bestBeat { 0 };
    double lowBest { -1.0 };

    for (int b = 0; b < bar; b++)
    {
        const double m { (CombMean(low, firstBeat + period * b, period * bar, 0, count) / std::max(lowMean, 1e-9) +
                          0.5 * CombMean(flux, firstBeat + period * b, period * bar, 0, count) / mean) *
                         (double(first) >= firstBeat + period * b - period * 0.5 && double(first) < firstBeat + period * b + period * 0.5 ? 1.1 : 1.0) };

        if (m > lowBest)
        {
            lowBest = m;
            bestBeat = b;
        }
    }

    double downbeat { firstBeat + period * bestBeat };

    while (downbeat - period * bar > -period * 0.5)
        downbeat -= period * bar;

    if (downbeat < -period * 0.5)
        downbeat += period * bar;

    out.downbeat = std::max<int64_t>(0, int64_t(std::llround(downbeat * H)));
    return out;
}

/* --------------------------------------------- Scales ------------------------------------------- */

const std::vector<Scale> &LV::Scales() noexcept
{
    static const std::vector<Scale> List {
        { "Chromatic", { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 } },
        { "Major", { 0, 2, 4, 5, 7, 9, 11 } },
        { "Minor", { 0, 2, 3, 5, 7, 8, 10 } },
        { "Harmonic Minor", { 0, 2, 3, 5, 7, 8, 11 } },
        { "Melodic Minor", { 0, 2, 3, 5, 7, 9, 11 } },
        { "Dorian", { 0, 2, 3, 5, 7, 9, 10 } },
        { "Phrygian", { 0, 1, 3, 5, 7, 8, 10 } },
        { "Lydian", { 0, 2, 4, 6, 7, 9, 11 } },
        { "Mixolydian", { 0, 2, 4, 5, 7, 9, 10 } },
        { "Locrian", { 0, 1, 3, 5, 6, 8, 10 } },
        { "Major Pentatonic", { 0, 2, 4, 7, 9 } },
        { "Minor Pentatonic", { 0, 3, 5, 7, 10 } },
        { "Blues", { 0, 3, 5, 6, 7, 10 } },
    };

    return List;
}

float LV::ScalePitch(float pitch, int scale, int root) noexcept
{
    const auto &scales { Scales() };
    const Scale &s { scales[size_t(std::clamp(scale, 0, int(scales.size()) - 1))] };
    float best { std::round(pitch) }, bestDistance { 1e9f };

    for (int k = int(std::floor(pitch)) - 7; k <= int(std::ceil(pitch)) + 7; k++)
    {
        const int degree { ((k - root) % 12 + 12) % 12 };

        if (std::find(s.steps.begin(), s.steps.end(), degree) == s.steps.end())
            continue;

        if (const float distance { std::abs(float(k) - pitch) }; distance < bestDistance)
        {
            best = float(k);
            bestDistance = distance;
        }
    }

    return best;
}

/* ------------------------------------------- Rendering ----------------------------------------- */

namespace
{

using Channels = std::vector<std::vector<float>>;

/**
 * Renders a job: what plays as recorded (speed 1, no pitch change) is copied, the rest is rendered
 * by the mode's algorithm over spans a little wider than what changes, crossfaded into the copy.
 */
class Renderer
{
public:
    Renderer(const FlexJob &job, const std::atomic<bool> *cancel) :
        job(job), src(*job.source), cancel(cancel), rate(std::max(1, job.source->sampleRate)), chs(std::max(1, job.source->channels)) {}

    Channels run()
    {
        const int64_t len { std::max<int64_t>(0, job.to - job.from) };
        Channels out(size_t(chs), std::vector<float>(size_t(len), 0.f));

        if (len == 0)
            return out;

        warp = job.warp;

        // Percussive (Monophonic) and Complex (Polyphonic): the attacks play as recorded
        if ((job.mode == FlexMode::Monophonic && job.params.percussive) || job.mode == FlexMode::Polyphonic)
            warp = Protect(job.warp);

        // The spans that change
        std::vector<std::pair<int64_t, int64_t>> spans;
        const auto &pts { warp.points() };

        for (size_t i = 0; i + 1 < pts.size(); i++)
        {
            const double ro { pts[i + 1].o - pts[i].o }, rs { pts[i + 1].s - pts[i].s };

            if (std::abs(ro - rs) > 0.5)
                spans.emplace_back(int64_t(std::floor(pts[i].o)), int64_t(std::ceil(pts[i + 1].o)));
        }

        if (job.mode == FlexMode::Pitch)
            for (const FlexNote &n : job.notes)
                if (!n.neutral())
                    spans.emplace_back(int64_t(std::floor(warp.dst(double(n.start)))), int64_t(std::ceil(warp.dst(double(n.end)))));

        // Copied where nothing changes
        for (int c = 0; c < chs; c++)
        {
            const float *d { src.channel(c) };

            for (int64_t i = 0; i < len; i++)
                out[size_t(c)][size_t(i)] = Sample(d, src.frames, warp.src(double(job.from + i)));
        }

        if (spans.empty())
            return out;

        // Widened by a pad (where the copy and the rendering agree), merged, clipped to the job
        const int64_t pad { padFrames() }, fade { std::min<int64_t>(pad / 2, rate / 200) };
        std::sort(spans.begin(), spans.end());
        std::vector<std::pair<int64_t, int64_t>> merged;

        for (auto [a, b] : spans)
        {
            a = std::max(job.from, a - pad);
            b = std::min(job.to, b + pad);

            if (b <= a)
                continue;

            if (!merged.empty() && a <= merged.back().second)
                merged.back().second = std::max(merged.back().second, b);
            else
                merged.emplace_back(a, b);
        }

        for (const auto &[a, b] : merged)
        {
            if (Cancelled(cancel))
                return {};

            // Rendered with a margin on both sides (the algorithms' windows settle there)
            const int64_t margin { pad };
            const int64_t ra { a - margin }, rb { b + margin };
            Channels part(size_t(chs), std::vector<float>(size_t(rb - ra), 0.f));
            renderSpan(ra, rb, part);

            for (int c = 0; c < chs; c++)
                for (int64_t i = a; i < b; i++)
                {
                    const float rendered { part[size_t(c)][size_t(i - ra)] };
                    float w { 1.f };

                    // Crossfaded with the copy at the ends (not at the job's own ends)
                    if (a > job.from && i - a < fade)
                        w = float(i - a) / float(fade);
                    else if (b < job.to && b - i <= fade)
                        w = float(b - i) / float(fade);

                    float &o { out[size_t(c)][size_t(i - job.from)] };
                    o = o * (1.f - w) + rendered * w;
                }
        }

        return out;
    }

private:
    const FlexJob &job;
    const Source &src;
    const std::atomic<bool> *cancel;
    const int rate, chs;
    Warp warp;

    int64_t padFrames() const noexcept
    {
        switch (job.mode)
        {
        case FlexMode::Polyphonic: return rate / 8;
        case FlexMode::Tempophone: return int64_t(job.params.grainSize * float(rate)) * 2 + rate / 50;
        case FlexMode::Pitch:      return rate / 20;
        case FlexMode::Speed:      return rate / 100;
        default:                   return rate / 25;
        }
    }

    /// The warp with points added around each attack so it plays at speed 1 (as recorded).
    Warp Protect(const Warp &w) const
    {
        const auto &pts { w.points() };

        if (pts.size() < 2)
            return w;

        // The job's transients are those that count for its mode (Complex: weaker ones too)
        const double P { 0.015 * rate };
        std::vector<WarpPoint> out { pts };

        for (size_t i = 0; i + 1 < pts.size(); i++)
        {
            const WarpPoint &a { pts[i] }, &b { pts[i + 1] };

            if (std::abs((b.o - a.o) - (b.s - a.s)) < 0.5)
                continue;

            const auto first { std::upper_bound(job.transients.begin(), job.transients.end(), int64_t(a.s)) };

            for (auto it = first; it != job.transients.end() && double(*it) < b.s; ++it)
            {
                const double t { double(*it) };
                const double next { (it + 1) != job.transients.end() ? std::min(b.s, double(*(it + 1))) : b.s };
                const double ot { w.dst(t) }, onext { w.dst(next) };
                const double p { std::min({ P, 0.5 * (next - t), 0.5 * (onext - ot) }) };

                if (t - a.s < P || p < 0.002 * rate)
                    continue;

                out.push_back({ ot, t });
                out.push_back({ ot + p, t + p });
            }
        }

        return Warp(std::move(out));
    }

    void renderSpan(int64_t a, int64_t b, Channels &part)
    {
        switch (job.mode)
        {
        case FlexMode::Speed:      speed(a, b, part); break;
        case FlexMode::Slicing:    slices(a, b, part, false); break;
        case FlexMode::Rhythmic:   slices(a, b, part, true); break;
        case FlexMode::Monophonic: wsola(a, b, part); break;
        case FlexMode::Tempophone: tempophone(a, b, part); break;
        case FlexMode::Pitch:      psola(a, b, part); break;
        case FlexMode::Polyphonic:
        case FlexMode::Off:        vocoder(a, b, part); break;
        }
    }

    /* Speed (FX): a tape played faster or slower */
    void speed(int64_t a, int64_t b, Channels &part)
    {
        for (int c = 0; c < chs; c++)
        {
            const float *d { src.channel(c) };

            for (int64_t i = a; i < b; i++)
                part[size_t(c)][size_t(i - a)] = Sample(d, src.frames, warp.src(double(i)));
        }
    }

    /* Slicing and Rhythmic: cut at the transients and markers, each slice at its own speed */
    void slices(int64_t a, int64_t b, Channels &part, bool rhythmic)
    {
        const double sa { warp.src(double(a)) }, sb { warp.src(double(b)) };
        std::vector<double> bounds { sa, sb };

        for (const WarpPoint &p : warp.points())
            if (p.s > sa && p.s < sb)
                bounds.push_back(p.s);

        for (const int64_t t : job.transients)
            if (double(t) > sa && double(t) < sb)
                bounds.push_back(double(t));

        std::sort(bounds.begin(), bounds.end());
        bounds.erase(std::unique(bounds.begin(), bounds.end(), [](double x, double y){ return std::abs(x - y) < 1.0; }), bounds.end());

        const FlexParams &fp { job.params };
        const int64_t fadeOut { rate / 400 }, fadeIn { rate / 2000 };
        const int64_t n { b - a };

        for (size_t k = 0; k + 1 < bounds.size(); k++)
        {
            const double s0 { bounds[k] }, s1 { bounds[k + 1] };
            const int64_t o0 { int64_t(std::llround(warp.dst(s0))) - a }, o1 { int64_t(std::llround(warp.dst(s1))) - a };
            const int64_t outLen { o1 - o0 };
            const int64_t srcLen { int64_t(std::llround(s1 - s0)) };

            if (outLen <= 0)
                continue;

            const bool same { std::abs(outLen - srcLen) <= 1 && (rhythmic || fp.sliceLength >= 0.999f) };
            const int64_t base { int64_t(std::llround(s0)) };

            for (int c = 0; c < chs; c++)
            {
                const float *d { src.channel(c) };
                std::vector<float> &o { part[size_t(c)] };

                if (same)
                {
                    for (int64_t i = 0; i < outLen; i++)
                        if (o0 + i >= 0 && o0 + i < n)
                            o[size_t(o0 + i)] = At(d, src.frames, base + i);

                    continue;
                }

                // How much of the slice plays as it is. What fills a gap after it is never what
                // follows it (the next attack): the end of what played, looped and crossfaded
                // (Rhythmic: Loop Length, Loop Offset and Decay per repetition; Slicing with Fill
                // Gaps: 30 ms of it, fading with Decay)
                const int64_t kept { rhythmic ? srcLen : std::max<int64_t>(32, int64_t(double(srcLen) * std::clamp(fp.sliceLength, 0.05f, 1.f))) };
                const int64_t loopEnd { rhythmic ? std::max(base + 64, base + srcLen - int64_t(fp.loopOffset * float(rate))) : base + kept };
                const int64_t loopLen { rhythmic ? std::clamp<int64_t>(int64_t(fp.loopLength * float(rate)), 64, std::max<int64_t>(64, srcLen / 2))
                                                 : std::clamp<int64_t>(rate * 30 / 1000, 32, std::max<int64_t>(32, kept / 2)) };
                const int64_t loopStart { std::max(base, loopEnd - loopLen) };
                const int64_t L { loopEnd - loopStart };
                const int64_t xf { std::max<int64_t>(8, L / 4) };
                const bool fills { (rhythmic || fp.fillGaps) && L > 2 * xf && outLen > kept };
                const int64_t play { std::min(outLen, fills ? loopEnd - base - xf : kept) };
                const double decayFrames { std::max(0.005, double(fp.decay)) * rate };

                for (int64_t i = 0; i < outLen; i++)
                {
                    float v { 0.f };
                    float g { 1.f };

                    if (i < play)
                    {
                        v = At(d, src.frames, base + i);

                        // Shortened (Slice Length) or followed by a gap, without filling it: it fades out
                        if (!fills && (play < srcLen || outLen > play) && play - i <= fadeOut)
                            g = float(play - i) / float(fadeOut);
                    }
                    else if (fills)
                    {
                        const int64_t t { i - play };
                        const int64_t step { L - xf };
                        const int64_t rep { t / step }, ph { t % step };
                        v = At(d, src.frames, loopStart + ph);

                        if (ph < xf)
                        {
                            // Into the loop from the end of what played (the first time) or of the
                            // repetition before
                            const float w { float(ph) / float(xf) };
                            const int64_t tail { rep == 0 ? base + play + ph : loopEnd - xf + ph };
                            v = v * w + At(d, src.frames, tail) * (1.f - w);
                        }

                        g = rhythmic ? std::pow(std::max(0.f, 1.f - fp.loopDecay), float(t) / float(step))
                                     : float(std::exp(-double(t) / decayFrames));
                    }

                    // Cut short (squeezed): a short fade at the cut. A slice starting elsewhere than
                    // where the one before stopped: a very short fade in (the attack stays sharp)
                    if (outLen - i <= fadeOut && (outLen < srcLen || !same))
                        g *= float(outLen - i) / float(fadeOut);

                    if (i < fadeIn)
                        g *= float(i + 1) / float(fadeIn + 1);

                    if (o0 + i >= 0 && o0 + i < n)
                        o[size_t(o0 + i)] = v * g;
                }
            }
        }
    }

    /* Monophonic: WSOLA, grains placed where they continue the waveform best */
    void wsola(int64_t a, int64_t b, Channels &part)
    {
        int N { int(0.024 * rate) & ~1 };
        N = std::max(N, 128);
        const int Hs { N / 2 }, tol { N / 4 };
        const std::vector<float> w { Hann(N) };
        const int64_t n { b - a };
        const std::vector<float> &m { mono() };
        const int64_t mn { int64_t(m.size()) };

        // Normalized correlation of two stretches of the mono sum, every @p step frames
        const auto corr { [&m, mn](int64_t x, int64_t y, int len, int step) {
            double xy { 0.0 }, xx { 1e-9 }, yy { 1e-9 };

            for (int j = 0; j < len; j += step)
            {
                const double p { At(m.data(), mn, x + j) }, q { At(m.data(), mn, y + j) };
                xy += p * q;
                xx += p * p;
                yy += q * q;
            }

            return xy / std::sqrt(xx * yy);
        } };

        int64_t prev { 0 }, prevTarget { INT64_MIN / 2 };
        bool first { true };

        for (int64_t o = a - N; o < b; o += Hs)
        {
            if (Cancelled(cancel))
                return;

            const int64_t target { int64_t(std::llround(warp.src(double(o + Hs)))) - Hs };
            int64_t pos { target };

            // An attack in this grain: taken where it is (not where the waveform continues best),
            // so it isn't late
            const auto attack { std::upper_bound(job.transients.begin(), job.transients.end(), prevTarget + Hs) };
            const bool locked { attack != job.transients.end() && *attack <= target + Hs };
            prevTarget = target;

            if (!first && !locked)
            {
                const int64_t natural { prev + Hs };

                if (std::abs(target - natural) > 0)
                {
                    double best { -2.0 };

                    for (int d = -tol; d <= tol; d += 4)
                        if (const double c { corr(natural, target + d, Hs, 4) }; c > best)
                        {
                            best = c;
                            pos = target + d;
                        }

                    const int64_t coarse { pos };

                    for (int d = -3; d <= 3; d++)
                        if (const double c { corr(natural, coarse + d, Hs, 2) }; c > best)
                        {
                            best = c;
                            pos = coarse + d;
                        }
                }
            }

            first = false;
            prev = pos;

            for (int c = 0; c < chs; c++)
            {
                const float *d { src.channel(c) };
                std::vector<float> &out { part[size_t(c)] };

                for (int j = 0; j < N; j++)
                    if (const int64_t i { o - a + j }; i >= 0 && i < n)
                        out[size_t(i)] += At(d, src.frames, pos + j) * w[size_t(j)];
            }
        }
    }

    /* Polyphonic: a phase vocoder with the phases locked around the spectrum's peaks */
    void vocoder(int64_t a, int64_t b, Channels &part)
    {
        const int N { Pow2Near(0.085 * rate) }, Hs { N / 4 }, bins { N / 2 + 1 };
        const Fft fft { N };
        const std::vector<float> w { Hann(N) };
        const float norm { 1.f / 1.5f }; // Hann² at 75% overlap
        const int64_t n { b - a };
        std::vector<cfloat> z(static_cast<size_t>(N));
        std::vector<cfloat> X1(static_cast<size_t>(bins)), X0(static_cast<size_t>(bins));
        std::vector<float> mag(static_cast<size_t>(bins)), phase(static_cast<size_t>(bins)), omega(static_cast<size_t>(bins));
        std::vector<int> peaks;

        for (int c = 0; c < chs; c++)
        {
            const float *d { src.channel(c) };
            std::vector<float> &out { part[size_t(c)] };
            std::vector<float> syn(size_t(bins), 0.f);
            bool first { true };
            double prevCenter { 0.0 };

            for (int64_t o = a - N; o < b; o += Hs)
            {
                if (Cancelled(cancel))
                    return;

                const double center { warp.src(double(o + N / 2)) };
                const int64_t s1 { int64_t(std::llround(center)) - N / 2 }, s0 { s1 - Hs };

                // Both frames in one FFT (the one Hs before, for the frequencies)
                for (int i = 0; i < N; i++)
                    z[size_t(i)] = { At(d, src.frames, s1 + i) * w[size_t(i)], At(d, src.frames, s0 + i) * w[size_t(i)] };

                fft.run(z.data(), false);

                for (int k = 0; k < bins; k++)
                {
                    const cfloat zk { z[size_t(k)] }, zn { std::conj(z[size_t((N - k) % N)]) };
                    X1[size_t(k)] = (zk + zn) * 0.5f;
                    X0[size_t(k)] = (zk - zn) * cfloat(0.f, -0.5f);
                    mag[size_t(k)] = std::abs(X1[size_t(k)]);
                    phase[size_t(k)] = std::arg(X1[size_t(k)]);
                    const double expected { 2.0 * Pi * k * Hs / N };
                    double dphi { double(phase[size_t(k)]) - double(std::arg(X0[size_t(k)])) - expected };
                    dphi -= 2.0 * Pi * std::round(dphi / (2.0 * Pi));
                    omega[size_t(k)] = float((expected + dphi) / Hs);
                }

                // An attack between this frame and the last: the phases start over (it stays sharp)
                bool reset { first };

                if (!first)
                {
                    const auto it { std::upper_bound(job.transients.begin(), job.transients.end(), int64_t(prevCenter)) };
                    reset = it != job.transients.end() && double(*it) <= center && center - prevCenter < N;
                }

                prevCenter = center;
                first = false;

                if (reset)
                    for (int k = 0; k < bins; k++)
                        syn[size_t(k)] = phase[size_t(k)];
                else
                {
                    // Identity phase locking: each bin keeps its phase relation to its nearest peak's
                    peaks.clear();

                    for (int k = 2; k + 2 < bins; k++)
                        if (mag[size_t(k)] > mag[size_t(k - 1)] && mag[size_t(k)] >= mag[size_t(k + 1)] &&
                            mag[size_t(k)] > mag[size_t(k - 2)] && mag[size_t(k)] >= mag[size_t(k + 2)])
                            peaks.push_back(k);

                    if (peaks.empty())
                        for (int k = 0; k < bins; k++)
                            syn[size_t(k)] += omega[size_t(k)] * float(Hs);
                    else
                    {
                        std::vector<float> next(static_cast<size_t>(bins));

                        for (const int p : peaks)
                            next[size_t(p)] = syn[size_t(p)] + omega[size_t(p)] * float(Hs);

                        size_t j { 0 };

                        for (int k = 0; k < bins; k++)
                        {
                            while (j + 1 < peaks.size() && std::abs(peaks[j + 1] - k) < std::abs(peaks[j] - k))
                                j++;

                            const int p { peaks[j] };
                            next[size_t(k)] = next[size_t(p)] + (phase[size_t(k)] - phase[size_t(p)]);
                        }

                        syn = std::move(next);
                    }
                }

                for (int k = 0; k < bins; k++)
                {
                    syn[size_t(k)] = float(std::remainder(double(syn[size_t(k)]), 2.0 * Pi));
                    z[size_t(k)] = std::polar(mag[size_t(k)], syn[size_t(k)]);

                    if (k > 0 && k < N / 2)
                        z[size_t(N - k)] = std::conj(z[size_t(k)]);
                }

                fft.run(z.data(), true);

                for (int i = 0; i < N; i++)
                    if (const int64_t at { o - a + i }; at >= 0 && at < n)
                        out[size_t(at)] += z[size_t(i)].real() * w[size_t(i)] * norm;
            }
        }
    }

    /* Tempophone (FX): grains at their own speed, one after another, crossfaded */
    void tempophone(int64_t a, int64_t b, Channels &part)
    {
        const int64_t G { std::max<int64_t>(64, int64_t(job.params.grainSize * float(rate))) };
        const int64_t X { int64_t(std::clamp(job.params.crossfade, 0.f, 1.f) * float(G)) };
        const int64_t n { b - a };

        for (int64_t o = a - G - X; o < b; o += G)
        {
            const int64_t s { int64_t(std::llround(warp.src(double(o)))) };

            for (int c = 0; c < chs; c++)
            {
                const float *d { src.channel(c) };
                std::vector<float> &out { part[size_t(c)] };

                for (int64_t j = 0; j < G + X; j++)
                {
                    const int64_t at { o - a + j };

                    if (at < 0 || at >= n)
                        continue;

                    float g { 1.f };

                    // Raised cosine fades: a grain fading in and the one before fading out add up to 1
                    if (X > 0 && j < X)
                        g = 0.5f - 0.5f * std::cos(float(Pi) * float(j) / float(X));
                    else if (X > 0 && j >= G)
                        g = 0.5f + 0.5f * std::cos(float(Pi) * float(j - G) / float(X));
                    else if (X == 0 && j >= G)
                        g = 0.f;

                    out[size_t(at)] += At(d, src.frames, s + j) * g;
                }
            }
        }
    }

    /* Flex Pitch: TD-PSOLA, a grain per period of the voice, placed at the new period */

    struct Mark { int64_t at; double period; bool voiced; };

    const FlexNote *noteAt(double s) const noexcept
    {
        const auto it { std::upper_bound(job.notes.begin(), job.notes.end(), s, [](double v, const FlexNote &n){ return v < double(n.start); }) };

        if (it == job.notes.begin())
            return nullptr;

        const FlexNote &n { *(it - 1) };
        return s < double(n.end) ? &n : nullptr;
    }

    /// The pitch's drift at hop @p h: its average over 150 ms (what's left is the vibrato).
    float drift(int64_t h) const noexcept
    {
        const PitchTrack &pt { *job.pitch };
        float sum { 0.f };
        int k { 0 };

        for (int64_t j = h - 7; j <= h + 7; j++)
            if (j >= 0 && j < int64_t(pt.pitch.size()) && pt.pitch[size_t(j)] > 0.f)
            {
                sum += pt.pitch[size_t(j)];
                k++;
            }

        return k ? sum / float(k) : 0.f;
    }

    /// Semitones source frame @p s moves by.
    double shiftAt(double s, const FlexNote *n) const noexcept
    {
        if (!n || !job.pitch)
            return 0.0;

        const double moved { double(n->pitch) + double(n->fine) / 100.0 - double(n->detected) };

        if (n->driftStart == 1.f && n->driftEnd == 1.f && n->vibrato == 1.f)
            return moved;

        const float p { job.pitch->at(s) };

        if (p <= 0.f)
            return moved;

        const int64_t h { int64_t(std::llround(s / job.pitch->hop)) };
        const float smooth { drift(h) };
        const double dev { double(p) - double(n->detected) };
        const double dr { smooth > 0.f ? double(smooth) - double(n->detected) : dev };
        const double vib { dev - dr };
        const double x { std::clamp((s - double(n->start)) / std::max(1.0, double(n->end - n->start)), 0.0, 1.0) };
        const double sm { x * x * (3.0 - 2.0 * x) };
        const double scale { double(n->driftStart) + (double(n->driftEnd) - double(n->driftStart)) * sm };
        const double target { double(n->pitch) + double(n->fine) / 100.0 + scale * dr + double(n->vibrato) * vib };
        return target - double(p);
    }

    void psola(int64_t a, int64_t b, Channels &part)
    {
        const std::vector<float> &m { mono() };
        const int64_t mn { int64_t(m.size()) };
        const double sa { warp.src(double(a)) - 0.05 * rate }, sb { warp.src(double(b)) + 0.05 * rate };

        // The analysis marks: a period apart where there's a pitch (on the waveform's peaks), 5 ms elsewhere
        std::vector<Mark> marks;
        const double unvoiced { 0.005 * rate };

        for (double s = std::max(0.0, sa); s < sb; )
        {
            const float p { job.pitch ? job.pitch->at(s) : 0.f };

            if (p > 0.f)
            {
                const double T { rate / (440.0 * std::pow(2.0, (double(p) - 69.0) / 12.0)) };
                int64_t at { int64_t(std::llround(s)) };

                if (!marks.empty() && marks.back().voiced)
                {
                    // The peak near a period after the last mark
                    const int64_t c { int64_t(std::llround(double(marks.back().at) + T)) }, r { int64_t(T / 4) };
                    float best { -1.f };

                    for (int64_t j = c - r; j <= c + r; j++)
                        if (const float v { std::abs(At(m.data(), mn, j)) }; v > best)
                        {
                            best = v;
                            at = j;
                        }
                }

                if (!marks.empty() && double(at - marks.back().at) < T * 0.5)
                    at = marks.back().at + int64_t(T * 0.5);

                // The next mark goes a period after this one
                marks.push_back({ at, T, true });
                s = double(at) + T;
                continue;
            }

            marks.push_back({ int64_t(std::llround(s)), unvoiced, false });
            s += unvoiced;
        }

        if (marks.empty())
            return speed(a, b, part);

        const int64_t n { b - a };
        std::vector<float> wsum(size_t(n), 0.f);
        const float formantKeep { std::clamp(job.params.formantTrack, 0.f, 1.f) };

        for (double t = double(a) - 0.04 * rate; t < double(b); )
        {
            if (Cancelled(cancel))
                return;

            const double s { warp.src(t) };
            auto it { std::lower_bound(marks.begin(), marks.end(), s, [](const Mark &k, double v){ return double(k.at) < v; }) };

            if (it == marks.end())
                it = marks.end() - 1;
            else if (it != marks.begin() && std::abs(double((it - 1)->at) - s) < std::abs(double(it->at) - s))
                --it;

            const Mark &mk { *it };
            const FlexNote *note { noteAt(double(mk.at)) };
            const double shift { mk.voiced ? shiftAt(double(mk.at), note) : 0.0 };
            const double beta { std::pow(2.0, shift / 12.0) };
            const double formant { (note ? double(note->formant) : 0.0) + double(job.params.formantShift) };

            // How fast the grain is read: the formants stay (1) unless asked to follow the pitch
            const double rho { std::pow(2.0, formant / 12.0) * std::pow(beta, 1.0 - double(formantKeep)) };
            const float gain { note ? std::pow(10.f, note->gainDb / 20.f) : 1.f };
            const double T { mk.period };
            const int64_t L { std::max<int64_t>(8, int64_t(2.0 * T / rho)) };
            const int64_t start { int64_t(std::llround(t)) - L / 2 };

            for (int64_t i = 0; i < L; i++)
            {
                const int64_t at { start + i - a };

                if (at < 0 || at >= n)
                    continue;

                const float wv { float(0.5 - 0.5 * std::cos(2.0 * Pi * (double(i) + 0.5) / double(L))) };
                const double pos { double(mk.at) + (double(i) - double(L) / 2.0) * rho };
                wsum[size_t(at)] += wv;

                for (int c = 0; c < chs; c++)
                    part[size_t(c)][size_t(at)] += gain * wv * Sample(src.channel(c), src.frames, pos);
            }

            t += mk.voiced ? T / beta : T;
        }

        for (int64_t i = 0; i < n; i++)
            if (wsum[size_t(i)] > 0.25f)
                for (int c = 0; c < chs; c++)
                    part[size_t(c)][size_t(i)] /= wsum[size_t(i)];
    }

    std::vector<float> m_mono;
    bool m_monoMade { false };

    const std::vector<float> &mono()
    {
        if (!m_monoMade)
        {
            m_mono = Mono(src);
            m_monoMade = true;
        }

        return m_mono;
    }
};

}

std::vector<std::vector<float>> LV::RenderFlex(const FlexJob &job, const std::atomic<bool> *cancel)
{
    if (!job.source)
        return {};

    Renderer renderer { job, cancel };
    return renderer.run();
}

uint64_t LV::FlexJobKey(const FlexJob &job) noexcept
{
    uint64_t h { 1469598103934665603ull };
    const auto mix { [&h](const void *data, size_t size) {
        const auto *p { static_cast<const uint8_t*>(data) };

        for (size_t i = 0; i < size; i++)
        {
            h ^= p[i];
            h *= 1099511628211ull;
        }
    } };
    const auto add { [&mix](const auto &v) { mix(&v, sizeof(v)); } };

    const void *source { job.source.get() };
    add(source);
    add(job.mode);
    add(job.from);
    add(job.to);

    const FlexParams &p { job.params };
    add(p.fillGaps); add(p.decay); add(p.sliceLength); add(p.loopLength); add(p.loopDecay); add(p.loopOffset);
    add(p.percussive); add(p.complex); add(p.grainSize); add(p.crossfade); add(p.formantTrack); add(p.formantShift);

    for (const WarpPoint &w : job.warp.points())
    {
        add(w.o);
        add(w.s);
    }

    const size_t transients { job.transients.size() };
    add(transients);

    if (!job.transients.empty())
        mix(job.transients.data(), job.transients.size() * sizeof(int64_t));

    for (const FlexNote &n : job.notes)
    {
        add(n.start); add(n.end); add(n.detected); add(n.pitch); add(n.fine);
        add(n.driftStart); add(n.driftEnd); add(n.vibrato); add(n.gainDb); add(n.formant);
    }

    const void *pitch { job.pitch };
    add(pitch);
    return h;
}
