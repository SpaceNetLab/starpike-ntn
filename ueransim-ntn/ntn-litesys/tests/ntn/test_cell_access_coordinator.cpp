//
// Deterministic, cell-scoped access-coordinator tests.
//

#include "test_common.hpp"

#include <lib/ntn/access/cell_access_coordinator.hpp>

#include <algorithm>
#include <stdexcept>
#include <vector>

using namespace ntn;
using namespace ntn::access;

namespace
{
int countOutcome(const std::vector<AccessEvent> &events, AccessOutcome outcome)
{
    return static_cast<int>(std::count_if(events.begin(), events.end(),
                                          [outcome](const auto &event) { return event.outcome == outcome; }));
}
} // namespace

int main()
{
    // A single UE is held until the common activation epoch, then granted.
    {
        NtnAccessConfig cfg;
        cfg.enabled = true;
        cfg.activationUnixMs = 1000;
        cfg.occasionPeriodMs = 10;
        CellAccessCoordinator coordinator{cfg};
        CHECK(coordinator.observe(11, 900));
        CHECK(!coordinator.observe(11, 901));
        CHECK(coordinator.advance(999).empty());
        auto events = coordinator.advance(1000);
        CHECK(events.size() == 1);
        CHECK(events[0].outcome == AccessOutcome::Granted);
        CHECK(coordinator.isGranted(11));
    }

    // Normal preamble selection is deterministic for identical inputs.
    {
        NtnAccessConfig cfg;
        cfg.activationUnixMs = 2000;
        cfg.preambleCount = 64;
        cfg.seed = 77;
        CellAccessCoordinator first{cfg};
        CellAccessCoordinator second{cfg};
        for (uint64_t sti : {101ULL, 202ULL})
        {
            first.observe(sti, 1900);
            second.observe(sti, 1900);
        }
        auto a = first.advance(2000);
        auto b = second.advance(2000);
        CHECK(a.size() == 2);
        CHECK(a.size() == b.size());
        for (size_t i = 0; i < a.size(); ++i)
        {
            CHECK(a[i].sti == b[i].sti);
            CHECK(a[i].preamble == b[i].preamble);
            CHECK(a[i].outcome == b[i].outcome);
        }
    }

    // Forced same-preamble collision has one coherent winner and one loser;
    // the loser cannot be granted before its retry occasion.
    {
        NtnAccessConfig cfg;
        cfg.activationUnixMs = 3000;
        cfg.occasionPeriodMs = 10;
        cfg.forcedPreamble = 3;
        cfg.backoffMinMs = 20;
        cfg.backoffMaxMs = 20;
        CellAccessCoordinator coordinator{cfg};
        coordinator.observe(1, 2900);
        coordinator.observe(2, 2900);
        auto first = coordinator.advance(3000);
        CHECK(first.size() == 2);
        CHECK(countOutcome(first, AccessOutcome::CollisionWon) == 1);
        CHECK(countOutcome(first, AccessOutcome::CollisionLost) == 1);
        CHECK(coordinator.pendingCount() == 1);
        CHECK(coordinator.advance(3019).empty());
        auto retry = coordinator.advance(3020);
        CHECK(retry.size() == 1);
        CHECK(retry[0].outcome == AccessOutcome::Granted);
        CHECK(retry[0].attempt == 2);
    }

    // preambleTransMax is exact: a collision loser exhausts at attempt one.
    {
        NtnAccessConfig cfg;
        cfg.activationUnixMs = 4000;
        cfg.forcedPreamble = 0;
        cfg.preambleTransMax = 1;
        CellAccessCoordinator coordinator{cfg};
        coordinator.observe(10, 3900);
        coordinator.observe(20, 3900);
        auto events = coordinator.advance(4000);
        CHECK(countOutcome(events, AccessOutcome::CollisionWon) == 1);
        CHECK(countOutcome(events, AccessOutcome::Exhausted) == 1);
        const uint64_t loser = events[0].outcome == AccessOutcome::Exhausted ? events[0].sti : events[1].sti;
        CHECK(coordinator.isExhausted(loser));
    }

    // Removing a pending UE is local to this cell coordinator.
    {
        NtnAccessConfig cfg;
        cfg.activationUnixMs = 5000;
        CellAccessCoordinator firstCell{cfg};
        CellAccessCoordinator secondCell{cfg};
        firstCell.observe(7, 4900);
        secondCell.observe(7, 4900);
        firstCell.erase(7);
        CHECK(firstCell.advance(5000).empty());
        CHECK(secondCell.advance(5000).size() == 1);
    }

    // Only -1 may request normal selection; other negative values are invalid.
    {
        NtnAccessConfig cfg;
        cfg.forcedPreamble = -2;
        bool rejected = false;
        try
        {
            CellAccessCoordinator coordinator{cfg};
        }
        catch (const std::invalid_argument &)
        {
            rejected = true;
        }
        CHECK(rejected);
    }

    return ntn_test::report("test_cell_access_coordinator");
}
