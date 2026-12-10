//
// Trace-based LEO NTN extension for UERANSIM (ntn-litesys).
//

#pragma once

#include "ntn_types.hpp"

namespace ntn
{

constexpr double SPEED_OF_LIGHT_MPS = 299792458.0;

double distance_m(const NtnPosition &a, const NtnPosition &b);

double pseudo_dbm(double service_distance_m);

double doppler_hz(const NtnPosition &rx, const NtnPosition &tx_sat, const NtnVelocity &tx_sat_vel,
                  const NtnVelocity &rx_vel, double carrier_hz);

NtnDerived compute_geometry(NtnMode mode, const NtnPosition &ue, const NtnPosition &gnb_static,
                            const NtnSample &sat_now, double carrier_hz);

} // namespace ntn
