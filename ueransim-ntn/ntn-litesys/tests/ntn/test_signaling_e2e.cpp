//
// End-to-end SignalingStack integration: simulate the RLS task driving the
// stack with a realistic NtnDerived stream and a one-shot cell-sync trigger.
//

#include "test_common.hpp"

#include <lib/ntn/signaling/signaling_stack.hpp>
#include <lib/ntn/ntn_types.hpp>

#include <string>
#include <vector>

using namespace ntn;
using namespace ntn::signaling;

int main()
{
    SignalingConfig sg;
    sg.enabled = true;
    sg.preambleTransMax = 6;
    sg.ra_response_window_ms = 100;
    sg.rar_rx_threshold_dbm = -115.0;
    sg.sib19_period_ms = 2500;
    sg.t430_ms = 5000;
    sg.auth_request_delay_ms = 100;
    sg.pdu_session_delay_ms = 200;
    sg.timer_scale_per_prop_ms = 0.0;
    sg.t300_ms = 4000;
    sg.t310_ms = 2000;
    sg.reconfig_period_ms = 30000;

    std::vector<std::string> lines;
    auto sink = [&](const std::string &s) { lines.push_back(s); };
    SignalingStack stack{sg, sink, /*ueId=*/0, /*seed=*/123};

    NtnDerived d{};
    d.pseudo_dbm = -95.0;
    d.prop_delay_ms = 6.0;
    d.applied_ta_ms = 12.0;

    int64_t t = 0;
    stack.tick(t, &d);
    stack.onCellSync(t, /*cellId=*/1, d.pseudo_dbm, d.prop_delay_ms);
    for (t = 50; t <= 60000; t += 50)
        stack.tick(t, &d);

    auto count = [&](const std::string &needle) {
        int n = 0;
        for (const auto &l : lines)
            if (l.find(needle) != std::string::npos)
                ++n;
        return n;
    };

    // SIB1, SIB2, SIB19 acquired once; SIB19 refreshed periodically.
    CHECK(count("SIB1 decoded") == 1);
    CHECK(count("Found SIB2") == 1);
    // Initial SIB19 + ~24 refreshes over 60s @ 2.5s period.
    CHECK(count("Found SIB19") >= 24);

    // RACH succeeded once.
    CHECK(count("4-Step RA procedure succeeded") == 1);

    // RRC setup happened.
    CHECK(count("Received NR_RRCSetup") == 1);
    CHECK(count("State = NR_RRC_CONNECTED") == 1);

    // NAS registration completed.
    CHECK(count("Registration Request") == 1);
    CHECK(count("FGS_AUTHENTICATION_REQUEST") == 1);
    CHECK(count("securityModeCommand") == 1);
    CHECK(count("Generate Registration Complete") == 1);
    CHECK(count("PDU Session Establishment Accept") == 1);

    // RRC Reconfiguration triggers at the 30s mark.
    CHECK(count("RRCReconfiguration includes Measurement Configuration") == 1);

    // Final states.
    CHECK(stack.rachState() == RachState::Connected);
    CHECK(stack.rrcState() == RrcState::Connected);
    CHECK(stack.nasState() == NasState::PduSessionActive);

    return ntn_test::report("test_signaling_e2e");
}
