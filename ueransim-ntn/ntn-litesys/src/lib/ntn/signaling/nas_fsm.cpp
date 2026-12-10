//
// NAS FSM. See nas_fsm.hpp.
//

#include "nas_fsm.hpp"
#include "oai_log_format.hpp"

namespace ntn::signaling
{

const char *nasStateName(NasState s)
{
    switch (s)
    {
    case NasState::Deregistered: return "Deregistered";
    case NasState::RegisterInitiated: return "RegisterInitiated";
    case NasState::Authenticating: return "Authenticating";
    case NasState::SecurityMode: return "SecurityMode";
    case NasState::Registered: return "Registered";
    case NasState::PduSessionActive: return "PduSessionActive";
    }
    return "?";
}

NasFsm::NasFsm(const SignalingConfig &cfg, EventBus &bus, TimerWheel &timers, Emit emit, int ueId)
    : m_cfg{cfg}, m_bus{bus}, m_timers{timers}, m_emit{std::move(emit)}, m_ueId{ueId}
{
}

int NasFsm::scaledTimer(int base_ms) const
{
    return base_ms + static_cast<int>(m_cfg.timer_scale_per_prop_ms * m_lastPropDelayMs);
}

void NasFsm::onRrcConnected(int64_t now_ms)
{
    if (m_state != NasState::Deregistered && m_state != NasState::RegisterInitiated)
        return;
    m_state = NasState::RegisterInitiated;
    m_emit(oai::nasGenInitialRegistration());
    // T3510 starts; but we'll cancel it as soon as the auth request is delivered.
    if (m_t3510Id != TimerWheel::kInvalid)
        m_timers.cancel(m_t3510Id);
    const int t = scaledTimer(m_cfg.t3510_ms);
    m_t3510Id = m_timers.schedule(now_ms + t, [this] {
        if (m_state == NasState::RegisterInitiated)
            m_emit(oai::nasT3510Expired());
    });
    scheduleAuthRequest(now_ms);
}

void NasFsm::onRrcReleased(int64_t /*now_ms*/)
{
    m_state = NasState::Deregistered;
    if (m_t3510Id != TimerWheel::kInvalid) { m_timers.cancel(m_t3510Id); m_t3510Id = TimerWheel::kInvalid; }
    if (m_authId != TimerWheel::kInvalid) { m_timers.cancel(m_authId); m_authId = TimerWheel::kInvalid; }
    if (m_secModeId != TimerWheel::kInvalid) { m_timers.cancel(m_secModeId); m_secModeId = TimerWheel::kInvalid; }
    if (m_pduId != TimerWheel::kInvalid) { m_timers.cancel(m_pduId); m_pduId = TimerWheel::kInvalid; }
    m_bus.publish(EvNasDeregistered{});
}

void NasFsm::scheduleAuthRequest(int64_t now_ms)
{
    const int delay = m_cfg.auth_request_delay_ms + static_cast<int>(m_lastPropDelayMs);
    const int64_t fire = now_ms + delay;
    m_authId = m_timers.schedule(fire, [this, fire] { deliverAuthRequest(fire); });
}

void NasFsm::deliverAuthRequest(int64_t now_ms)
{
    if (m_state != NasState::RegisterInitiated)
        return;
    m_state = NasState::Authenticating;
    m_emit(oai::nasDownlinkAuthRequest(m_ueId, /*len=*/42));
    m_emit(oai::nasGenAuthResponse());
    scheduleSecurityMode(now_ms);
}

void NasFsm::scheduleSecurityMode(int64_t now_ms)
{
    const int delay = m_cfg.auth_request_delay_ms + static_cast<int>(m_lastPropDelayMs);
    const int64_t fire = now_ms + delay;
    m_secModeId = m_timers.schedule(fire, [this, fire] { deliverSecurityModeCmd(fire); });
}

void NasFsm::deliverSecurityModeCmd(int64_t now_ms)
{
    if (m_state != NasState::Authenticating)
        return;
    m_state = NasState::SecurityMode;
    m_emit(oai::securityModeCommand(0));
    m_emit(oai::nasGenSecurityModeComplete());
    m_emit(oai::securityModeComplete());
    completeRegistration(now_ms);
}

void NasFsm::completeRegistration(int64_t now_ms)
{
    m_state = NasState::Registered;
    if (m_t3510Id != TimerWheel::kInvalid)
    {
        m_timers.cancel(m_t3510Id);
        m_t3510Id = TimerWheel::kInvalid;
    }
    m_emit(oai::nasGenRegistrationComplete());
    m_emit(oai::nasUplinkRegComplete());
    m_emit(oai::nasRegistered());
    m_bus.publish(EvNasRegistered{});
    schedulePduSession(now_ms);
}

void NasFsm::schedulePduSession(int64_t now_ms)
{
    m_emit(oai::nasPduSessionEstablishmentRequest());
    const int delay = m_cfg.pdu_session_delay_ms + static_cast<int>(m_lastPropDelayMs);
    const int64_t fire = now_ms + delay;
    m_pduId = m_timers.schedule(fire, [this, fire] { deliverPduSessionAccept(fire); });
}

void NasFsm::deliverPduSessionAccept(int64_t /*now_ms*/)
{
    if (m_state != NasState::Registered)
        return;
    m_state = NasState::PduSessionActive;
    m_emit(oai::nasPduSessionEstablishmentAccept());
}

} // namespace ntn::signaling
