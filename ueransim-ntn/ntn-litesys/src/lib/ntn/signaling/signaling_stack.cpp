//
// SignalingStack. See signaling_stack.hpp.
//

#include "signaling_stack.hpp"
#include "oai_log_format.hpp"

#include <algorithm>

namespace ntn::signaling
{

SignalingStack::SignalingStack(const SignalingConfig &cfg, Sink sink, int ueId, uint64_t seed)
    : m_cfg{cfg}, m_sink{std::move(sink)}, m_ueId{ueId},
      m_rach{m_cfg, m_bus, m_timers, m_sink, ueId, seed},
      m_rrc{m_cfg, m_bus, m_timers, m_sink, ueId},
      m_nas{m_cfg, m_bus, m_timers, m_sink, ueId},
      m_phy{m_cfg, m_bus, ueId, seed ^ 0xA5A5A5A5ull},
      m_macPrach{m_cfg, m_bus, seed ^ 0x1357BD13ull},
      m_harqUl{m_cfg, m_bus, m_timers, m_sink, /*ulNotDl=*/true},
      m_harqDl{m_cfg, m_bus, m_timers, m_sink, /*ulNotDl=*/false},
      m_ta{m_cfg, m_bus, m_sink, seed ^ 0x7AC10AAEull},
      m_cho{m_cfg, m_bus, m_sink}
{
    m_bus.subscribe([this](const Event &e) { onEvent(e); });
}

void SignalingStack::onEvent(const Event &e)
{
    if (std::holds_alternative<EvRaSuccess>(e))
    {
        m_rrc.onRaSuccess(m_lastWallMs);
    }
    else if (std::holds_alternative<EvRaFailed>(e))
    {
        m_rrc.onRaFailed(m_lastWallMs);
    }
    else if (std::holds_alternative<EvRrcConnected>(e))
    {
        m_nas.onRrcConnected(m_lastWallMs);
    }
    else if (std::holds_alternative<EvRrcReleased>(e))
    {
        m_nas.onRrcReleased(m_lastWallMs);
    }
    else if (std::holds_alternative<EvCsiIndication>(e))
    {
        const auto &ind = std::get<EvCsiIndication>(e);
        m_rrc.onCsiIndication(m_lastWallMs, ind, m_lastPropDelayMs);
        m_sink(oai::phyCsi(ind.cellId, ind.cqi, ind.snrDb, ind.rsrpDbm));
    }
    else if (std::holds_alternative<EvRsrpReport>(e))
    {
        const auto &r = std::get<EvRsrpReport>(e);
        m_sink(oai::phyRsrp(r.cellId, r.rsrpDbm, r.rsrqDb));
        m_cho.onRsrpReport(m_lastWallMs, r);
    }
    else if (std::holds_alternative<EvRachIndication>(e))
    {
        const auto &ri = std::get<EvRachIndication>(e);
        m_sink(oai::macRachIndication(ri.rapid, ri.taMeasNs, ri.snrDb, ri.attempt));
        m_ta.onRachIndication(ri);
    }
    else if (std::holds_alternative<EvCrcIndication>(e))
    {
        const auto &ci = std::get<EvCrcIndication>(e);
        if (ci.ulNotDl)
            m_harqUl.onCrcIndication(m_lastWallMs, ci);
        else
            m_harqDl.onCrcIndication(m_lastWallMs, ci);
    }
    else if (std::holds_alternative<EvHandoverCommand>(e))
    {
        const auto &h = std::get<EvHandoverCommand>(e);
        m_rrc.onHandoverCommand(m_lastWallMs, h.targetCellId);
    }
}

// NOTE(bxhu): core func for shadow protocol stack updating
void SignalingStack::tick(int64_t now_wall_ms, const NtnDerived *derived)
{
    if (!m_cfg.enabled)
        return;
    m_lastWallMs = now_wall_ms;

    if (derived)
    {
        m_lastPropDelayMs = derived->prop_delay_ms;
        // 1. PHY: CSI / RSRP indications when due.
        if (m_cellId >= 0)
            m_phy.tickDl(now_wall_ms, *derived, m_cellId);
        m_phy.tickUl(now_wall_ms, *derived);
        // 2. RACH inputs include SNR (used by judgeRarSuccess).
        RachFsm::Inputs in;
        in.pseudo_dbm = derived->pseudo_dbm;
        in.prop_delay_ms = derived->prop_delay_ms;
        in.snr_db = derived->snr_db;
        in.n_contenders = 1;
        m_rach.updateInputs(in);
        // 3. TA closed loop.
        m_ta.tick(now_wall_ms, *derived);
        // 4. CHO evaluator background tick.
        m_cho.tick(now_wall_ms);
        // 5. Legacy NAS link snapshot (prop-delay-driven NTN timer scaling).
        m_nas.onLinkSnapshot(derived->prop_delay_ms);
    }

    emitRlcStubIfDue(now_wall_ms);

    // 6. Time wheel + bus drain.
    m_timers.tick(now_wall_ms);
    m_bus.drain();
}

void SignalingStack::onCellSync(int64_t now_wall_ms, int cellId, double pseudo_dbm, double prop_delay_ms)
{
    if (!m_cfg.enabled)
        return;
    // NOBUG(bxhu): ONLY works for first time connection
    if (m_attached)
        return;

    // 1. Update connected cell id
    m_attached = true;
    m_lastWallMs = now_wall_ms;
    m_cellId = cellId;
    m_lastPropDelayMs = prop_delay_ms;
    // 2. Update CHO state
    m_cho.setServingCell(cellId);
    // 3. RRC, especially update SIB-x
    m_rrc.onCellSync(now_wall_ms, cellId);
    // 4. PRACH
    RachFsm::Inputs in;
    in.pseudo_dbm = pseudo_dbm;
    in.prop_delay_ms = prop_delay_ms;
    // First sync — no derived SNR yet, default Inputs.snr_db (20 dB) keeps RACH gate open.
    in.n_contenders = 1;
    m_rach.trigger(now_wall_ms, in);
    // 5. TA seed
    m_macPrach.onPrachTx(now_wall_ms, m_rach.preambleIndex(), /*attempt=*/1, in.snr_db, prop_delay_ms);

    m_bus.drain();
    
    /* After this:
    * RRC: SiAcquiring, log SIB1/SIB2/SIB19 already
    * RACH: RarWait
    * TA: seed already
    * NAS: still closed
    */
}

void SignalingStack::onHarqFeedback(int harqPid, bool ack, uint32_t pduId)
{
    if (!m_cfg.enabled)
        return;
    EvCrcIndication ci{harqPid, ack, /*ulNotDl=*/true, pduId};
    m_bus.publish(ci);
    m_bus.drain();
}

int SignalingStack::allocateUlHarq(int64_t now_wall_ms, uint32_t pduId, uint32_t bytes)
{
    if (!m_cfg.enabled)
        return -1;
    m_rlcSdus++;
    m_rlcBytes += bytes;
    return m_harqUl.allocate(now_wall_ms, pduId);
}

void SignalingStack::emitRlcStubIfDue(int64_t now_ms)
{
    const int period = std::max(1, m_cfg.rlc_log_period_ms);
    if (m_lastRlcLogMs != 0 && (now_ms - m_lastRlcLogMs) < period)
        return;
    m_lastRlcLogMs = now_ms;
    if (m_rlcSdus > 0)
        m_sink(oai::rlcUmTraffic(m_rlcSdus, m_rlcBytes));
}

} // namespace ntn::signaling
