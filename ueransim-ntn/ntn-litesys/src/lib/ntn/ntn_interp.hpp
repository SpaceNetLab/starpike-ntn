//
// Trace-based LEO NTN extension for UERANSIM (ntn-litesys).
//

#pragma once

#include "ntn_trace.hpp"
#include "ntn_types.hpp"

namespace ntn
{

struct InterpResult
{
    NtnSample sample{};
    int64_t idx{};
    double frac{};
};

InterpResult interpolate(const NtnTrace &trace, double t_ms);

} // namespace ntn
