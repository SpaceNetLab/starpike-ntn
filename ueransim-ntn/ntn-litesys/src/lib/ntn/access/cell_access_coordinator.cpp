//
// Cell-scoped, deterministic contention coordinator for shared-gNB access.
//

#include "cell_access_coordinator.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <stdexcept>

namespace ntn::access
{
namespace
{
uint64_t mix64(uint64_t value)
{
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31U);
}
} // namespace

const char *toString(AccessOutcome outcome)
{
    switch (outcome)
    {
    case AccessOutcome::Granted:
        return "granted";
    case AccessOutcome::CollisionWon:
        return "collision-won";
    case AccessOutcome::CollisionLost:
        return "collision-lost";
    case AccessOutcome::Exhausted:
        return "exhausted";
    }
    return "unknown";
}

CellAccessCoordinator::CellAccessCoordinator(NtnAccessConfig config) : m_config{config}
{
    if (m_config.occasionPeriodMs <= 0)
        throw std::invalid_argument("NTN access occasion_period_ms must be positive");
    if (m_config.preambleCount <= 0 || m_config.preambleCount > 64)
        throw std::invalid_argument("NTN access preamble_count must be in [1,64]");
    if (m_config.preambleTransMax <= 0)
        throw std::invalid_argument("NTN access preamble_trans_max must be positive");
    if (m_config.backoffMinMs < 0 || m_config.backoffMaxMs < m_config.backoffMinMs)
        throw std::invalid_argument("NTN access backoff range is invalid");
    if (m_config.forcedPreamble < -1 || m_config.forcedPreamble >= m_config.preambleCount)
        throw std::invalid_argument("NTN access forced_preamble is outside preamble_count");
}

int64_t CellAccessCoordinator::alignAtOrAfter(int64_t unixMs) const
{
    const int64_t period = m_config.occasionPeriodMs;
    const int64_t remainder = unixMs % period;
    return remainder == 0 ? unixMs : unixMs + (period - remainder);
}

int64_t CellAccessCoordinator::firstOccasion(int64_t nowUnixMs) const
{
    if (m_config.activationUnixMs > nowUnixMs)
        return alignAtOrAfter(m_config.activationUnixMs);
    // Use the next full occasion so arrivals observed in the current event-loop
    // pass are resolved together rather than according to UDP receive order.
    return alignAtOrAfter(nowUnixMs + 1);
}

int CellAccessCoordinator::preambleFor(uint64_t sti, int attempt) const
{
    if (m_config.forcedPreamble >= 0)
        return m_config.forcedPreamble;
    const uint64_t value = mix64(m_config.seed ^ sti ^ (static_cast<uint64_t>(attempt) << 32U));
    return static_cast<int>(value % static_cast<uint64_t>(m_config.preambleCount));
}

int CellAccessCoordinator::backoffFor(uint64_t sti, int attempt) const
{
    const int span = m_config.backoffMaxMs - m_config.backoffMinMs;
    if (span == 0)
        return m_config.backoffMinMs;
    const uint64_t value = mix64((m_config.seed << 1U) ^ sti ^ static_cast<uint64_t>(attempt));
    return m_config.backoffMinMs + static_cast<int>(value % static_cast<uint64_t>(span + 1));
}

uint64_t CellAccessCoordinator::rankFor(uint64_t sti, int attempt, int preamble) const
{
    return mix64((m_config.seed << 2U) ^ sti ^ (static_cast<uint64_t>(attempt) << 32U) ^
                 static_cast<uint64_t>(preamble));
}

bool CellAccessCoordinator::observe(uint64_t sti, int64_t nowUnixMs)
{
    if (m_ues.count(sti))
        return false;
    m_ues.emplace(sti, UeState{StateKind::Pending, 0, firstOccasion(nowUnixMs)});
    return true;
}

std::vector<AccessEvent> CellAccessCoordinator::advance(int64_t nowUnixMs)
{
    std::vector<AccessEvent> events;
    while (true)
    {
        int64_t occasion = std::numeric_limits<int64_t>::max();
        for (const auto &item : m_ues)
        {
            if (item.second.state == StateKind::Pending)
                occasion = std::min(occasion, item.second.nextOccasionUnixMs);
        }
        if (occasion == std::numeric_limits<int64_t>::max() || occasion > nowUnixMs)
            break;

        std::map<int, std::vector<uint64_t>> byPreamble;
        for (auto &item : m_ues)
        {
            auto &state = item.second;
            if (state.state != StateKind::Pending || state.nextOccasionUnixMs != occasion)
                continue;
            ++state.attempts;
            byPreamble[preambleFor(item.first, state.attempts)].push_back(item.first);
        }

        for (auto &group : byPreamble)
        {
            auto &contenders = group.second;
            std::sort(contenders.begin(), contenders.end());
            const int preamble = group.first;
            uint64_t winner = contenders.front();
            for (uint64_t sti : contenders)
            {
                if (rankFor(sti, m_ues.at(sti).attempts, preamble) <
                    rankFor(winner, m_ues.at(winner).attempts, preamble))
                    winner = sti;
            }

            for (uint64_t sti : contenders)
            {
                auto &state = m_ues.at(sti);
                AccessOutcome outcome;
                if (contenders.size() == 1)
                {
                    state.state = StateKind::Granted;
                    outcome = AccessOutcome::Granted;
                }
                else if (sti == winner)
                {
                    state.state = StateKind::Granted;
                    outcome = AccessOutcome::CollisionWon;
                }
                else if (state.attempts >= m_config.preambleTransMax)
                {
                    state.state = StateKind::Exhausted;
                    outcome = AccessOutcome::Exhausted;
                }
                else
                {
                    outcome = AccessOutcome::CollisionLost;
                    state.nextOccasionUnixMs = alignAtOrAfter(
                        occasion + std::max(1, backoffFor(sti, state.attempts)));
                }
                events.push_back(AccessEvent{sti, occasion, state.attempts, preamble,
                                             static_cast<int>(contenders.size()), outcome});
            }
        }
    }
    std::sort(events.begin(), events.end(), [](const AccessEvent &a, const AccessEvent &b) {
        if (a.occasionUnixMs != b.occasionUnixMs)
            return a.occasionUnixMs < b.occasionUnixMs;
        if (a.preamble != b.preamble)
            return a.preamble < b.preamble;
        return a.sti < b.sti;
    });
    return events;
}

bool CellAccessCoordinator::isGranted(uint64_t sti) const
{
    auto it = m_ues.find(sti);
    return it != m_ues.end() && it->second.state == StateKind::Granted;
}

bool CellAccessCoordinator::isExhausted(uint64_t sti) const
{
    auto it = m_ues.find(sti);
    return it != m_ues.end() && it->second.state == StateKind::Exhausted;
}

size_t CellAccessCoordinator::pendingCount() const
{
    size_t count = 0;
    for (const auto &item : m_ues)
        if (item.second.state == StateKind::Pending)
            ++count;
    return count;
}

void CellAccessCoordinator::erase(uint64_t sti)
{
    m_ues.erase(sti);
}

} // namespace ntn::access
