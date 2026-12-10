//
// Deterministic serving-cell visibility policy tests.
//

#include "test_common.hpp"

#include <lib/ntn/mobility/serving_cell_policy.hpp>

#include <stdexcept>

using namespace ntn;
using namespace ntn::mobility;

int main()
{
    {
        NtnMobilityConfig cfg;
        cfg.enabled = true;
        cfg.triggerUnixMs = 2000;
        cfg.sourceGnb = "172.22.1.1";
        cfg.targetGnb = "172.22.1.2";
        ServingCellPolicy policy{cfg};
        CHECK(policy.sourceHeartbeatAllowed());
        CHECK(policy.targetHeartbeatAllowed());
        CHECK(!policy.targetOnly());
        CHECK(!policy.advance(1999).has_value());
        auto event = policy.advance(2005);
        CHECK(event.has_value());
        CHECK(event->triggerUnixMs == 2000);
        CHECK(event->observedUnixMs == 2005);
        CHECK(!policy.sourceHeartbeatAllowed());
        CHECK(policy.targetHeartbeatAllowed());
        CHECK(policy.targetOnly());
        CHECK(!policy.advance(2006).has_value());
    }

    {
        NtnMobilityConfig cfg;
        cfg.enabled = true;
        cfg.triggerUnixMs = 1;
        cfg.sourceGnb = "same";
        cfg.targetGnb = "same";
        bool rejected = false;
        try
        {
            ServingCellPolicy policy{cfg};
        }
        catch (const std::invalid_argument &)
        {
            rejected = true;
        }
        CHECK(rejected);
    }

    return ntn_test::report("test_serving_cell_policy");
}
