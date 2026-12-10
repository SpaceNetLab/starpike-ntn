//
// RrcFsm unit tests — SIB19 cadence, RRC setup sequence, T310/RLF.
//

#include "test_common.hpp"

#include <lib/ntn/signaling/event_bus.hpp>
#include <lib/ntn/signaling/rrc_fsm.hpp>
#include <lib/ntn/ntn_types.hpp>

#include <string>
#include <vector>

using namespace ntn;
using namespace ntn::signaling;

namespace
{
struct Capture
{
    std::vector<std::string> lines;
    void operator()(const std::string &s) { lines.push_back(s); }
    int count(const std::string &needle) const
    {
        int n = 0;
        for (const auto &l : lines)
            if (l.find(needle) != std::string::npos)
                ++n;
        return n;
    }
    bool any(const std::string &n) const { return count(n) > 0; }
};
} // namespace

int main()
{
    // 1. Cell sync emits SIB1/SIB2/SIB19 and starts periodic refresh.
    {
        SignalingConfig cfg;
        cfg.enabled = true;
        cfg.sib19_period_ms = 1000;
        cfg.t430_ms = 5000;
        EventBus bus;
        TimerWheel tw;
        Capture cap;
        RrcFsm rrc{cfg, bus, tw, std::ref(cap), 0};
        rrc.onCellSync(0, /*cellId=*/1);
        // first emission immediate
        CHECK(cap.count("Found SIB19") == 1);
        // tick for 5.5s -> expect 5 more refreshes
        for (int64_t t = 100; t <= 5500; t += 100)
        {
            tw.tick(t);
        }
        CHECK(cap.count("Found SIB19") == 6);
    }

    // 2. RA success transitions to Connected via RRCSetup sequence.
    {
        SignalingConfig cfg;
        cfg.enabled = true;
        EventBus bus;
        TimerWheel tw;
        Capture cap;
        RrcFsm rrc{cfg, bus, tw, std::ref(cap), 0};
        rrc.onCellSync(0, 1);
        rrc.onRaSuccess(100);
        CHECK(rrc.state() == RrcState::Connected);
        CHECK(cap.any("Received NR_RRCSetup"));
        CHECK(cap.any("Generating RRCSetupComplete"));
        CHECK(cap.any("State = NR_RRC_CONNECTED"));
    }

    // 3. Sustained Qout drives N310 -> T310 -> RLF -> Release.
    {
        SignalingConfig cfg;
        cfg.enabled = true;
        cfg.qout_threshold_dbm = -110.0;
        cfg.qin_threshold_dbm = -100.0;
        cfg.n310 = 3;
        cfg.t310_ms = 500;
        cfg.timer_scale_per_prop_ms = 0.0;
        EventBus bus;
        TimerWheel tw;
        Capture cap;
        RrcFsm rrc{cfg, bus, tw, std::ref(cap), 0};
        rrc.onCellSync(0, 1);
        rrc.onRaSuccess(100);
        // feed 4 below-Qout snapshots
        for (int i = 0; i < 4; ++i)
            rrc.onLinkSnapshot(200 + i * 10, /*pseudo_dbm=*/-115.0, 6.0);
        CHECK(cap.any("T310 started"));
        // advance past T310
        for (int64_t t = 240; t <= 1000; t += 50)
            tw.tick(t);
        CHECK(cap.any("T310 expired"));
        CHECK(cap.any("Radio Link Failure"));
        CHECK(cap.any("RRC Release received"));
        CHECK(rrc.state() == RrcState::Idle);
    }

    return ntn_test::report("test_rrc_fsm");
}
