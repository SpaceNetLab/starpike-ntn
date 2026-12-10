//
// Deterministic, default-off serving-cell visibility policy.
//

#include "serving_cell_policy.hpp"

#include <stdexcept>
#include <utility>

namespace ntn::mobility
{

ServingCellPolicy::ServingCellPolicy(NtnMobilityConfig config) : m_config{std::move(config)}
{
    if (!m_config.enabled)
        throw std::invalid_argument("NTN mobility policy requires enabled=true");
    if (m_config.triggerUnixMs <= 0)
        throw std::invalid_argument("NTN mobility trigger_unix_ms must be positive");
    if (m_config.sourceGnb.empty() || m_config.targetGnb.empty())
        throw std::invalid_argument("NTN mobility source_gnb and target_gnb are required");
    if (m_config.sourceGnb == m_config.targetGnb)
        throw std::invalid_argument("NTN mobility source_gnb and target_gnb must differ");
}

std::optional<TransitionEvent> ServingCellPolicy::advance(int64_t nowUnixMs)
{
    if (m_transitioned || nowUnixMs < m_config.triggerUnixMs)
        return std::nullopt;
    m_transitioned = true;
    return TransitionEvent{m_config.triggerUnixMs, nowUnixMs};
}

bool ServingCellPolicy::sourceHeartbeatAllowed() const
{
    return !m_transitioned;
}

bool ServingCellPolicy::targetHeartbeatAllowed() const
{
    return true;
}

bool ServingCellPolicy::targetOnly() const
{
    return m_transitioned;
}

const NtnMobilityConfig &ServingCellPolicy::config() const
{
    return m_config;
}

} // namespace ntn::mobility
