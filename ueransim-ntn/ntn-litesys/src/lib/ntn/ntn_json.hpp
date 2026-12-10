//
// Trace-based LEO NTN extension for UERANSIM (ntn-litesys).
// JSON-ish dump of NtnDerived + TimeSnapshot for CLI status / diagnostics.
//

#pragma once

#include "ntn_types.hpp"

#include <utils/json.hpp>

namespace ntn
{

Json toJson(const NtnDerived &d, const TimeSnapshot &t, NtnMode mode,
            double sched_drift_max_ms);

} // namespace ntn
