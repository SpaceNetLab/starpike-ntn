//
// Deterministic, default-off serving-cell visibility policy.
//

#pragma once

#include <cstdint>
#include <optional>

#include <lib/ntn/ntn_types.hpp>

namespace ntn::mobility
{

struct TransitionEvent
{
    int64_t triggerUnixMs{};
    int64_t observedUnixMs{};
};

class ServingCellPolicy
{
  public:
    explicit ServingCellPolicy(NtnMobilityConfig config);

    std::optional<TransitionEvent> advance(int64_t nowUnixMs);
    [[nodiscard]] bool sourceHeartbeatAllowed() const;
    [[nodiscard]] bool targetHeartbeatAllowed() const;
    [[nodiscard]] bool targetOnly() const;
    [[nodiscard]] const NtnMobilityConfig &config() const;

  private:
    NtnMobilityConfig m_config;
    bool m_transitioned{};
};

} // namespace ntn::mobility
