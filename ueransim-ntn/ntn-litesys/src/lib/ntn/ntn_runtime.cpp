//
// Trace-based LEO NTN extension for UERANSIM (ntn-litesys).
//

#include "ntn_runtime.hpp"

#include "../cee_lite/cee_lite_client.hpp"
#include "ntn_geometry.hpp"
#include "signaling/phy_link_budget.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <random>
#include <stdexcept>

namespace ntn
{

static int64_t nowUnixMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

void NtnRuntime::initialize(const NtnConfig &config, const std::string &configDir)
{
    m_config = config;
    if (!m_config.enabled)
        return;
    if (m_config.trace.file.empty())
        throw std::runtime_error("NTN runtime: trace.file is empty");
    if (m_config.trace.startUnixMs <= 0)
        throw std::runtime_error("NTN runtime: trace.startUnixMs must be positive");

    if (cee_lite::isEnabled())
    {
        // Daemon supplies samples; skip per-process trace parsing.
    }
    else
    {
        const std::string resolved = resolveTracePath(configDir, m_config.trace.file);
        m_trace.loadFromFile(resolved);
    }

    m_processStartUnixMs = nowUnixMs();
    m_processStartSteady = std::chrono::steady_clock::now();
}

int64_t NtnRuntime::wallClockUnixMs() const
{
    return nowUnixMs();
}

int64_t NtnRuntime::monotonicMs() const
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now() - m_processStartSteady).count();
}

InterpResult NtnRuntime::interpolateAt(int64_t wall_unix_ms) const
{
    if (cee_lite::isEnabled())
    {
        InterpResult r;
        int64_t shm_start = 0;
        if (cee_lite::readWithRetry(r, shm_start))
        {
            (void)wall_unix_ms; // sample is daemon-current; no per-call interpolation
            return r;
        }

        // SHM read failed: fall through to local interp (zero sample),
        // and emit a rate-limited warning so a stuck daemon is visible.
        static std::atomic<uint64_t> g_fail_total{0};
        static std::atomic<int64_t> g_last_warn_ms{0};
        const uint64_t total = g_fail_total.fetch_add(1, std::memory_order_relaxed) + 1;
        const int64_t last = g_last_warn_ms.load(std::memory_order_relaxed);
        if (total == 1 || (wall_unix_ms - last) >= 1000)
        {
            g_last_warn_ms.store(wall_unix_ms, std::memory_order_relaxed);
            std::fprintf(stderr,
                         "[NTN][cee_lite][WARN] SHM read failed (total=%llu); "
                         "falling back to local interp (zero sample). "
                         "Is ntn_cee_lite daemon alive?\n",
                         static_cast<unsigned long long>(total));
        }
    }
    const double virt_ms = static_cast<double>(std::max<int64_t>(0, wall_unix_ms - m_config.trace.startUnixMs));
    return interpolate(m_trace, virt_ms);
}

InterpResult NtnRuntime::nowInterp() const
{
    return interpolateAt(wallClockUnixMs());
}

double NtnRuntime::traceEndMs() const
{
    return m_trace.empty() ? 0.0 : m_trace.lastTimeMs();
}

bool NtnRuntime::isExhausted(int64_t wall_unix_ms) const
{
    if (!m_config.enabled || m_trace.empty())
        return false;
    const double virt_ms = static_cast<double>(wall_unix_ms - m_config.trace.startUnixMs);
    return virt_ms > m_trace.lastTimeMs();
}

NtnSample NtnRuntime::nowSample() const
{
    return nowInterp().sample;
}

TimeSnapshot NtnRuntime::timeSnapshot(const InterpResult &interp) const
{
    TimeSnapshot ts{};
    const int64_t wall = wallClockUnixMs();
    ts.wall_clock_unix_ms = wall;
    ts.wall_clock_monotonic_ms = monotonicMs();
    ts.virtual_time_ms = std::max<int64_t>(0, wall - m_config.trace.startUnixMs);
    ts.trace_start_unix_ms = m_config.trace.startUnixMs;
    ts.trace_sample_idx = interp.idx;
    ts.trace_sample_t_ms = interp.sample.t_ms;
    ts.interp_frac = interp.frac;
    ts.process_uptime_ms = ts.wall_clock_monotonic_ms;
    ts.cee_equivalent_age_ms = wall - m_processStartUnixMs;

    const double expected_virt = static_cast<double>(wall - m_config.trace.startUnixMs);
    ts.clock_skew_ms = expected_virt - static_cast<double>(ts.virtual_time_ms);
    ts.sched_drift_max_ms = 0.0;
    return ts;
}

TimeSnapshot NtnRuntime::timeSnapshotNow() const
{
    return timeSnapshot(nowInterp());
}

