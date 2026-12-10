//
// PhyLite — statistical PHY layer.
//
// At every CSI reporting instant (`csi_period_ms`) PhyLite consumes the
// current NtnDerived snapshot and publishes:
//
//   * EvCsiIndication{cellId, cqi, snrDb, rsrpDbm}
//   * EvRsrpReport   {cellId, rsrpDbm, rsrqDb}
//
// MCS→BLER is exposed as static helpers (`blerLookup`, `sampleCrc`) so the
// MAC HARQ FSM can drive ACK/NACK decisions for outstanding transport
// blocks. PhyLite owns the PRNG used for Bernoulli draws.
//
// The SNR→CQI quantization follows 3GPP TS 38.214 §5.2.2.1 (CQI table 1
// with QPSK / 16QAM / 64QAM); the formula used here matches the OAI
// integer mapping `(snr_times10 + 640) / 5` clamped to [0, 15].
//

#pragma once

#include "event_bus.hpp"
#include <lib/ntn/ntn_types.hpp>

#include <cstdint>
#include <random>

namespace ntn::signaling
{

class PhyLite
{
  public:
    PhyLite(const SignalingConfig &cfg, EventBus &bus, int ueId, uint64_t seed);

    // Tick the DL direction. Called each RLS loop iteration with the latest
    // NtnDerived snapshot from NtnRuntime. Publishes EvCsiIndication +
    // EvRsrpReport when the configured CSI period has elapsed.
    void tickDl(int64_t now_ms, const NtnDerived &derived, int cellId);

    // Tick the UL direction. Reserved for Step 3 (HARQ); currently a no-op
    // beyond stamping the latest UL SNR for use by future indications.
    void tickUl(int64_t now_ms, const NtnDerived &derived);

    // --- Static helpers -------------------------------------------------

    // SNR (dB) → CQI [0..15], following the OAI integer formula derived from
    // 3GPP TS 38.214 §5.2.2.1 CQI Table 1. Values below SNR=-10 dB map to 0;
    // above SNR=22.6 dB map to 15.
    static int snrToCqi(double snr_db);

    // BLER lookup against the NTN-LEO-NLoS waterfall table.
    // Below `snr_10pct - 2dB` returns 1.0; above `snr_90pct + 2dB` returns 0.0;
    // linear interpolation in between.
    static double blerLookup(int mcs, double snr_db);

    // Bernoulli CRC sampler. Returns true on success (CRC pass).
    bool sampleCrc(double snr_db, int mcs);

    // Synthesize RSRP from pseudo_dbm (received power per resource element).
    // For the trace-driven LEO link we treat pseudo_dbm itself as RSRP since
    // it is already a per-RE received-power proxy after path-loss + shadow.
    static double rsrpFromPseudoDbm(double pseudo_dbm);

    // Approximate RSRQ from CQI (TS 38.215 §5.1.3 approximate mapping).
    static double rsrqFromCqi(int cqi);

    [[nodiscard]] double lastSnrDl() const { return m_lastSnrDl; }
    [[nodiscard]] int lastCqi() const { return m_lastCqi; }

  private:
    const SignalingConfig &m_cfg;
    EventBus &m_bus;
    int m_ueId;
    std::mt19937_64 m_rng;

    int64_t m_lastCsiMs{0};
    double m_lastSnrDl{0.0};
    double m_lastSnrUl{0.0};
    int m_lastCqi{0};
};

} // namespace ntn::signaling
