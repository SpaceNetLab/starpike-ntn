//
// Trace-based LEO NTN extension for UERANSIM (ntn-litesys).
//

#include "ntn_geometry.hpp"

#include <algorithm>
#include <cmath>

namespace ntn
{

double distance_m(const NtnPosition &a, const NtnPosition &b)
{
    double dx = a.x - b.x;
    double dy = a.y - b.y;
    double dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

double pseudo_dbm(double service_distance_m)
{
    if (service_distance_m <= 1.0)
        return -25.0;
    double d_km = service_distance_m / 1000.0;
    double v = -20.0 - 20.0 * std::log10(d_km);
    return std::clamp(v, -120.0, -25.0);
}

double doppler_hz(const NtnPosition &rx, const NtnPosition &tx_sat, const NtnVelocity &tx_sat_vel,
                  const NtnVelocity &rx_vel, double carrier_hz)
{
    double dx = tx_sat.x - rx.x;
    double dy = tx_sat.y - rx.y;
    double dz = tx_sat.z - rx.z;
    double n = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (n < 1.0)
        return 0.0;
    double rx_hat_x = dx / n;
    double rx_hat_y = dy / n;
    double rx_hat_z = dz / n;
    double vrel_x = tx_sat_vel.vx - rx_vel.vx;
    double vrel_y = tx_sat_vel.vy - rx_vel.vy;
    double vrel_z = tx_sat_vel.vz - rx_vel.vz;
    double vdot = vrel_x * rx_hat_x + vrel_y * rx_hat_y + vrel_z * rx_hat_z;
    return -carrier_hz * vdot / SPEED_OF_LIGHT_MPS;
}

NtnDerived compute_geometry(NtnMode mode, const NtnPosition &ue, const NtnPosition &gnb_static,
                            const NtnSample &sat_now, double carrier_hz)
{
    NtnDerived d{};

    const NtnPosition sat_pos = sat_now.pos;
    const NtnVelocity sat_vel = sat_now.vel;
    const NtnVelocity ue_vel{};
    const NtnVelocity gnd_vel{};

    // UE-gNB one-way delay
    d.dist_ue_sat_m = distance_m(ue, sat_pos);
    d.service_delay_ms = (d.dist_ue_sat_m / SPEED_OF_LIGHT_MPS) * 1e3;

    if (mode == NtnMode::Transparent)
    {
        d.dist_sat_gnb_m = distance_m(gnb_static, sat_pos);
        d.feeder_delay_ms = (d.dist_sat_gnb_m / SPEED_OF_LIGHT_MPS) * 1e3;
    }
    d.prop_delay_ms = d.service_delay_ms + d.feeder_delay_ms;

    // UE-gNB one-way doppler shift
    d.f_doppler_ue_sat_hz = doppler_hz(ue, sat_pos, sat_vel, ue_vel, carrier_hz);
    if (mode == NtnMode::Transparent)
        d.f_doppler_sat_gnb_hz = doppler_hz(gnb_static, sat_pos, sat_vel, gnd_vel, carrier_hz);
    d.f_doppler_total_hz = d.f_doppler_ue_sat_hz + d.f_doppler_sat_gnb_hz;

    // UE-gNB dual-way TA value
    d.N_UE_TA_adj_ms = 2.0 * d.service_delay_ms; // UE self check (UE_pos, SIB19_service)
    d.N_common_ta_adj_ms = 2.0 * d.feeder_delay_ms; // SIB19_common
    d.total_ta_ms = d.N_UE_TA_adj_ms + d.N_common_ta_adj_ms;

    d.pseudo_dbm = pseudo_dbm(d.dist_ue_sat_m);

    return d;
}

} // namespace ntn
