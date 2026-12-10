//
// Trace-based LEO NTN extension for UERANSIM (ntn-litesys).
//

#include "ntn_interp.hpp"

#include <algorithm>

namespace ntn
{

InterpResult interpolate(const NtnTrace &trace, double t_ms)
{
    const auto &s = trace.samples();
    InterpResult r{};
    if (s.empty())
        return r;

    if (t_ms <= s.front().t_ms)
    {
        r.sample = s.front();
        r.idx = 0;
        r.frac = 0.0;
        return r;
    }
    if (t_ms >= s.back().t_ms)
    {
        r.sample = s.back();
        r.idx = static_cast<int64_t>(s.size()) - 1;
        r.frac = 1.0;
        return r;
    }

    auto it = std::lower_bound(s.begin(), s.end(), t_ms,
                               [](const NtnSample &a, double target) { return a.t_ms < target; });
    int64_t hi = std::distance(s.begin(), it);
    int64_t lo = hi - 1;
    if (lo < 0)
        lo = 0;
    const NtnSample &a = s[lo];
    const NtnSample &b = s[hi];

    double denom = b.t_ms - a.t_ms;
    double f = denom > 0.0 ? (t_ms - a.t_ms) / denom : 0.0;

    NtnSample out{};
    out.t_ms = t_ms;
    out.pos.x = a.pos.x + (b.pos.x - a.pos.x) * f;
    out.pos.y = a.pos.y + (b.pos.y - a.pos.y) * f;
    out.pos.z = a.pos.z + (b.pos.z - a.pos.z) * f;
    out.vel.vx = a.vel.vx + (b.vel.vx - a.vel.vx) * f;
    out.vel.vy = a.vel.vy + (b.vel.vy - a.vel.vy) * f;
    out.vel.vz = a.vel.vz + (b.vel.vz - a.vel.vz) * f;
    out.has_delay = a.has_delay;
    out.has_doppler = a.has_doppler;
    out.has_distance = a.has_distance;
    if (out.has_delay)
        out.delay_ms_csv = a.delay_ms_csv + (b.delay_ms_csv - a.delay_ms_csv) * f;
    if (out.has_doppler)
        out.doppler_hz_csv = a.doppler_hz_csv + (b.doppler_hz_csv - a.doppler_hz_csv) * f;
    if (out.has_distance)
        out.distance_km_csv = a.distance_km_csv + (b.distance_km_csv - a.distance_km_csv) * f;

    r.sample = out;
    r.idx = lo;
    r.frac = f;
    return r;
}

} // namespace ntn
