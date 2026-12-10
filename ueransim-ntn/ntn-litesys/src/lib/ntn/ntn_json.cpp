//
// Trace-based LEO NTN extension for UERANSIM (ntn-litesys).
//

#include "ntn_json.hpp"

#include <cmath>
#include <cstdio>
#include <string>

namespace ntn
{

static std::string fmt(double v, int precision = 3)
{
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", precision, v);
    return std::string{buf};
}

static std::string modeStr(NtnMode m)
{
    return m == NtnMode::Transparent ? "transparent" : "regenerative";
}

Json toJson(const NtnDerived &d, const TimeSnapshot &t, NtnMode mode,
            double sched_drift_max_ms)
{
    return Json::Obj({
        {"mode", modeStr(mode)},
        {"time", Json::Obj({
            {"wall_unix_ms", t.wall_clock_unix_ms},
            {"wall_monotonic_ms", t.wall_clock_monotonic_ms},
            {"virtual_time_ms", t.virtual_time_ms},
            {"trace_start_unix_ms", t.trace_start_unix_ms},
            {"trace_sample_idx", t.trace_sample_idx},
            {"trace_sample_t_ms", fmt(t.trace_sample_t_ms, 1)},
            {"interp_frac", fmt(t.interp_frac, 6)},
            {"process_uptime_ms", t.process_uptime_ms},
            {"clock_skew_ms", fmt(t.clock_skew_ms, 3)},
            {"sched_drift_max_ms", fmt(sched_drift_max_ms, 3)},
        })},
        {"geometry", Json::Obj({
            {"dist_ue_sat_km", fmt(d.dist_ue_sat_m / 1000.0, 3)},
            {"dist_sat_gnb_km", fmt(d.dist_sat_gnb_m / 1000.0, 3)},
            {"service_delay_ms", fmt(d.service_delay_ms, 3)},
            {"feeder_delay_ms", fmt(d.feeder_delay_ms, 3)},
            {"prop_delay_ms", fmt(d.prop_delay_ms, 3)},
            {"pseudo_dbm", fmt(d.pseudo_dbm, 1)},
        })},
        {"doppler", Json::Obj({
            {"f_doppler_ue_sat_hz", fmt(d.f_doppler_ue_sat_hz, 1)},
            {"f_doppler_sat_gnb_hz", fmt(d.f_doppler_sat_gnb_hz, 1)},
            {"f_doppler_total_hz", fmt(d.f_doppler_total_hz, 1)},
        })},
        {"ta", Json::Obj({
            {"N_UE_TA_adj_ms", fmt(d.N_UE_TA_adj_ms, 3)},
            {"N_common_ta_adj_ms", fmt(d.N_common_ta_adj_ms, 3)},
            {"N_common_ta_drift_us_per_s", fmt(d.N_common_ta_drift_us_per_s, 2)},
            {"total_ta_ms", fmt(d.total_ta_ms, 3)},
            {"applied_ta_ms", fmt(d.applied_ta_ms, 3)},
            {"effective_delay_ms", fmt(d.effective_delay_ms, 4)},
        })},
    });
}

} // namespace ntn
