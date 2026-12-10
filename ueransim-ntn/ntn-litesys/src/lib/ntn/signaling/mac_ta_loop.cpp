#include "mac_ta_loop.hpp"
#include "oai_log_format.hpp"

#include <algorithm>
#include <cmath>

namespace ntn::signaling
{

namespace
{
// 16*Tc step at numerology mu=0 (15 kHz SCS): 16 * (1/30.72e6) * 1e6 us
constexpr double kStepUs = 16.0 / 30.72; // ≈ 0.5208 us per LSB
constexpr int kStepMin = -31;
constexpr int kStepMax = 31;
} // namespace

TaClosedLoop::TaClosedLoop(const SignalingConfig &cfg, EventBus &bus, Emit emit, uint64_t seed)
    : m_cfg{cfg}, m_bus{bus}, m_emit{std::move(emit)}, m_rng{seed ? seed : 0x7AC10AAEull}
{
}

void TaClosedLoop::onRachIndication(const EvRachIndication &ind)
{
    // Seed the autonomous estimate with the RAR-measured TA. The MAC CE
    // residual starts at zero (UE has not yet received any TAC).
    m_ta_auto_ms = ind.taMeasNs * 1e-6;
    m_ta_ce_ms = 0.0;
    m_seeded = true;
}

void TaClosedLoop::tick(int64_t now_ms, const NtnDerived &derived)
{
    const int period = std::max(1, m_cfg.ta_ce_period_ms);
    if (m_lastCeMs != 0 && (now_ms - m_lastCeMs) < period)
        return;
    m_lastCeMs = now_ms;

    // UE autonomous TA estimate from its own position + SIB19 ephemeris.
    // Modelled as ground truth + Gaussian estimation noise (UE position
    // uncertainty + ephemeris staleness). Refreshed every period — between
    // refreshes the UE still applies its previous estimate, but for the MAC
    // CE residual we only care about the value at the gNB measurement instant.
    const double sigma_us = std::max(0.0, m_cfg.sigma_ta_estimate_us);
    if (sigma_us > 0.0)
    {
        std::normal_distribution<double> noise(0.0, sigma_us);
        m_ta_auto_ms = derived.applied_ta_ms + noise(m_rng) * 1e-3;
    }
    else
    {
        m_ta_auto_ms = derived.applied_ta_ms;
    }

    if (!m_seeded)
    {
        m_ta_ce_ms = 0.0;
        m_seeded = true;
        return;
    }

    // gNB observes residual = ground truth - UE applied (auto + CE so far).
    const double ta_ue_ms = m_ta_auto_ms + m_ta_ce_ms;
    const double err_ms = derived.applied_ta_ms - ta_ue_ms;
    const double err_us = err_ms * 1000.0;
    int step = static_cast<int>(std::lround(err_us / kStepUs));
    step = std::clamp(step, kStepMin, kStepMax);
    if (step != 0)
    {
        m_ta_ce_ms += step * kStepUs * 1e-3;
        m_emit(oai::macCeTa(step, err_us));
        m_bus.publish(EvMacCeTa{step, err_us});
    }
    m_tracking_err_us = (derived.applied_ta_ms - (m_ta_auto_ms + m_ta_ce_ms)) * 1000.0;
}

} // namespace ntn::signaling
