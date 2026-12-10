//
// NasFsm unit tests — full registration sequence.
//

#include "test_common.hpp"

#include <lib/ntn/signaling/event_bus.hpp>
#include <lib/ntn/signaling/nas_fsm.hpp>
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
    int count(const std::string &n) const
    {
        int c = 0;
        for (const auto &l : lines)
            if (l.find(n) != std::string::npos)
                ++c;
        return c;
    }
    bool any(const std::string &n) const { return count(n) > 0; }
};
} // namespace

int main()
{
    SignalingConfig cfg;
    cfg.enabled = true;
    cfg.auth_request_delay_ms = 100;
    cfg.pdu_session_delay_ms = 200;
    cfg.t3510_ms = 5000;
    cfg.timer_scale_per_prop_ms = 0.0;
    EventBus bus;
    TimerWheel tw;
    Capture cap;
    NasFsm nas{cfg, bus, tw, std::ref(cap), /*ueId=*/0};

    nas.onLinkSnapshot(6.0);
    nas.onRrcConnected(0);
    CHECK(cap.any("Registration Request"));
    CHECK(nas.state() == NasState::RegisterInitiated);

    // tick auth_request_delay: ~100 + prop(6) ≈ 106
    for (int64_t t = 0; t <= 250; t += 10)
    {
        tw.tick(t);
        bus.drain();
    }
    CHECK(cap.any("FGS_AUTHENTICATION_REQUEST"));
    CHECK(cap.any("Authentication Response"));
    CHECK(cap.any("securityModeCommand"));
    CHECK(cap.any("Generate Registration Complete"));
    CHECK(nas.state() == NasState::Registered || nas.state() == NasState::PduSessionActive);

    // PDU session
    for (int64_t t = 250; t <= 700; t += 10)
    {
        tw.tick(t);
        bus.drain();
    }
    CHECK(cap.any("PDU Session Establishment Accept"));
    CHECK(nas.state() == NasState::PduSessionActive);

    return ntn_test::report("test_nas_fsm");
}
