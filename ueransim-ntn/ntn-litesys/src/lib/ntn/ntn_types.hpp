//
// Trace-based LEO NTN extension for UERANSIM (ntn-litesys).
//

#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace ntn
{

enum class NtnMode
{
    Transparent,
    Regenerative,
};

enum class TaMode
{
    Precompensate,
    DiagnosticOnly,
};

struct NtnPosition
{
    double x{};
    double y{};
    double z{};
};

struct NtnVelocity
{
    double vx{};
    double vy{};
    double vz{};
};

struct NtnSample
{
    double t_ms{};
    NtnPosition pos{};
    NtnVelocity vel{};
    double delay_ms_csv{};
    double doppler_hz_csv{};
    double distance_km_csv{};
    bool has_delay{};
    bool has_doppler{};
    bool has_distance{};
};

struct NtnTraceRef
{
    std::string file;
    int64_t startUnixMs{};
};

struct NtnTaConfig
{
    TaMode mode{TaMode::Precompensate};
    int64_t refreshIntervalMs{1000};
};

// Log-normal shadow fading (AR(1), Gudmundson model).
// sigmaDb <= 0 disables the random term (purely deterministic path loss).
struct NtnChannelConfig
{
    double shadowSigmaDb{0.0};
    int64_t shadowCoherenceMs{1000};
};

// Default-off, cell-scoped random-access coordination. When enabled at a gNB,
// first cell discovery is withheld until this coordinator grants the UE.
struct NtnAccessConfig
{
    bool enabled{false};
    int64_t activationUnixMs{};
    int occasionPeriodMs{10};
    int preambleCount{64};
    int preambleTransMax{6};
    int backoffMinMs{20};
    int backoffMaxMs{80};
    uint64_t seed{0x5a17c0deULL};
    int forcedPreamble{-1}; // validation/sensitivity runs only; -1 selects normally
};

// Default-off RLS-equivalent break-before-make serving-cell transition.
// Before the epoch both endpoints are probed so the target access coordinator
// can be primed; after the epoch only the target remains visible to the UE.
struct NtnMobilityConfig
{
    bool enabled{false};
    int64_t triggerUnixMs{};
    std::string sourceGnb;
    std::string targetGnb;
};

// Lightweight NTN signaling FSM configuration.
// All timers are wall-clock ms. dB thresholds compare against NtnDerived.pseudo_dbm.
struct SignalingConfig
{
    bool enabled{false};

    // RACH FSM (NTN-extended windows; terrestrial defaults are too tight for
    // a ~40 ms LEO RTT — see 3GPP TS 38.331 NTN amendments).
    int preambleTransMax{6};
    int ra_response_window_ms{160};
    int msg3_window_ms{80};
    int cr_window_ms{160};
    double power_ramping_step_db{2.0};
    double rar_rx_threshold_dbm{-115.0};
    double prop_delay_window_slack_ms{4.0};

    // RRC FSM
    int t300_ms{4000};
    int t310_ms{2000};
    int n310{6};
    int n311{2};
    double qout_threshold_dbm{-110.0};
    double qin_threshold_dbm{-100.0};
    int sib19_period_ms{2500};
    int t430_ms{5000};
    int reconfig_period_ms{30000};   // periodic measurement reconfig

    // NAS FSM
    int t3510_ms{15000};              // registration request retransmit
    int t3516_ms{15000};              // auth retransmit
    int auth_request_delay_ms{200};   // simulated AMF response delay (additive on top of prop_delay)
    int pdu_session_delay_ms{500};

    // Coupling: NTN timers scaled with prop_delay
    double timer_scale_per_prop_ms{2.0}; // T_eff = T_base + scale * prop_delay

    // PHY layer (Step 1): link budget + CSI reporting
    double bw_hz{20e6};         // channel bandwidth used for thermal-noise floor
    double nf_db{7.0};          // UE noise figure
    double tx_power_dbm{23.0};  // nominal UE TX power (informational only)
    int csi_period_ms{200};     // CSI / RSRP report cadence
    double qout_rsrp_dbm{-115.0}; // RLF Qout threshold on RSRP
    double qin_rsrp_dbm{-110.0};  // RLF Qin recovery threshold
    int default_mcs{2};           // low MCS so BLER ∈ [0.05, 0.3] at NTN-LEO SNR

    // MAC PRACH (Step 2)
    double rar_snr_threshold_db{-3.0};
    int sigma_ta_ns{200};

    // MAC HARQ (Step 3)
    int harq_processes{8};
    int harq_rtt_ms{8};
    int max_retx{4};

    // TA closed loop (Step 4). Period 100 ms keeps the 6-bit MAC CE within
    // its ±31×0.521 µs range under typical LEO drift (~40 µs/s). The UE
    // autonomous TA estimate is modelled as ground truth + N(0, sigma)
    // (UE position uncertainty + SIB19 ephemeris staleness).
    int ta_ce_period_ms{100};
    double sigma_ta_estimate_us{2.0};

    // Conditional Handover (Step 5)
    double cho_hys_db{2.0};
    double cho_off_db{3.0};
    int cho_ttt_ms{640};

    // RLC stub (parity logging only)
    int rlc_log_period_ms{2000};
};

struct NtnConfig
{
    bool enabled{}; // NOTE(bxhu): NTN flag
    NtnMode mode{NtnMode::Transparent};
    NtnTraceRef trace;
    NtnPosition ue{};
    std::optional<NtnPosition> gnb;
    NtnTaConfig ta{};
    NtnChannelConfig channel{};
    NtnAccessConfig access{};
    NtnMobilityConfig mobility{};
    double carrierHz{2.5e9};
    SignalingConfig signaling{};
};

struct NtnDerived
{
    double dist_ue_sat_m{};
    double dist_sat_gnb_m{};
    double service_delay_ms{};
    double feeder_delay_ms{};
    double prop_delay_ms{};

    double f_doppler_ue_sat_hz{};
    double f_doppler_sat_gnb_hz{};
    double f_doppler_total_hz{};

    double N_UE_TA_adj_ms{};
    double N_common_ta_adj_ms{};
    double N_common_ta_drift_us_per_s{};
    double N_common_ta_drift_variant_us_per_s2{};
    double total_ta_ms{};

    double applied_ta_ms{};
    double effective_delay_ms{};

    double pseudo_dbm{};
    double snr_db{};
};

struct TimeSnapshot
{
    int64_t wall_clock_unix_ms{};
    int64_t wall_clock_monotonic_ms{};
    int64_t virtual_time_ms{};
    int64_t trace_start_unix_ms{};
    int64_t trace_sample_idx{};
    double trace_sample_t_ms{};
    double interp_frac{};
    int64_t process_uptime_ms{};
    int64_t cee_equivalent_age_ms{};
    double sched_drift_max_ms{};
    double clock_skew_ms{};
};

} // namespace ntn
