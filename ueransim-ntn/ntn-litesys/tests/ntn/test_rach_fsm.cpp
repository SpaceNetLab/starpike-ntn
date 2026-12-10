//
// RachFsm unit tests — verify deterministic NTN-window causality.
//

#include "test_common.hpp"

#include <lib/ntn/signaling/event_bus.hpp>
#include <lib/ntn/signaling/rach_fsm.hpp>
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
    bool any(const std::string &needle) const
    {
        for (const auto &l : lines)
            if (l.find(needle) != std::string::npos)
                return true;
        return false;
    }
    int count(const std::string &needle) const
    {
        int n = 0;
        for (const auto &l : lines)
            if (l.find(needle) != std::string::npos)
                ++n;
        return n;
    }
};

void runUntilSettled(TimerWheel &tw, EventBus &bus, int64_t start, int64_t step, int64_t maxMs)
{
    for (int64_t t = start; t <= start + maxMs; t += step)
    {
        tw.tick(t);
        bus.drain();
    }
}
} // namespace

int main()
{
    // 1. Sufficient RAR window + adequate link → succeed on attempt 1.
    {
        SignalingConfig cfg;
        cfg.enabled = true;
        cfg.preambleTransMax = 6;
        cfg.ra_response_window_ms = 100;
        cfg.rar_rx_threshold_dbm = -115.0;
        EventBus bus;
        TimerWheel tw;
        Capture cap;
        RachFsm fsm{cfg, bus, tw, std::ref(cap), /*ueId=*/0, /*seed=*/42};
        RachFsm::Inputs in;
        in.pseudo_dbm = -100.0;
        in.prop_delay_ms = 6.0;
        in.n_contenders = 1;
        fsm.trigger(/*now=*/1000, in);
        runUntilSettled(tw, bus, 1000, 5, 5000);
        CHECK(fsm.state() == RachState::Connected);
        CHECK(fsm.attempts() == 1);
        CHECK(cap.count("RAR reception failed") == 0);
        CHECK(cap.any("4-Step RA procedure succeeded"));
    }

    // 2. NTN long prop_delay > RAR window/2 → all attempts fail.
    {
        SignalingConfig cfg;
        cfg.enabled = true;
        cfg.preambleTransMax = 4;
        cfg.ra_response_window_ms = 10; // intentionally too short for NTN
        cfg.prop_delay_window_slack_ms = 4.0;
        cfg.rar_rx_threshold_dbm = -120.0;
        EventBus bus;
        TimerWheel tw;
        Capture cap;
        RachFsm fsm{cfg, bus, tw, std::ref(cap), /*ueId=*/0, /*seed=*/7};
        RachFsm::Inputs in;
        in.pseudo_dbm = -100.0; // strong link
        in.prop_delay_ms = 240.0; // 2*240+4 = 484 >> 10
        in.n_contenders = 1;
        fsm.trigger(/*now=*/1000, in);
        runUntilSettled(tw, bus, 1000, 5, 5000);
        CHECK(fsm.state() == RachState::Failed);
        CHECK(fsm.attempts() == cfg.preambleTransMax);
        CHECK(cap.count("RAR reception failed") == cfg.preambleTransMax);
        CHECK(cap.any("preambleTransMax"));
    }

    // 3. Power threshold causality: weak link fails until ramp pushes us over threshold.
    {
        SignalingConfig cfg;
        cfg.enabled = true;
        cfg.preambleTransMax = 6;
        cfg.ra_response_window_ms = 100;
        cfg.power_ramping_step_db = 2.0;
        cfg.rar_rx_threshold_dbm = -113.0; // requires >= 2dB of ramp from -115 baseline
        EventBus bus;
        TimerWheel tw;
        Capture cap;
        RachFsm fsm{cfg, bus, tw, std::ref(cap), /*ueId=*/0, /*seed=*/1};
        RachFsm::Inputs in;
        in.pseudo_dbm = -114.0; // -114 + 0 = -114 < -113 (fail), -114 + 2 = -112 >= -113 (succ)
        in.prop_delay_ms = 6.0;
        fsm.trigger(/*now=*/1000, in);
        runUntilSettled(tw, bus, 1000, 5, 5000);
        CHECK(fsm.state() == RachState::Connected);
        CHECK(fsm.attempts() == 2);
        CHECK(cap.count("RAR reception failed") == 1);
        CHECK(cap.any("4-Step RA procedure succeeded"));
    }

    return ntn_test::report("test_rach_fsm");
}
