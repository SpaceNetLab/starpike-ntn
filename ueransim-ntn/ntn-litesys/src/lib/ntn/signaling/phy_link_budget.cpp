#include "phy_link_budget.hpp"

#include <cmath>

namespace ntn::signaling::phy_link_budget
{

double thermalNoiseDbm(double bw_hz, double nf_db)
{
    if (bw_hz <= 0.0)
        return -174.0 + nf_db;
    return -174.0 + 10.0 * std::log10(bw_hz) + nf_db;
}

double snrFromPseudoDbm(double pseudo_dbm, double bw_hz, double nf_db)
{
    return pseudo_dbm - thermalNoiseDbm(bw_hz, nf_db);
}

} // namespace ntn::signaling::phy_link_budget
