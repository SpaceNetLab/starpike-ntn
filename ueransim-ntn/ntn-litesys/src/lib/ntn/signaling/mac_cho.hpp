//
// ChoEvaluator — A3/A5 measurement event evaluation for Conditional Handover.
//
// Consumes per-cell EvRsrpReport entries (from PhyLite or external feeds for
// neighbours), evaluates A3 (`Mn + Ofn + Ocn − Hys > Mp + Ofp + Ocp + Off`)
// and A5 (PCell quality below threshold1 AND neighbour above threshold2)
// over the configured TimeToTrigger, and publishes EvMeasReport followed by
// EvHandoverCommand on the first sustained match.
//
// Reference: 3GPP TS 38.331 §5.5.4 (measurement reporting events),
// §5.3.5 (RRCReconfiguration / Handover).
//

#pragma once

#include "event_bus.hpp"
#include <lib/ntn/ntn_types.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>

namespace ntn::signaling
{

struct MeasObj
{
    int cellId{};
    double offset_db{0.0};      // Ocn (cell individual offset)
    double freq_offset_db{0.0}; // Ofn
};

class ChoEvaluator
{
  public:
    using Emit = std::function<void(const std::string &)>;

    ChoEvaluator(const SignalingConfig &cfg, EventBus &bus, Emit emit);

    // Configure the serving cell and the candidate neighbours.
    void setServingCell(int cellId);
    void addNeighbour(const MeasObj &obj);

    // Update RSRP for the serving or a neighbour cell. Drives A3/A5 timers.
    void onRsrpReport(int64_t now_ms, const EvRsrpReport &r);

    // Periodic re-evaluation (in case timers tick between RSRP updates).
    void tick(int64_t now_ms);

    [[nodiscard]] bool triggered() const { return m_triggered; }

  private:
    void evaluateA3(int64_t now_ms);

    const SignalingConfig &m_cfg;
    EventBus &m_bus;
    Emit m_emit;

    int m_serving{-1};
    std::unordered_map<int, MeasObj> m_neighbours;
    std::unordered_map<int, double> m_rsrp;          // per cell
    std::unordered_map<int, int64_t> m_a3_started;   // per neighbour: ms when condition first held
    bool m_triggered{false};
};

} // namespace ntn::signaling
