#include "mac_harq_fsm.hpp"
#include "oai_log_format.hpp"

namespace ntn::signaling
{

HarqFsm::HarqFsm(const SignalingConfig &cfg, EventBus &bus, TimerWheel &timers, Emit emit, bool ulNotDl)
    : m_cfg{cfg}, m_bus{bus}, m_timers{timers}, m_emit{std::move(emit)}, m_ulNotDl{ulNotDl},
      m_procs(static_cast<size_t>(cfg.harq_processes > 0 ? cfg.harq_processes : 8))
{
}

int HarqFsm::allocate(int64_t now_ms, uint32_t pduId)
{
    const int N = static_cast<int>(m_procs.size());
    // Deterministic pid mapping so the gNB can reconstruct the same pid from
    // pduId without an extra protocol field. Trades parallelism for simplicity
    // in the MVP; the per-process state remains independent.
    const int pid = static_cast<int>(pduId % static_cast<uint32_t>(N));
    m_nextRr = (pid + 1) % N;

    HarqProc &pr = m_procs[pid];
    if (pr.state == HarqProcState::Idle)
    {
        pr.ndi ^= 1; // toggle on new transmission
        pr.rv = 0;
        pr.attempts = 0;
    }
    pr.attempts++;
    pr.pduId = pduId;
    pr.lastTxMs = now_ms;
    pr.state = HarqProcState::AwaitingAck;

    m_emit(oai::macHarqAlloc(pid, m_ulNotDl, pr.rv, pr.ndi));
    return pid;
}

void HarqFsm::onCrcIndication(int64_t now_ms, const EvCrcIndication &ind)
{
    if (ind.ulNotDl != m_ulNotDl)
        return;
    if (ind.harqPid < 0 || ind.harqPid >= static_cast<int>(m_procs.size()))
        return;
    HarqProc &pr = m_procs[ind.harqPid];
    if (pr.state != HarqProcState::AwaitingAck)
        return;

    if (ind.ack)
    {
        m_acks++;
        m_emit(oai::macHarqAck(ind.harqPid, m_ulNotDl, ind.pduId));
        pr.state = HarqProcState::Idle;
        pr.rv = 0;
        pr.attempts = 0;
        return;
    }

    m_nacks++;
    if (pr.attempts >= m_cfg.max_retx)
    {
        onMaxRetx(ind.harqPid);
        return;
    }

    pr.rv = (pr.rv + 1) % 4;
    pr.state = HarqProcState::AwaitingRetx;
    m_emit(oai::macHarqNack(ind.harqPid, m_ulNotDl, ind.pduId, pr.attempts));
    const int64_t fire = now_ms + m_cfg.harq_rtt_ms;
    m_timers.schedule(fire, [this, pid = ind.harqPid, fire] {
        if (m_procs[pid].state == HarqProcState::AwaitingRetx)
        {
            m_procs[pid].state = HarqProcState::AwaitingAck;
            m_procs[pid].lastTxMs = fire;
            m_procs[pid].attempts++;
        }
    });
}

void HarqFsm::tick(int64_t /*now_ms*/)
{
    // Timers are owned by TimerWheel and fired by signaling_stack.
}

void HarqFsm::onMaxRetx(int pid)
{
    m_fails++;
    m_emit(oai::macHarqFailure(pid, m_ulNotDl));
    m_bus.publish(EvHarqFailure{pid, m_ulNotDl});
    m_procs[pid] = HarqProc{};
}

} // namespace ntn::signaling
