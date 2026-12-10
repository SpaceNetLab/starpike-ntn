//
// OAI-style log line formatters. All centralized here so grep-based analyzers
// over `ntn-litesys/logs/ue-*.log` and `exp/results/regen-1pair/ue-1.log`
// can use the same patterns interchangeably.
//
// Each function returns a string with a leading layer tag (e.g. "[NR_RRC]")
// and content matching OAI's log shape. The host logger adds its own
// timestamp / level prefix.
//

#pragma once

#include <cstdint>
#include <string>

namespace ntn::signaling
{

// Convert a wall-clock millisecond timestamp into a 5G NR (frame, slot) pair
// assuming 15 kHz SCS (10 slots/frame, 1 ms/slot).
struct FrameSlot
{
    int frame; // 0..1023
    int slot;  // 0..9
};
FrameSlot frameSlotFromMs(int64_t wall_ms);

namespace oai
{

// PRACH / RAR / Msg3
std::string prachTx(int ueId, FrameSlot fs, int preambleIndex, double powerDbm, int attempt, int maxAttempt);
std::string prachPlace(int ueId, FrameSlot fs, int preambleIndex, int prachPos);
std::string macRarFailed(int ueId);
std::string phyRarMsg2Decoded(int ueId, int raRnti);
std::string foundRarRapid(int ueId, int rapid);
std::string msg3Tx(FrameSlot fs);
std::string raSuccess(int ueId, FrameSlot fs);
std::string raFailedTransMax(int ueId, int max);

// SI acquisition
std::string sib1Decoded();
std::string sib2Found();
std::string sib19Found();
std::string sib19TimerLine(int t430_ms, int sib19_timer_ms);
std::string ueDecodingSi(int ueId, FrameSlot fs);

// RRC
std::string rrcSetupReceived(int ueId);
std::string rrcSetupCompleteGen(int ueId, int bytes);
std::string rrcStateConnected();
std::string rrcStateIdle();
std::string rrcReleaseReceived(const std::string &cause);
std::string securityModeCommand(int gnbId);
std::string securityModeComplete();
std::string rrcCapabilityEnquiry(int gnbId);
std::string rrcReconfRadioBearer();
std::string rrcReconfMeasurement();
std::string rrcReconfNtnConfig();
std::string rrcReconfCompleteGen(int bytes);
std::string t300Expired();
std::string t310Started();
std::string t310Expired();
std::string n310Increment(int n310, int max);
std::string rlfDetected();

// NAS
std::string nasGenInitialRegistration();
std::string nasDownlinkAuthRequest(int ueId, int len);
std::string nasGenAuthResponse();
std::string nasGenSecurityModeComplete();
std::string nasGenRegistrationComplete();
std::string nasUplinkRegComplete();
std::string nasPduSessionEstablishmentRequest();
std::string nasPduSessionEstablishmentAccept();
std::string nasT3510Expired();
std::string nasRegistered();

// PHY / MAC / RLC additions for the full-stack extension.
std::string phyCsi(int cellId, int cqi, double snrDb, double rsrpDbm);
std::string phyRsrp(int cellId, double rsrpDbm, double rsrqDb);
std::string macRachIndication(int rapid, double taMeasNs, double snrDb, int attempt);
std::string macHarqAlloc(int pid, bool ul, int rv, int ndi);
std::string macHarqAck(int pid, bool ul, uint32_t pduId);
std::string macHarqNack(int pid, bool ul, uint32_t pduId, int retx);
std::string macHarqFailure(int pid, bool ul);
std::string macCeTa(int stepTc, double measErrUs);
std::string rlcUmTraffic(uint32_t sdus, uint32_t bytes);
std::string rrcMeasReportA3(int targetCell, double rsrpDbm);
std::string rrcMeasReportA5(int targetCell, double rsrpDbm);
std::string rrcHandoverCommand(int targetCell);

} // namespace oai
} // namespace ntn::signaling
