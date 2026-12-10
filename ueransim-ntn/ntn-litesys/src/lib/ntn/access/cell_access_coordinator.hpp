//
// Cell-scoped, deterministic contention coordinator for shared-gNB access.
//

#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include <lib/ntn/ntn_types.hpp>

namespace ntn::access
{

enum class AccessOutcome
{
    Granted,
    CollisionWon,
    CollisionLost,
    Exhausted,
};

struct AccessEvent
{
    uint64_t sti{};
    int64_t occasionUnixMs{};
    int attempt{};
    int preamble{};
    int contenders{};
    AccessOutcome outcome{AccessOutcome::Granted};

    [[nodiscard]] bool grantsAccess() const
    {
        return outcome == AccessOutcome::Granted || outcome == AccessOutcome::CollisionWon;
    }
};

const char *toString(AccessOutcome outcome);

class CellAccessCoordinator
{
  public:
    explicit CellAccessCoordinator(NtnAccessConfig config);

    // Registers a stable UE identity once. Repeated heartbeats are idempotent.
    bool observe(uint64_t sti, int64_t nowUnixMs);

    // Resolves every due PRACH occasion in chronological order.
    std::vector<AccessEvent> advance(int64_t nowUnixMs);

    [[nodiscard]] bool isGranted(uint64_t sti) const;
    [[nodiscard]] bool isExhausted(uint64_t sti) const;
    [[nodiscard]] size_t pendingCount() const;
    void erase(uint64_t sti);

  private:
    enum class StateKind
    {
        Pending,
        Granted,
        Exhausted,
    };

    struct UeState
    {
        StateKind state{StateKind::Pending};
        int attempts{};
        int64_t nextOccasionUnixMs{};
    };

    NtnAccessConfig m_config;
    std::unordered_map<uint64_t, UeState> m_ues;

    [[nodiscard]] int64_t alignAtOrAfter(int64_t unixMs) const;
    [[nodiscard]] int64_t firstOccasion(int64_t nowUnixMs) const;
    [[nodiscard]] int preambleFor(uint64_t sti, int attempt) const;
    [[nodiscard]] int backoffFor(uint64_t sti, int attempt) const;
    [[nodiscard]] uint64_t rankFor(uint64_t sti, int attempt, int preamble) const;
};

} // namespace ntn::access