static double sampleShadowDb(NtnShadowState &sh, const NtnChannelConfig &ch, int64_t wall_unix_ms,
                             uint64_t link_seed)
{
    if (ch.shadowSigmaDb <= 0.0)
        return 0.0;

    if (!sh.seeded)
    {
        // Mix link_seed with a constant to avoid zero-seed degeneracy.
        sh.seed = link_seed ^ 0x9E3779B97F4A7C15ULL;
        sh.seeded = true;
    }

    // Gudmundson AR(1): X_n = rho * X_{n-1} + sqrt(1 - rho^2) * eps,  rho = exp(-dt/tau).
    // Stationary variance stays sigma^2 regardless of sampling rate.
    std::mt19937_64 rng{sh.seed ^ static_cast<uint64_t>(wall_unix_ms)};
    if (sh.last_update_ms < 0)
    {
        std::normal_distribution<double> N(0.0, ch.shadowSigmaDb);
        sh.last_sample_db = N(rng);
    }
    else
    {
        const double dt = static_cast<double>(wall_unix_ms - sh.last_update_ms);
        const double tau = static_cast<double>(std::max<int64_t>(1, ch.shadowCoherenceMs));
        const double rho = std::exp(-dt / tau);
        const double innov_sigma = ch.shadowSigmaDb * std::sqrt(std::max(0.0, 1.0 - rho * rho));
        std::normal_distribution<double> N(0.0, innov_sigma);
        sh.last_sample_db = rho * sh.last_sample_db + N(rng);
    }
    sh.last_update_ms = wall_unix_ms;
    return sh.last_sample_db;
}

NtnDerived NtnRuntime::deriveForLink(const NtnPosition &ue_pos, const NtnPosition &gnb_pos_static,
                                     const NtnSample &sat_now, int64_t wall_unix_ms, NtnLinkState &state,
                                     uint64_t link_seed) const
{
    // NOTE(bxhu): core for NTN computation
    NtnDerived d = compute_geometry(m_config.mode, ue_pos, gnb_pos_static, sat_now, m_config.carrierHz);

    if (state.last_N_common_wall_ms >= 0)
    {
        const double dt_s = static_cast<double>(wall_unix_ms - state.last_N_common_wall_ms) / 1000.0;
        if (dt_s > 1e-6)
        {
            const double diff_us = (d.N_common_ta_adj_ms - state.last_N_common_ta_adj_ms) * 1000.0;
            d.N_common_ta_drift_us_per_s = diff_us / dt_s;
        }
    }

    refreshTaIfDue(const_cast<NtnLinkState &>(state), m_config.ta, wall_unix_ms, d.N_UE_TA_adj_ms,
                   d.N_common_ta_adj_ms);
    applyLinkState(d, state, m_config.ta, wall_unix_ms);

    const double shadow_db = sampleShadowDb(const_cast<NtnLinkState &>(state).shadow, m_config.channel,
                                            wall_unix_ms, link_seed);
    d.pseudo_dbm = std::clamp(d.pseudo_dbm + shadow_db, -120.0, -25.0);

    // NOTE(bxhu): used for PHY-Lite signaling model
    d.snr_db = signaling::phy_link_budget::snrFromPseudoDbm(d.pseudo_dbm, m_config.signaling.bw_hz,
                                                            m_config.signaling.nf_db);

    const_cast<NtnLinkState &>(state).last_N_common_ta_adj_ms = d.N_common_ta_adj_ms;
    const_cast<NtnLinkState &>(state).last_N_common_wall_ms = wall_unix_ms;

    return d;
}

double NtnRuntime::effectiveDelayMsFromDerived(const NtnDerived &d) const
{
    return d.effective_delay_ms;
}

void refreshTaIfDue(NtnLinkState &state, const NtnTaConfig &cfg, int64_t wall_unix_ms,
                    double N_UE_TA_adj_ms_now, double N_common_ta_adj_ms_now)
{
    const bool first = state.last_refresh_wall_ms < 0;
    const bool due = !first && (wall_unix_ms - state.last_refresh_wall_ms) >= cfg.refreshIntervalMs;
    if (first || due)
    {
        state.applied_ta_ms = N_UE_TA_adj_ms_now + N_common_ta_adj_ms_now;
        state.last_refresh_wall_ms = wall_unix_ms;
    }
}

void applyLinkState(NtnDerived &derived, const NtnLinkState &state, const NtnTaConfig &cfg, int64_t wall_unix_ms)
{
    (void)wall_unix_ms;
    derived.applied_ta_ms = state.applied_ta_ms;

    if (cfg.mode == TaMode::Precompensate)
    {
        const double residual_ms = derived.prop_delay_ms - (state.applied_ta_ms / 2.0);
        derived.effective_delay_ms = std::max(0.0, residual_ms);
    }
    else
    {
        derived.effective_delay_ms = derived.prop_delay_ms;
    }
}

} // namespace ntn
