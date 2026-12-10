#include "phy_lite.hpp"
#include "oai_log_format.hpp"
#include "phy_lite_bler_tables.hpp"
#include "phy_link_budget.hpp"

#include <algorithm>
#include <cmath>

namespace ntn::signaling
{

PhyLite::PhyLite(const SignalingConfig &cfg, EventBus &bus, int ueId, uint64_t seed)
    : m_cfg{cfg}, m_bus{bus}, m_ueId{ueId}, m_rng{seed ? seed : 0xC0FFEEull}
{
}

int PhyLite::snrToCqi(double snr_db)
{
    // OAI integer form: snr_times10 ∈ [-100, 156] → cqi ∈ [0, 15].
    // Below the 10% BLER threshold of MCS 0 we report CQI 0 (out of range).
    if (snr_db <= -10.0)
        return 0;
    if (snr_db >= 22.6)
        return 15;
    // Map [-10, 22.6] dB linearly onto [1, 15].
    double cqi = 1.0 + (snr_db + 10.0) * (15.0 - 1.0) / (22.6 + 10.0);
    int q = static_cast<int>(std::lround(cqi));
    return std::clamp(q, 0, 15);
}

double PhyLite::blerLookup(int mcs, double snr_db)
{
    if (mcs < 0)
        mcs = 0;
    if (mcs >= static_cast<int>(bler::kTableSize))
        mcs = static_cast<int>(bler::kTableSize) - 1;
    const auto &e = bler::kNtnLeoNlos[static_cast<size_t>(mcs)];
    const double snr_fail = e.snr_10pct_db - 2.0;
    const double snr_pass = e.snr_90pct_db + 2.0;
    if (snr_db <= snr_fail)
        return 1.0;
    if (snr_db >= snr_pass)
        return 0.0;
    return 1.0 - (snr_db - snr_fail) / (snr_pass - snr_fail);
}

bool PhyLite::sampleCrc(double snr_db, int mcs)
{
    const double bler = blerLookup(mcs, snr_db);
    std::uniform_real_distribution<double> u(0.0, 1.0);
    return u(m_rng) >= bler;
}

double PhyLite::rsrpFromPseudoDbm(double pseudo_dbm)
{
    return pseudo_dbm;
}

double PhyLite::rsrqFromCqi(int cqi)
{
    // Coarse linearization: CQI 15 → -3 dB, CQI 0 → -19.5 dB.
    return -19.5 + cqi * (16.5 / 15.0);
}

void PhyLite::tickDl(int64_t now_ms, const NtnDerived &derived, int cellId)
{
    m_lastSnrDl = derived.snr_db;

    const int period = std::max(1, m_cfg.csi_period_ms);
    if (m_lastCsiMs != 0 && (now_ms - m_lastCsiMs) < period)
        return;
    m_lastCsiMs = now_ms;

    const int cqi = snrToCqi(derived.snr_db);
    const double rsrp = rsrpFromPseudoDbm(derived.pseudo_dbm);
    const double rsrq = rsrqFromCqi(cqi);
    m_lastCqi = cqi;

    m_bus.publish(EvCsiIndication{cellId, cqi, derived.snr_db, rsrp});
    m_bus.publish(EvRsrpReport{cellId, rsrp, rsrq});
}

void PhyLite::tickUl(int64_t /*now_ms*/, const NtnDerived &derived)
{
    m_lastSnrUl = derived.snr_db;
}

} // namespace ntn::signaling
