//
// TaClosedLoop — 3GPP NTN-style decomposed Timing Advance tracking.
//
// Per TS 38.321 §6.1.3.4a (NTN extensions): the UE's applied TA is split into
//   * an autonomous component, derived by the UE from its own position and
//     SIB19 ephemeris (handles the bulk delay + LEO drift), and
//   * a closed-loop residual correction issued by the gNB as 6-bit relative
//     MAC CE Timing Advance Commands (handles small residual estimation error).
//
// Model:
//   ta_auto_ms(t)  = applied_ta_ms(t) + N(0, sigma_estimate_us)    // UE knowledge
//   ta_ue_ms(t)    = ta_auto_ms(t) + ta_ce_ms                       // UE-applied
//   residual(t)    = applied_ta_ms(t) - ta_ue_ms(t)                 // gNB-observed
//   MAC CE step    = quantize(residual / kStepUs), clamp ±31
//   ta_ce_ms      += step * kStepUs * 1e-3
//
// `kStepUs` is the standard 16*Tc quantum at numerology mu=0 (≈0.5208 µs).
// Reference: 3GPP TS 38.321 §6.1.3.4 / §6.1.3.4a, TS 38.213 §4.2.
//

#pragma once

#include "event_bus.hpp"
#include <lib/ntn/ntn_types.hpp>

#include <cstdint>
#include <functional>
#include <random>
#include <string>

namespace ntn::signaling
{

class TaClosedLoop
{
  public:
    using Emit = std::function<void(const std::string &)>;

    TaClosedLoop(const SignalingConfig &cfg, EventBus &bus, Emit emit, uint64_t seed = 0);

    // Seed UE-side autonomous estimate from the RAR-measured TA.
    void onRachIndication(const EvRachIndication &ind);

    // Each tick: refresh the UE autonomous estimate (with Gaussian noise vs
    // ground truth), and if the MAC CE period has elapsed compute the gNB
    // residual and emit a 6-bit step.
    void tick(int64_t now_ms, const NtnDerived &derived);

    [[nodiscard]] double trackingErrUs() const { return m_tracking_err_us; }
    [[nodiscard]] double taUeMs() const { return m_ta_auto_ms + m_ta_ce_ms; }
    [[nodiscard]] double taAutoMs() const { return m_ta_auto_ms; }
    [[nodiscard]] double taCeMs() const { return m_ta_ce_ms; }

  private:
    const SignalingConfig &m_cfg;
    EventBus &m_bus;
    Emit m_emit;
    std::mt19937_64 m_rng;

    bool m_seeded{false};
    double m_ta_auto_ms{0.0};        // UE autonomous estimate (refreshed each tick)
    double m_ta_ce_ms{0.0};          // accumulated MAC CE corrections
    double m_tracking_err_us{0.0};
    int64_t m_lastCeMs{0};
};

} // namespace ntn::signaling
