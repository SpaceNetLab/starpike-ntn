//
// RACH FSM — lightweight 4-step random access state machine.
//
// State transitions are driven by NTN physical inputs (`pseudo_dbm`,
// `prop_delay_ms`) and contention. Probability is used only where it
// represents a genuine modeling unknown (preamble selection within a
// PRACH occasion); the per-attempt success/failure judgement itself is
// deterministic and causal.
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

enum class RachState
{
    Idle,
    PrachSent,
    RarWait,
    Msg3Sent,
    CrWait,
    Connected,
    Failed,
};

class RachFsm
{
  public:
    struct Inputs
    {
        double pseudo_dbm{-100.0};
        double prop_delay_ms{0.0};
        double snr_db{20.0}; // optional SNR gate; defaults to "always pass"
        int n_contenders{1};
    };
    using Emit = std::function<void(const std::string &)>;

    RachFsm(const SignalingConfig &cfg, EventBus &bus, TimerWheel &timers, Emit emit, int ueId, uint64_t seed);

    // Begin a RA procedure (no-op if not in Idle).
    void trigger(int64_t now_ms, const Inputs &in);

    // Update cached link inputs (called whenever a fresh NtnDerived snapshot is available).
    void updateInputs(const Inputs &in) { m_in = in; }

    [[nodiscard]] RachState state() const { return m_state; }
    [[nodiscard]] int attempts() const { return m_attempt; }
    [[nodiscard]] int preambleIndex() const { return m_preambleIndex; }

  private:
    void sendPrach(int64_t now_ms);
    void onRarWindowExpire(int64_t scheduled_now_ms);
    void onMsg3WindowExpire(int64_t scheduled_now_ms);
    void onCrWindowExpire(int64_t scheduled_now_ms);

    bool judgeRarSuccess() const;     // returns false when window/power inadequate
    bool judgeContentionWin() const;  // returns false when collision and we lose tiebreak

    const SignalingConfig &m_cfg;
    EventBus &m_bus;
    TimerWheel &m_timers;
    Emit m_emit;
    int m_ueId;
    std::mt19937_64 m_rng;

    RachState m_state{RachState::Idle};
    Inputs m_in{};
    int m_attempt{0};         // 1..preambleTransMax
    int m_preambleIndex{0};
    double m_powerRampDb{0.0};
    int64_t m_lastTriggerMs{0};
    TimerWheel::Id m_pending{TimerWheel::kInvalid};
};

const char *rachStateName(RachState s);

} // namespace ntn::signaling
