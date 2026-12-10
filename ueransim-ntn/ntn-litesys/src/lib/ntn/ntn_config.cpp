//
// Trace-based LEO NTN extension for UERANSIM (ntn-litesys).
//

#include "ntn_config.hpp"

#include <utils/yaml_utils.hpp>
#include <yaml-cpp/yaml.h>

#include <optional>
#include <stdexcept>

namespace ntn
{

static NtnPosition parsePosition(const YAML::Node &n, const std::string &name)
{
    NtnPosition p{};
    p.x = n["x"] ? n["x"].as<double>() : throw std::runtime_error("NTN: " + name + ".x missing");
    p.y = n["y"] ? n["y"].as<double>() : throw std::runtime_error("NTN: " + name + ".y missing");
    p.z = n["z"] ? n["z"].as<double>() : throw std::runtime_error("NTN: " + name + ".z missing");
    return p;
}

std::string configFileDir(const std::string &configFilePath)
{
    auto pos = configFilePath.find_last_of('/');
    if (pos == std::string::npos)
        return std::string{"."};
    return configFilePath.substr(0, pos);
}

NtnConfig parseNtnConfig(const YAML::Node &root, const std::string &configFilePath)
{
    NtnConfig cfg{};
    if (!root || !yaml::HasField(root, "ntn"))
    {
        cfg.enabled = false;
        return cfg;
    }

    const YAML::Node ntnNode = root["ntn"];

    const std::string mode = yaml::GetString(ntnNode, "mode");
    if (mode == "transparent")
        cfg.mode = NtnMode::Transparent;
    else if (mode == "regenerative")
        cfg.mode = NtnMode::Regenerative;
    else
        throw std::runtime_error("NTN: ntn.mode must be 'transparent' or 'regenerative', got: " + mode);

    yaml::AssertHasField(ntnNode, "trace");
    const YAML::Node traceNode = ntnNode["trace"];
    cfg.trace.file = yaml::GetString(traceNode, "file");
    cfg.trace.startUnixMs = yaml::GetInt64(traceNode, "startUnixMs", std::optional<int64_t>{int64_t{1}}, std::nullopt);

    yaml::AssertHasField(ntnNode, "uePosition");
    cfg.ue = parsePosition(ntnNode["uePosition"], "uePosition");

    const bool hasGnb = yaml::HasField(ntnNode, "gnbPosition");
    if (cfg.mode == NtnMode::Transparent)
    {
        if (!hasGnb)
            throw std::runtime_error("NTN: transparent mode requires ntn.gnbPosition");
        cfg.gnb = parsePosition(ntnNode["gnbPosition"], "gnbPosition");
    }
    else
    {
        if (hasGnb)
            throw std::runtime_error("NTN: regenerative mode must not set ntn.gnbPosition (gNB = satellite)");
    }

    if (yaml::HasField(ntnNode, "ta"))
    {
        const YAML::Node taNode = ntnNode["ta"];
        if (yaml::HasField(taNode, "mode"))
        {
            const std::string tm = yaml::GetString(taNode, "mode");
            if (tm == "precompensate")
                cfg.ta.mode = TaMode::Precompensate;
            else if (tm == "diagnostic_only")
                cfg.ta.mode = TaMode::DiagnosticOnly;
            else
                throw std::runtime_error("NTN: ntn.ta.mode must be 'precompensate' or 'diagnostic_only'");
        }
        if (yaml::HasField(taNode, "refreshIntervalMs"))
            cfg.ta.refreshIntervalMs = yaml::GetInt64(taNode, "refreshIntervalMs",
                                                      std::optional<int64_t>{int64_t{1}},
                                                      std::optional<int64_t>{int64_t{3600000}});
    }

    if (yaml::HasField(ntnNode, "carrierHz"))
        cfg.carrierHz = ntnNode["carrierHz"].as<double>();

    if (yaml::HasField(ntnNode, "channel"))
    {
        const YAML::Node chNode = ntnNode["channel"];
        if (yaml::HasField(chNode, "shadow_sigma_db"))
            cfg.channel.shadowSigmaDb = chNode["shadow_sigma_db"].as<double>();
        if (yaml::HasField(chNode, "shadow_coherence_ms"))
            cfg.channel.shadowCoherenceMs = yaml::GetInt64(chNode, "shadow_coherence_ms",
                                                           std::optional<int64_t>{int64_t{1}},
                                                           std::optional<int64_t>{int64_t{3600000}});
    }

    if (yaml::HasField(ntnNode, "access"))
    {
        const YAML::Node ac = ntnNode["access"];
        NtnAccessConfig &a = cfg.access;
        if (yaml::HasField(ac, "enabled"))
            a.enabled = ac["enabled"].as<bool>();
        if (yaml::HasField(ac, "activation_unix_ms"))
            a.activationUnixMs = ac["activation_unix_ms"].as<int64_t>();
        if (yaml::HasField(ac, "occasion_period_ms"))
            a.occasionPeriodMs = ac["occasion_period_ms"].as<int>();
        if (yaml::HasField(ac, "preamble_count"))
            a.preambleCount = ac["preamble_count"].as<int>();
        if (yaml::HasField(ac, "preamble_trans_max"))
            a.preambleTransMax = ac["preamble_trans_max"].as<int>();
        if (yaml::HasField(ac, "backoff_min_ms"))
            a.backoffMinMs = ac["backoff_min_ms"].as<int>();
        if (yaml::HasField(ac, "backoff_max_ms"))
            a.backoffMaxMs = ac["backoff_max_ms"].as<int>();
        if (yaml::HasField(ac, "seed"))
            a.seed = ac["seed"].as<uint64_t>();
        if (yaml::HasField(ac, "forced_preamble"))
            a.forcedPreamble = ac["forced_preamble"].as<int>();
    }

    if (yaml::HasField(ntnNode, "mobility"))
    {
        const YAML::Node mobility = ntnNode["mobility"];
        NtnMobilityConfig &m = cfg.mobility;
        if (yaml::HasField(mobility, "enabled"))
            m.enabled = mobility["enabled"].as<bool>();
        if (yaml::HasField(mobility, "trigger_unix_ms"))
            m.triggerUnixMs = mobility["trigger_unix_ms"].as<int64_t>();
        if (yaml::HasField(mobility, "source_gnb"))
            m.sourceGnb = yaml::GetString(mobility, "source_gnb");
        if (yaml::HasField(mobility, "target_gnb"))
            m.targetGnb = yaml::GetString(mobility, "target_gnb");
    }

    // NOTE(bxhu): Signaling config for full-stack simulation
    if (yaml::HasField(ntnNode, "signaling"))
    {
        const YAML::Node sg = ntnNode["signaling"];
        SignalingConfig &s = cfg.signaling;
        if (yaml::HasField(sg, "enabled"))
            s.enabled = sg["enabled"].as<bool>();
        if (yaml::HasField(sg, "preamble_trans_max"))
            s.preambleTransMax = sg["preamble_trans_max"].as<int>();
        if (yaml::HasField(sg, "ra_response_window_ms"))
            s.ra_response_window_ms = sg["ra_response_window_ms"].as<int>();
        if (yaml::HasField(sg, "msg3_window_ms"))
            s.msg3_window_ms = sg["msg3_window_ms"].as<int>();
        if (yaml::HasField(sg, "cr_window_ms"))
            s.cr_window_ms = sg["cr_window_ms"].as<int>();
        if (yaml::HasField(sg, "power_ramping_step_db"))
            s.power_ramping_step_db = sg["power_ramping_step_db"].as<double>();
        if (yaml::HasField(sg, "rar_rx_threshold_dbm"))
            s.rar_rx_threshold_dbm = sg["rar_rx_threshold_dbm"].as<double>();
        if (yaml::HasField(sg, "prop_delay_window_slack_ms"))
            s.prop_delay_window_slack_ms = sg["prop_delay_window_slack_ms"].as<double>();
        if (yaml::HasField(sg, "t300_ms"))
            s.t300_ms = sg["t300_ms"].as<int>();
        if (yaml::HasField(sg, "t310_ms"))
            s.t310_ms = sg["t310_ms"].as<int>();
        if (yaml::HasField(sg, "n310"))
            s.n310 = sg["n310"].as<int>();
        if (yaml::HasField(sg, "n311"))
            s.n311 = sg["n311"].as<int>();
        if (yaml::HasField(sg, "qout_threshold_dbm"))
            s.qout_threshold_dbm = sg["qout_threshold_dbm"].as<double>();
        if (yaml::HasField(sg, "qin_threshold_dbm"))
            s.qin_threshold_dbm = sg["qin_threshold_dbm"].as<double>();
        if (yaml::HasField(sg, "sib19_period_ms"))
            s.sib19_period_ms = sg["sib19_period_ms"].as<int>();
        if (yaml::HasField(sg, "t430_ms"))
            s.t430_ms = sg["t430_ms"].as<int>();
        if (yaml::HasField(sg, "reconfig_period_ms"))
            s.reconfig_period_ms = sg["reconfig_period_ms"].as<int>();
        if (yaml::HasField(sg, "t3510_ms"))
            s.t3510_ms = sg["t3510_ms"].as<int>();
        if (yaml::HasField(sg, "t3516_ms"))
            s.t3516_ms = sg["t3516_ms"].as<int>();
        if (yaml::HasField(sg, "auth_request_delay_ms"))
            s.auth_request_delay_ms = sg["auth_request_delay_ms"].as<int>();
        if (yaml::HasField(sg, "pdu_session_delay_ms"))
            s.pdu_session_delay_ms = sg["pdu_session_delay_ms"].as<int>();
        if (yaml::HasField(sg, "timer_scale_per_prop_ms"))
            s.timer_scale_per_prop_ms = sg["timer_scale_per_prop_ms"].as<double>();
        // PHY (Step 1)
        if (yaml::HasField(sg, "bw_hz"))
            s.bw_hz = sg["bw_hz"].as<double>();
        if (yaml::HasField(sg, "nf_db"))
            s.nf_db = sg["nf_db"].as<double>();
        if (yaml::HasField(sg, "tx_power_dbm"))
            s.tx_power_dbm = sg["tx_power_dbm"].as<double>();
        if (yaml::HasField(sg, "csi_period_ms"))
            s.csi_period_ms = sg["csi_period_ms"].as<int>();
        if (yaml::HasField(sg, "qout_rsrp_dbm"))
            s.qout_rsrp_dbm = sg["qout_rsrp_dbm"].as<double>();
        if (yaml::HasField(sg, "qin_rsrp_dbm"))
            s.qin_rsrp_dbm = sg["qin_rsrp_dbm"].as<double>();
        if (yaml::HasField(sg, "default_mcs"))
            s.default_mcs = sg["default_mcs"].as<int>();
        // MAC PRACH (Step 2)
        if (yaml::HasField(sg, "rar_snr_threshold_db"))
            s.rar_snr_threshold_db = sg["rar_snr_threshold_db"].as<double>();
        if (yaml::HasField(sg, "sigma_ta_ns"))
            s.sigma_ta_ns = sg["sigma_ta_ns"].as<int>();
        // HARQ (Step 3)
        if (yaml::HasField(sg, "harq_processes"))
            s.harq_processes = sg["harq_processes"].as<int>();
        if (yaml::HasField(sg, "harq_rtt_ms"))
            s.harq_rtt_ms = sg["harq_rtt_ms"].as<int>();
        if (yaml::HasField(sg, "max_retx"))
            s.max_retx = sg["max_retx"].as<int>();
        // TA loop (Step 4)
        if (yaml::HasField(sg, "ta_ce_period_ms"))
            s.ta_ce_period_ms = sg["ta_ce_period_ms"].as<int>();
        if (yaml::HasField(sg, "sigma_ta_estimate_us"))
            s.sigma_ta_estimate_us = sg["sigma_ta_estimate_us"].as<double>();
        // CHO (Step 5)
        if (yaml::HasField(sg, "cho_hys_db"))
            s.cho_hys_db = sg["cho_hys_db"].as<double>();
        if (yaml::HasField(sg, "cho_off_db"))
            s.cho_off_db = sg["cho_off_db"].as<double>();
        if (yaml::HasField(sg, "cho_ttt_ms"))
            s.cho_ttt_ms = sg["cho_ttt_ms"].as<int>();
        // RLC stub
        if (yaml::HasField(sg, "rlc_log_period_ms"))
            s.rlc_log_period_ms = sg["rlc_log_period_ms"].as<int>();
    }

    (void)configFilePath;
    cfg.enabled = true; // NOTE(bxhu): modify NTN flag
    return cfg;
}

} // namespace ntn
