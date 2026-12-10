//
// Trace-based LEO NTN extension for UERANSIM (ntn-litesys).
//

#pragma once

#include "ntn_interp.hpp"
#include "ntn_trace.hpp"
#include "ntn_types.hpp"

#include <chrono>
#include <cstdint>
#include <string>

namespace ntn
{

struct NtnShadowState
{
    double last_sample_db{0.0};
    int64_t last_update_ms{-1};
    uint64_t seed{0};
    bool seeded{false};
};

struct NtnLinkState
{
    double applied_ta_ms{};
    int64_t last_refresh_wall_ms{-1};
    double last_N_common_ta_adj_ms{};
    int64_t last_N_common_wall_ms{-1};
    NtnShadowState shadow{};
};

class NtnRuntime
{
  public:
    void initialize(const NtnConfig &config, const std::string &configDir);

    [[nodiscard]] bool enabled() const { return m_config.enabled; }
    [[nodiscard]] const NtnConfig &config() const { return m_config; }
    [[nodiscard]] const NtnTrace &trace() const { return m_trace; }
    [[nodiscard]] int64_t startUnixMs() const { return m_config.trace.startUnixMs; }
    [[nodiscard]] int64_t processStartUnixMs() const { return m_processStartUnixMs; }

    [[nodiscard]] int64_t wallClockUnixMs() const;
    [[nodiscard]] int64_t monotonicMs() const;

    [[nodiscard]] InterpResult interpolateAt(int64_t wall_unix_ms) const;
    [[nodiscard]] InterpResult nowInterp() const;
    [[nodiscard]] NtnSample nowSample() const;

    [[nodiscard]] double traceEndMs() const;
    [[nodiscard]] bool isExhausted(int64_t wall_unix_ms) const;

    [[nodiscard]] TimeSnapshot timeSnapshot(const InterpResult &interp) const;
    [[nodiscard]] TimeSnapshot timeSnapshotNow() const;

    NtnDerived deriveForLink(const NtnPosition &ue_pos, const NtnPosition &gnb_pos_static,
                             const NtnSample &sat_now, int64_t wall_unix_ms, NtnLinkState &state,
                             uint64_t link_seed = 0) const;

    [[nodiscard]] double effectiveDelayMsFromDerived(const NtnDerived &d) const;

  private:
    NtnConfig m_config{};
    NtnTrace m_trace{};
    int64_t m_processStartUnixMs{};
    std::chrono::steady_clock::time_point m_processStartSteady{};
};

void refreshTaIfDue(NtnLinkState &state, const NtnTaConfig &cfg, int64_t wall_unix_ms,
                    double N_UE_TA_adj_ms_now, double N_common_ta_adj_ms_now);

void applyLinkState(NtnDerived &derived, const NtnLinkState &state, const NtnTaConfig &cfg,
                    int64_t wall_unix_ms);

} // namespace ntn
