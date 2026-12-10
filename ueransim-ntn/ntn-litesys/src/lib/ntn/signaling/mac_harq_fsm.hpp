//
// Lightweight HARQ FSM. Models N parallel processes (default 8) per direction.
// Each process tracks NDI / RV / attempts. ACK/NACK arrive as EvCrcIndication
// from PhyLite (UE side, DL) or via RLS_HARQ_FEEDBACK (UE side, UL) and from
// PhyLite (gNB side, UL). NACKs schedule a retransmission `harq_rtt_ms` later.
//
// Reference: 3GPP TS 38.213 §9 (HARQ timing), TS 38.321 §5.4.2 (HARQ entity).
//
// MVP: this layer is a *parallel observer* — it does not actually drop user-
// plane PDUs even if max_retx is exhausted (that would be Step 6). It produces
// log lines and EvHarqFailure events suitable for paper-grade NTN HARQ stats.
//

#pragma once

#include "event_bus.hpp"
#include <lib/ntn/ntn_types.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ntn::signaling
{

enum class HarqProcState
{
    Idle,
    AwaitingAck,
    AwaitingRetx,
};

struct HarqProc
{
    HarqProcState state{HarqProcState::Idle};
    int rv{0};
    int ndi{0};
    int attempts{0};
    uint32_t pduId{0};
    int64_t lastTxMs{0};
};

class HarqFsm
{
  public:
    using Emit = std::function<void(const std::string &)>;

    HarqFsm(const SignalingConfig &cfg, EventBus &bus, TimerWheel &timers, Emit emit, bool ulNotDl);

    // Allocate a process for a fresh transmission. Returns the chosen pid
    // (round-robin over Idle processes; falls back to oldest AwaitingAck).
    int allocate(int64_t now_ms, uint32_t pduId);

    // Apply a CRC indication to the matching process (matched on pid+ulNotDl).
    void onCrcIndication(int64_t now_ms, const EvCrcIndication &ind);

    // Per-tick: fire scheduled retransmissions whose RTT has elapsed.
    void tick(int64_t now_ms);

    // Read-only accessors for tests / metrics.
    const HarqProc &proc(int pid) const { return m_procs[pid]; }
    int totalAcks() const { return m_acks; }
    int totalNacks() const { return m_nacks; }
    int totalFailures() const { return m_fails; }

  private:
    void onMaxRetx(int pid);

    const SignalingConfig &m_cfg;
    EventBus &m_bus;
    TimerWheel &m_timers;
    Emit m_emit;
    bool m_ulNotDl;
    std::vector<HarqProc> m_procs;
    int m_nextRr{0};
    int m_acks{0};
    int m_nacks{0};
    int m_fails{0};
};

} // namespace ntn::signaling
