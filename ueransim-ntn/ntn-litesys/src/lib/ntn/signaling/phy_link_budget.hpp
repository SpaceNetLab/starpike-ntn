//
// NTN link-budget helpers. Maps the existing NtnDerived.pseudo_dbm (received
// power including path loss + shadow) into a per-symbol SNR using the
// thermal noise floor `N_dBm = -174 + 10*log10(BW_Hz) + NF_dB`.
//
// Reference: 3GPP TR 38.821 §6.1.1.4 (NTN link budget assumptions).
//

#pragma once

namespace ntn::signaling::phy_link_budget
{

// Returns kT0B + NF in dBm.
double thermalNoiseDbm(double bw_hz, double nf_db);

// snr_db = pseudo_dbm - thermal_noise_dbm.
// The shadow fading already lives inside pseudo_dbm (see ntn_runtime.cpp),
// so no extra shadow term is added here — keeping a single source of
// stochastic variation in the link.
double snrFromPseudoDbm(double pseudo_dbm, double bw_hz, double nf_db);

} // namespace ntn::signaling::phy_link_budget
