//
// RACH FSM. See rach_fsm.hpp.
//

#include "rach_fsm.hpp"
#include "oai_log_format.hpp"

namespace ntn::signaling
{

const char *rachStateName(RachState s)
{
    switch (s)
    {
    case RachState::Idle: return "Idle";
    case RachState::PrachSent: return "PrachSent";
    case RachState::RarWait: return "RarWait";
    case RachState::Msg3Sent: return "Msg3Sent";
    case RachState::CrWait: return "CrWait";
    case RachState::Connected: return "Connected";
    case RachState::Failed: return "Failed";
    }
    return "?";
}

RachFsm::RachFsm(const SignalingConfig &cfg, EventBus &bus, TimerWheel &timers, Emit emit, int ueId, uint64_t seed)
    : m_cfg{cfg}, m_bus{bus}, m_timers{timers}, m_emit{std::move(emit)}, m_ueId{ueId}, m_rng{seed ? seed : 0xC0FFEEull}
{
}

void RachFsm::trigger(int64_t now_ms, const Inputs &in)
{
    if (m_state != RachState::Idle && m_state != RachState::Failed)
        return;
    m_in = in;
    m_state = RachState::Idle;
    m_attempt = 0;
    m_powerRampDb = 0.0;
    m_lastTriggerMs = now_ms;
    sendPrach(now_ms);
}

void RachFsm::sendPrach(int64_t now_ms)
{
    m_attempt++;
    // Preamble index: uniform [0, 64). Single-UE always wins; multi-UE uses tiebreak in judgeContentionWin.
    std::uniform_int_distribution<int> d(0, 63);
    m_preambleIndex = d(m_rng);
    const auto fs = frameSlotFromMs(now_ms);
    const double basePower = -86.0; // typical PUSCH max - typical pathloss; nominal "transmit dBm"
    const double txPower = basePower + m_powerRampDb;
    m_emit(oai::prachTx(m_ueId, fs, m_preambleIndex, txPower, m_attempt, m_cfg.preambleTransMax));
    m_emit(oai::prachPlace(m_ueId, fs, m_preambleIndex, /*prachPos=*/728));
    m_state = RachState::RarWait;

    const int64_t fire = now_ms + m_cfg.ra_response_window_ms;
    m_pending = m_timers.schedule(fire, [this, fire] { onRarWindowExpire(fire); });
}

bool RachFsm::judgeRarSuccess() const
{
    // (a) link power adequacy: incoming pseudo_dbm + ramp must clear gNB threshold
    const double effectiveRx = m_in.pseudo_dbm + m_powerRampDb;
    if (effectiveRx < m_cfg.rar_rx_threshold_dbm)
        return false;
    // (b) RAR window vs round-trip: NTN-specific. Window must cover 2*prop_delay + small slack.
    const double required = 2.0 * m_in.prop_delay_ms + m_cfg.prop_delay_window_slack_ms;
    if (static_cast<double>(m_cfg.ra_response_window_ms) < required)
        return false;
    // (c) PHY SNR gate (Step 2): the gNB receiver must clear an SNR threshold.
    if (m_in.snr_db + m_powerRampDb < m_cfg.rar_snr_threshold_db)
        return false;
    return true;
}

bool RachFsm::judgeContentionWin() const
{
    if (m_in.n_contenders <= 1)
        return true;
    // Other UEs each pick a preamble uniformly from [0,64). With n contenders we
    // draw n-1 other preambles; if any equals ours, contention. Tiebreak: ue with
    // smaller (ueId * preambleIndex) wins — deterministic per UE/seed.
    std::uniform_int_distribution<int> d(0, 63);
    bool collision = false;
    auto rng = m_rng; // copy to keep tiebreak reproducible without spending state
    for (int k = 0; k < m_in.n_contenders - 1; ++k)
    {
        if (d(rng) == m_preambleIndex)
        {
            collision = true;
            break;
        }
    }
    if (!collision)
        return true;
    // tiebreak: lowest ue id wins; we are ueId, opponents notionally have id > 0
    return m_ueId == 0;
}

void RachFsm::onRarWindowExpire(int64_t scheduled_now_ms)
{
    if (m_state != RachState::RarWait)
        return;
    if (judgeRarSuccess())
    {
        // Msg2 decoded
        m_emit(oai::phyRarMsg2Decoded(m_ueId, /*raRnti=*/0x003b));
        const int rapid = m_preambleIndex;
        m_emit(oai::foundRarRapid(m_ueId, rapid));
        // Msg3 transmission scheduled
        const int64_t msg3At = scheduled_now_ms + m_cfg.msg3_window_ms;
        m_state = RachState::Msg3Sent;
        m_pending = m_timers.schedule(msg3At, [this, msg3At] { onMsg3WindowExpire(msg3At); });
        return;
    }
    // RAR failed: emit, ramp, retry
    m_emit(oai::macRarFailed(m_ueId));
    m_powerRampDb += m_cfg.power_ramping_step_db;
    if (m_attempt >= m_cfg.preambleTransMax)
    {
        m_emit(oai::raFailedTransMax(m_ueId, m_cfg.preambleTransMax));
        m_state = RachState::Failed;
        m_bus.publish(EvRaFailed{m_attempt});
        return;
    }
    sendPrach(scheduled_now_ms);
}

void RachFsm::onMsg3WindowExpire(int64_t scheduled_now_ms)
{
    if (m_state != RachState::Msg3Sent)
        return;
    const auto fs = frameSlotFromMs(scheduled_now_ms);
    m_emit(oai::msg3Tx(fs));
    // Contention resolution window starts now
    m_state = RachState::CrWait;
    const int64_t crAt = scheduled_now_ms + m_cfg.cr_window_ms;
    m_pending = m_timers.schedule(crAt, [this, crAt] { onCrWindowExpire(crAt); });
}

void RachFsm::onCrWindowExpire(int64_t scheduled_now_ms)
{
    if (m_state != RachState::CrWait)
        return;
    const auto fs = frameSlotFromMs(scheduled_now_ms);
    if (judgeContentionWin())
    {
        m_emit(oai::raSuccess(m_ueId, fs));
        m_state = RachState::Connected;
        m_bus.publish(EvRaSuccess{m_preambleIndex, m_attempt});
        return;
    }
    // CR loss: behave like RAR failure for retry purposes
    m_emit(oai::macRarFailed(m_ueId));
    m_powerRampDb += m_cfg.power_ramping_step_db;
    if (m_attempt >= m_cfg.preambleTransMax)
    {
        m_emit(oai::raFailedTransMax(m_ueId, m_cfg.preambleTransMax));
        m_state = RachState::Failed;
        m_bus.publish(EvRaFailed{m_attempt});
        return;
    }
    sendPrach(scheduled_now_ms);
}

} // namespace ntn::signaling
