//
// RRC FSM. See rrc_fsm.hpp.
//

#include "rrc_fsm.hpp"
#include "oai_log_format.hpp"

#include <algorithm>

namespace ntn::signaling
{

const char *rrcStateName(RrcState s)
{
    switch (s)
    {
    case RrcState::Idle: return "Idle";
    case RrcState::SiAcquiring: return "SiAcquiring";
    case RrcState::Connecting: return "Connecting";
    case RrcState::Connected: return "Connected";
    case RrcState::Releasing: return "Releasing";
    }
    return "?";
}

RrcFsm::RrcFsm(const SignalingConfig &cfg, EventBus &bus, TimerWheel &timers, Emit emit, int ueId)
    : m_cfg{cfg}, m_bus{bus}, m_timers{timers}, m_emit{std::move(emit)}, m_ueId{ueId}
{
}

int RrcFsm::scaledTimer(int base_ms) const
{
    return base_ms + static_cast<int>(m_cfg.timer_scale_per_prop_ms * m_lastPropDelayMs);
}

void RrcFsm::onCellSync(int64_t now_ms, int cellId)
{
    if (m_siAcquired)
        return;
    m_cellId = cellId;
    m_state = RrcState::SiAcquiring;
    const auto fs = frameSlotFromMs(now_ms);
    // logging
    m_emit(oai::ueDecodingSi(m_ueId, fs));
    m_emit(oai::sib1Decoded());
    m_emit(oai::sib2Found());
    m_emit(oai::sib19Found());
    m_emit(oai::sib19TimerLine(m_cfg.t430_ms, m_cfg.sib19_period_ms));
    m_siAcquired = true;
    // update SIB-19 in period `now_ms`
    scheduleSib19Refresh(now_ms);
}

void RrcFsm::scheduleSib19Refresh(int64_t now_ms)
{
    if (m_sib19Id != TimerWheel::kInvalid)
        m_timers.cancel(m_sib19Id);
    const int64_t fire = now_ms + m_cfg.sib19_period_ms;
    m_sib19Id = m_timers.schedule(fire, [this, fire] { onSib19Refresh(fire); });
}

void RrcFsm::onSib19Refresh(int64_t now_ms)
{
    if (!m_siAcquired)
        return;
    m_emit(oai::sib19Found());
    m_emit(oai::sib19TimerLine(m_cfg.t430_ms, m_cfg.sib19_period_ms));
    scheduleSib19Refresh(now_ms);
}

void RrcFsm::onCsiIndication(int64_t now_ms, const EvCsiIndication &ind, double prop_delay_ms)
{
    // PHY-driven path. Use RSRP from the link budget against rsrp Qout/Qin
    // thresholds rather than the raw pseudo_dbm thresholds.
    m_lastPseudoDbm = ind.rsrpDbm;
    m_lastPropDelayMs = prop_delay_ms;

    if (m_state != RrcState::Connected)
        return;

    if (ind.rsrpDbm < m_cfg.qout_rsrp_dbm)
    {
        m_n311 = 0;
        m_n310++;
        m_emit(oai::n310Increment(m_n310, m_cfg.n310));
        if (m_n310 >= m_cfg.n310 && !m_t310Active)
        {
            m_emit(oai::t310Started());
            m_t310Active = true;
            const int t310 = scaledTimer(m_cfg.t310_ms);
            m_t310Id = m_timers.schedule(now_ms + t310, [this] { onT310Expire(); });
        }
    }
    else if (ind.rsrpDbm > m_cfg.qin_rsrp_dbm)
    {
        if (m_t310Active)
        {
            m_n311++;
            if (m_n311 >= m_cfg.n311)
            {
                m_timers.cancel(m_t310Id);
                m_t310Active = false;
                m_n310 = 0;
                m_n311 = 0;
            }
        }
        else
        {
            m_n310 = 0;
        }
    }
}

void RrcFsm::onLinkSnapshot(int64_t now_ms, double pseudo_dbm, double prop_delay_ms)
{
    m_lastPseudoDbm = pseudo_dbm;
    m_lastPropDelayMs = prop_delay_ms;

    if (m_state != RrcState::Connected)
        return;

    if (pseudo_dbm < m_cfg.qout_threshold_dbm)
    {
        m_n311 = 0;
        m_n310++;
        m_emit(oai::n310Increment(m_n310, m_cfg.n310));
        if (m_n310 >= m_cfg.n310 && !m_t310Active)
        {
            m_emit(oai::t310Started());
            m_t310Active = true;
            const int t310 = scaledTimer(m_cfg.t310_ms);
            m_t310Id = m_timers.schedule(now_ms + t310, [this] { onT310Expire(); });
        }
    }
    else if (pseudo_dbm > m_cfg.qin_threshold_dbm)
    {
        if (m_t310Active)
        {
            m_n311++;
            if (m_n311 >= m_cfg.n311)
            {
                // T310 cancelled by recovery
                m_timers.cancel(m_t310Id);
                m_t310Active = false;
                m_n310 = 0;
                m_n311 = 0;
            }
        }
        else
        {
            m_n310 = 0;
        }
    }
}

void RrcFsm::onRaSuccess(int64_t now_ms)
{
    if (m_state == RrcState::Connected || m_state == RrcState::Connecting)
        return;
    m_state = RrcState::Connecting;
    // T300: wait for RRCSetup; if it doesn't arrive, retry.
    const int t300 = scaledTimer(m_cfg.t300_ms);
    m_t300Id = m_timers.schedule(now_ms + t300, [this] { onT300Expire(); });
    emitRrcSetupSequence(now_ms);
}

void RrcFsm::onRaFailed(int64_t /*now_ms*/)
{
    // Stay in Idle. NAS layer will retry attach which re-triggers RACH.
    m_state = RrcState::Idle;
}

void RrcFsm::emitRrcSetupSequence(int64_t now_ms)
{
    // Successful RRCSetup arrives via DL-CCCH within T300.
    m_emit(oai::rrcSetupReceived(m_ueId));
    m_emit(oai::rrcSetupCompleteGen(m_ueId, /*bytes=*/33));
    m_emit(oai::rrcStateConnected());
    if (m_t300Id != TimerWheel::kInvalid)
    {
        m_timers.cancel(m_t300Id);
        m_t300Id = TimerWheel::kInvalid;
    }
    m_state = RrcState::Connected;
    m_bus.publish(EvRrcConnected{});
    // Periodic reconfiguration cadence
    scheduleReconfig(now_ms);
}

void RrcFsm::scheduleReconfig(int64_t now_ms)
{
    if (m_reconfigId != TimerWheel::kInvalid)
        m_timers.cancel(m_reconfigId);
    const int64_t fire = now_ms + m_cfg.reconfig_period_ms;
    m_reconfigId = m_timers.schedule(fire, [this, fire] { onReconfig(fire); });
}

void RrcFsm::onReconfig(int64_t now_ms)
{
    if (m_state != RrcState::Connected)
        return;
    m_emit(oai::rrcReconfRadioBearer());
    m_emit(oai::rrcReconfMeasurement());
    m_emit(oai::rrcReconfNtnConfig());
    m_emit(oai::rrcReconfCompleteGen(/*bytes=*/2));
    scheduleReconfig(now_ms);
}

void RrcFsm::onT300Expire()
{
    if (m_state != RrcState::Connecting)
        return;
    m_emit(oai::t300Expired());
    m_state = RrcState::Idle;
    // NAS layer should retry registration which will re-trigger RACH.
}

void RrcFsm::onT310Expire()
{
    if (!m_t310Active)
        return;
    m_emit(oai::t310Expired());
    m_emit(oai::rlfDetected());
    m_t310Active = false;
    m_n310 = 0;
    m_bus.publish(EvRlfDetected{});
    releaseConnection(0 /*now unused*/, "rrc-connection-failure");
}

void RrcFsm::releaseConnection(int64_t /*now_ms*/, const std::string &cause)
{
    if (m_state == RrcState::Connected || m_state == RrcState::Connecting)
    {
        m_emit(oai::rrcReleaseReceived(cause));
        m_emit(oai::rrcStateIdle());
        m_state = RrcState::Idle;
        if (m_reconfigId != TimerWheel::kInvalid)
        {
            m_timers.cancel(m_reconfigId);
            m_reconfigId = TimerWheel::kInvalid;
        }
        m_bus.publish(EvRrcReleased{cause});
    }
}

void RrcFsm::onHandoverCommand(int64_t now_ms, int targetCellId)
{
    m_emit(oai::rrcHandoverCommand(targetCellId));
    releaseConnection(now_ms, "cho-exec");
    m_cellId = targetCellId;
    m_siAcquired = false;
}

void RrcFsm::requestAttach(int64_t /*now_ms*/)
{
    // Bookkeeping hook for NAS layer: in this lightweight implementation, we
    // treat NAS's attach request as already implicit in the RACH trigger,
    // so this function is a no-op. Reserved for future extension where NAS
    // can request reconfiguration mid-connection.
}

} // namespace ntn::signaling
