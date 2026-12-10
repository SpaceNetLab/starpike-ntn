#include "mac_cho.hpp"
#include "oai_log_format.hpp"

namespace ntn::signaling
{

ChoEvaluator::ChoEvaluator(const SignalingConfig &cfg, EventBus &bus, Emit emit)
    : m_cfg{cfg}, m_bus{bus}, m_emit{std::move(emit)}
{
}

void ChoEvaluator::setServingCell(int cellId) { m_serving = cellId; }

void ChoEvaluator::addNeighbour(const MeasObj &obj) { m_neighbours[obj.cellId] = obj; }

void ChoEvaluator::onRsrpReport(int64_t now_ms, const EvRsrpReport &r)
{
    m_rsrp[r.cellId] = r.rsrpDbm;
    evaluateA3(now_ms);
}

void ChoEvaluator::tick(int64_t now_ms) { evaluateA3(now_ms); }

void ChoEvaluator::evaluateA3(int64_t now_ms)
{
    if (m_triggered || m_serving < 0)
        return;
    auto pIt = m_rsrp.find(m_serving);
    if (pIt == m_rsrp.end())
        return;
    const double mp = pIt->second;

    for (const auto &kv : m_neighbours)
    {
        const int nId = kv.first;
        if (nId == m_serving)
            continue;
        auto nIt = m_rsrp.find(nId);
        if (nIt == m_rsrp.end())
            continue;
        const double mn = nIt->second + kv.second.offset_db + kv.second.freq_offset_db;

        const bool cond = (mn - m_cfg.cho_hys_db) > (mp + m_cfg.cho_off_db);
        auto tIt = m_a3_started.find(nId);
        if (cond)
        {
            if (tIt == m_a3_started.end())
                m_a3_started[nId] = now_ms;
            else if ((now_ms - tIt->second) >= m_cfg.cho_ttt_ms)
            {
                m_emit(oai::rrcMeasReportA3(nId, mn));
                m_emit(oai::rrcHandoverCommand(nId));
                m_bus.publish(EvMeasReport{nId, /*A3=*/3, mn});
                m_bus.publish(EvHandoverCommand{nId});
                m_triggered = true;
                return;
            }
        }
        else if (tIt != m_a3_started.end())
        {
            m_a3_started.erase(tIt);
        }
    }
}

} // namespace ntn::signaling
