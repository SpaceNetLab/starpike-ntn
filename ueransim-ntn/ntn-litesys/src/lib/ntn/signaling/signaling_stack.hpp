//
// Container holding the full NTN signaling/PHY/MAC stack and exposing the
// per-tick interface used by `nr::ue::RlsUdpTask`.
//
// Layers (top → bottom):
//   NAS / RRC FSMs        (existing)
//   RACH FSM              (existing, now SNR-aware)
//   MAC: PRACH, HARQ, TA, CHO  (Step 2-5)
//   PHY: PhyLite          (Step 1)
//
// Tick order each RLS loop iteration:
//   1. PHY (DL/UL) → CSI / RSRP indications
//   2. MAC modules tick → MAC CE TA, CHO re-eval
//   3. Existing TimerWheel ticks (RACH/RRC/NAS timers, HARQ retx)
//   4. EventBus drain → handlers dispatch
//
// Lifecycle:
//   1. RlsUdpTask constructs SignalingStack with NTN config + a logger sink.
//   2. On every onLoop(), RlsUdpTask calls tick(now_ms, derived).
//   3. On the first HEARTBEAT_ACK from a cell, RlsUdpTask calls onCellSync,
//      which kicks off SI acquisition + RACH + RRC + NAS in cascade via events.
//   4. RLS_HARQ_FEEDBACK arriving over UDP is dispatched via onHarqFeedback().
//

#pragma once

#include "event_bus.hpp"
#include "mac_cho.hpp"
#include "mac_harq_fsm.hpp"
#include "mac_prach_fsm.hpp"
#include "mac_ta_loop.hpp"
#include "nas_fsm.hpp"
#include "phy_lite.hpp"
#include "rach_fsm.hpp"
#include "rrc_fsm.hpp"
#include <lib/ntn/ntn_types.hpp>

#include <cstdint>
#include <functional>
#include <memory>

namespace ntn::signaling
{

class SignalingStack
{
  public:
    using Sink = std::function<void(const std::string &)>;

    SignalingStack(const SignalingConfig &cfg, Sink sink, int ueId, uint64_t seed);

    void tick(int64_t now_wall_ms, const NtnDerived *derived);
    void onCellSync(int64_t now_wall_ms, int cellId, double pseudo_dbm, double prop_delay_ms);

    // RLS_HARQ_FEEDBACK arrived from gNB. Treat as DL CRC for this UE
    // (gNB reports outcome of UE's UL TB attempt; UE's UL HARQ FSM consumes).
    void onHarqFeedback(int harqPid, bool ack, uint32_t pduId);

    // UE is about to send a UL PDU — allocate a UL HARQ process and bump
    // the RLC stub counters (used by the periodic [NR_RLC] log line).
    int allocateUlHarq(int64_t now_wall_ms, uint32_t pduId, uint32_t bytes);

    [[nodiscard]] bool enabled() const { return m_cfg.enabled; }
    [[nodiscard]] RachState rachState() const { return m_rach.state(); }
    [[nodiscard]] RrcState rrcState() const { return m_rrc.state(); }
    [[nodiscard]] NasState nasState() const { return m_nas.state(); }
    [[nodiscard]] double trackingErrUs() const { return m_ta.trackingErrUs(); }
    [[nodiscard]] int harqAcksUl() const { return m_harqUl.totalAcks(); }
    [[nodiscard]] int harqNacksUl() const { return m_harqUl.totalNacks(); }

    // Test hooks.
    EventBus &bus() { return m_bus; }
    TimerWheel &timers() { return m_timers; }
    RachFsm &rach() { return m_rach; }
    RrcFsm &rrc() { return m_rrc; }
    NasFsm &nas() { return m_nas; }
    PhyLite &phy() { return m_phy; }
    HarqFsm &harqUl() { return m_harqUl; }
    HarqFsm &harqDl() { return m_harqDl; }
    TaClosedLoop &ta() { return m_ta; }
    ChoEvaluator &cho() { return m_cho; }
    MacPrachFsm &macPrach() { return m_macPrach; }

  private:
    void onEvent(const Event &e);
    void emitRlcStubIfDue(int64_t now_ms);

    SignalingConfig m_cfg;
    EventBus m_bus;
    TimerWheel m_timers;
    Sink m_sink;
    int m_ueId;
    bool m_attached{false};
    int64_t m_lastWallMs{0};
    int m_cellId{-1};
    double m_lastPropDelayMs{0.0};

    int64_t m_lastRlcLogMs{0};
    uint32_t m_rlcSdus{0};
    uint32_t m_rlcBytes{0};

    RachFsm m_rach;
    RrcFsm m_rrc;
    NasFsm m_nas;
    PhyLite m_phy;
    MacPrachFsm m_macPrach;
    HarqFsm m_harqUl;
    HarqFsm m_harqDl;
    TaClosedLoop m_ta;
    ChoEvaluator m_cho;
};

} // namespace ntn::signaling
