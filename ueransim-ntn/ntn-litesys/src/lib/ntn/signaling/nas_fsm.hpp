//
// NAS FSM — minimal 5GMM (Registration / Authentication / SecurityMode /
// Registered) plus 5GSM PDU session establishment.
//
// Driven by RRC-layer events (Connected → start registration). Auth and
// security-mode messages are simulated as locally-generated downlinks
// scheduled with a delay = auth_request_delay_ms + prop_delay (NTN coupling).
//

#pragma once

#include "event_bus.hpp"
#include <lib/ntn/ntn_types.hpp>

#include <cstdint>
#include <functional>
#include <string>

namespace ntn::signaling
{

enum class NasState
{
    Deregistered,
    RegisterInitiated,
    Authenticating,
    SecurityMode,
    Registered,
    PduSessionActive,
};

class NasFsm
{
  public:
    using Emit = std::function<void(const std::string &)>;

    NasFsm(const SignalingConfig &cfg, EventBus &bus, TimerWheel &timers, Emit emit, int ueId);

    // Begin registration once RRC is connected.
    void onRrcConnected(int64_t now_ms);
    // Reset state when RRC released.
    void onRrcReleased(int64_t now_ms);
    // Update prop delay used to scale NAS timers.
    void onLinkSnapshot(double prop_delay_ms) { m_lastPropDelayMs = prop_delay_ms; }

    [[nodiscard]] NasState state() const { return m_state; }

  private:
    int scaledTimer(int base_ms) const;
    void scheduleAuthRequest(int64_t now_ms);
    void deliverAuthRequest(int64_t now_ms);
    void scheduleSecurityMode(int64_t now_ms);
    void deliverSecurityModeCmd(int64_t now_ms);
    void completeRegistration(int64_t now_ms);
    void schedulePduSession(int64_t now_ms);
    void deliverPduSessionAccept(int64_t now_ms);

    const SignalingConfig &m_cfg;
    EventBus &m_bus;
    TimerWheel &m_timers;
    Emit m_emit;
    int m_ueId{0};
    double m_lastPropDelayMs{0.0};

    NasState m_state{NasState::Deregistered};

    TimerWheel::Id m_t3510Id{TimerWheel::kInvalid};
    TimerWheel::Id m_authId{TimerWheel::kInvalid};
    TimerWheel::Id m_secModeId{TimerWheel::kInvalid};
    TimerWheel::Id m_pduId{TimerWheel::kInvalid};
};

const char *nasStateName(NasState s);

} // namespace ntn::signaling
