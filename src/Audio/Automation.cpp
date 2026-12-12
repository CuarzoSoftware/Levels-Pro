#include <Audio/Automation.h>
#include <algorithm>
#include <cmath>

namespace LV
{

const char *AutoModeName(AutoMode mode) noexcept
{
    switch (mode)
    {
    case AutoMode::Off: return "Off";
    case AutoMode::Read: return "Read";
    case AutoMode::Touch: return "Touch";
    case AutoMode::Latch: return "Latch";
    case AutoMode::Write: return "Write";
    }

    return "Read";
}

float AutoBend(float t, float curve) noexcept
{
    t = std::clamp(t, 0.f, 1.f);

    if (std::abs(curve) < 1e-3f)
        return t;

    // An exponential bend: up (convex, positive) or down (concave, negative), steeper the more
    const float k { std::clamp(curve, -1.f, 1.f) * 6.f };
    return (std::exp(k * t) - 1.f) / (std::exp(k) - 1.f);
}

float AutoValueAt(const std::vector<AutoPoint> &points, int64_t frame, bool stepped, size_t *hint) noexcept
{
    if (points.empty())
        return -1.f;

    if (frame <= points.front().frame)
        return points.front().value;

    if (frame >= points.back().frame)
        return points.back().value;

    // The segment [i, i + 1] holding the frame: from the hint if it's still before it (playing goes
    // forward), from the start otherwise
    size_t i { hint && *hint < points.size() - 1 && points[*hint].frame <= frame ? *hint : 0 };

    if (points[i + 1].frame <= frame)
    {
        // Far ahead: a binary search
        const auto it { std::upper_bound(points.begin() + long(i), points.end(), frame,
                                         [](int64_t f, const AutoPoint &p){ return f < p.frame; }) };
        i = size_t(it - points.begin()) - 1;
    }

    if (hint)
        *hint = i;

    const AutoPoint &a { points[i] }, &b { points[i + 1] };

    if (stepped || a.step || b.frame <= a.frame)
        return a.value;

    const float t { float(double(frame - a.frame) / double(b.frame - a.frame)) };
    return a.value + (b.value - a.value) * AutoBend(t, a.curve);
}

}
