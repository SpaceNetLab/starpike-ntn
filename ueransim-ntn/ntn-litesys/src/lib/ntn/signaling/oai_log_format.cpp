//
// OAI-style log line formatters. See oai_log_format.hpp.
// Format strings adapted to match patterns observed in
// exp/results/regen-1pair/ue-1.log so existing grep/awk pipelines keep working.
//

#include "oai_log_format.hpp"

#include <cstdarg>
#include <cstdio>

namespace ntn::signaling
{

FrameSlot frameSlotFromMs(int64_t wall_ms)
{
    if (wall_ms < 0)
        wall_ms = 0;
    int64_t total_slots = wall_ms; // 15 kHz SCS: 1 slot/ms
    int slot = static_cast<int>(total_slots % 10);
    int frame = static_cast<int>((total_slots / 10) % 1024);
    return {frame, slot};
}

namespace oai
{

static std::string fmt(const char *f, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, f);
    int n = std::vsnprintf(buf, sizeof(buf), f, ap);
    va_end(ap);
    if (n < 0)
        return {};
    return std::string{buf, static_cast<size_t>(n < (int)sizeof(buf) ? n : (int)sizeof(buf) - 1)};
}

// ---- PRACH / RAR / Msg3 ----
std::string prachTx(int ueId, FrameSlot fs, int preambleIndex, double powerDbm, int attempt, int maxAttempt)
{
    return fmt("[NR_MAC] [UE %d][RAPROC] PRACH tx frame.slot %d.%d preambleIndex %d power %.1fdBm (attempt %d/%d)",
               ueId, fs.frame, fs.slot, preambleIndex, powerDbm, attempt, maxAttempt);
}
std::string prachPlace(int ueId, FrameSlot fs, int preambleIndex, int prachPos)
{
    return fmt("[PHY] PRACH [UE %d] in frame.slot %d.%d, placing PRACH in position %d, preamble_offset 0, "
               "preambleIndex = %d",
               ueId, fs.frame, fs.slot, prachPos, preambleIndex);
}
std::string macRarFailed(int ueId)
{
    return fmt("[MAC] [UE %d] RAR reception failed", ueId);
}
std::string phyRarMsg2Decoded(int ueId, int raRnti)
{
    return fmt("[PHY] [UE %d] RAR-Msg2 decoded RA-RNTI %04x", ueId, raRnti);
}
std::string foundRarRapid(int ueId, int rapid)
{
    return fmt("[NR_MAC] [UE %d][RAPROC][RA-RNTI 003b] Found RAR with the intended RAPID %d", ueId, rapid);
}
std::string msg3Tx(FrameSlot fs)
{
    return fmt("[NR_MAC] [RAPROC][%d.%d] RA-Msg3 transmitted", fs.frame, fs.slot);
}
std::string raSuccess(int ueId, FrameSlot fs)
{
    return fmt("[NR_MAC] [UE %d][%d.%d][RAPROC] 4-Step RA procedure succeeded. CBRA: Contention Resolution is "
               "successful",
               ueId, fs.frame, fs.slot);
}
std::string raFailedTransMax(int ueId, int max)
{
    return fmt("[NR_MAC] [UE %d][RAPROC] RA failed after %d preamble transmissions (preambleTransMax)", ueId, max);
}

// ---- SI ----
std::string sib1Decoded() { return "[NR_RRC] SIB1 decoded"; }
std::string sib2Found() { return "[NR_RRC] Found SIB2"; }
std::string sib19Found() { return "[NR_RRC] Found SIB19"; }
std::string sib19TimerLine(int t430_ms, int sib19_timer_ms)
{
    return fmt("[NR_RRC] val430:%d s, T430:%d ms, sib19_timer:%d ms", t430_ms / 1000, t430_ms, sib19_timer_ms);
}
std::string ueDecodingSi(int ueId, FrameSlot fs)
{
    return fmt("[NR_RRC] [UE %d] %d:%d Decoding SI", ueId, fs.frame, fs.slot);
}

// ---- RRC ----
std::string rrcSetupReceived(int ueId)
{
    return fmt("[NR_RRC] [UE%d][RAPROC] Logical Channel DL-CCCH (SRB0), Received NR_RRCSetup", ueId);
}
std::string rrcSetupCompleteGen(int ueId, int bytes)
{
    return fmt("[NR_RRC] [UE %d][RAPROC] Logical Channel UL-DCCH (SRB1), Generating RRCSetupComplete (bytes %d)",
               ueId, bytes);
}
std::string rrcStateConnected() { return "[NR_RRC] State = NR_RRC_CONNECTED"; }
std::string rrcStateIdle() { return "[NR_RRC] State = NR_RRC_IDLE"; }
std::string rrcReleaseReceived(const std::string &cause)
{
    return fmt("[NR_RRC] RRC Release received (cause=%s)", cause.c_str());
}
std::string securityModeCommand(int gnbId)
{
    return fmt("[NR_RRC] Received securityModeCommand (gNB %d)", gnbId);
}
std::string securityModeComplete()
{
    return "[NR_RRC] Receiving from SRB1 (DL-DCCH), encoding securityModeComplete";
}
std::string rrcCapabilityEnquiry(int gnbId)
{
    return fmt("[NR_RRC] Received Capability Enquiry (gNB %d)", gnbId);
}
std::string rrcReconfRadioBearer() { return "[NR_RRC] RRCReconfiguration includes radio Bearer Configuration"; }
std::string rrcReconfMeasurement() { return "[NR_RRC] RRCReconfiguration includes Measurement Configuration"; }
std::string rrcReconfNtnConfig() { return "[NR_RRC] RRCReconfiguration includes ntn-Config update"; }
std::string rrcReconfCompleteGen(int bytes)
{
    return fmt("[NR_RRC] Logical Channel UL-DCCH (SRB1), Generating RRCReconfigurationComplete (bytes %d)", bytes);
}
std::string t300Expired() { return "[NR_RRC] T300 expired, returning to RRC_IDLE"; }
std::string t310Started() { return "[NR_RRC] T310 started (out-of-sync detected)"; }
std::string t310Expired() { return "[NR_RRC] T310 expired -> Radio Link Failure"; }
std::string n310Increment(int n310, int max)
{
    return fmt("[NR_RRC] Out-of-sync indication: N310 = %d/%d", n310, max);
}
std::string rlfDetected() { return "[NR_RRC] Radio Link Failure detected, releasing connection"; }

// ---- NAS ----
std::string nasGenInitialRegistration() { return "[NAS] Generate Initial NAS Message: Registration Request"; }
std::string nasDownlinkAuthRequest(int ueId, int len)
{
    return fmt("[NAS] [UE %d] Received NAS_DOWNLINK_DATA_IND type FGS_AUTHENTICATION_REQUEST with length %d", ueId,
               len);
}
std::string nasGenAuthResponse() { return "[NAS] Generate Authentication Response"; }
std::string nasGenSecurityModeComplete() { return "[NAS] Generate Security Mode Complete"; }
std::string nasGenRegistrationComplete() { return "[NAS] Generate Registration Complete"; }
std::string nasUplinkRegComplete() { return "[NAS] Send NAS_UPLINK_DATA_REQ message(RegistrationComplete)"; }
std::string nasPduSessionEstablishmentRequest()
{
    return "[NAS] Generate PDU Session Establishment Request";
}
std::string nasPduSessionEstablishmentAccept()
{
    return "[NAS] Received PDU Session Establishment Accept";
}
std::string nasT3510Expired() { return "[NAS] T3510 expired, retransmitting Registration Request"; }
std::string nasRegistered() { return "[NAS] State: 5GMM-REGISTERED"; }

// ---- PHY / MAC / RLC (full-stack extension) ----
std::string phyCsi(int cellId, int cqi, double snrDb, double rsrpDbm)
{
    return fmt("[NR_PHY] CSI.indication cellId=%d cqi=%d snr=%.1fdB rsrp=%.1fdBm", cellId, cqi, snrDb, rsrpDbm);
}
std::string phyRsrp(int cellId, double rsrpDbm, double rsrqDb)
{
    return fmt("[NR_PHY] RSRP report cellId=%d rsrp=%.1fdBm rsrq=%.1fdB", cellId, rsrpDbm, rsrqDb);
}
std::string macRachIndication(int rapid, double taMeasNs, double snrDb, int attempt)
{
    return fmt("[NR_MAC] RACH.indication rapid=%d ta_meas=%.0fns snr=%.1fdB attempt=%d", rapid, taMeasNs, snrDb,
               attempt);
}
std::string macHarqAlloc(int pid, bool ul, int rv, int ndi)
{
    return fmt("[NR_MAC] HARQ %s alloc pid=%d rv=%d ndi=%d", ul ? "UL" : "DL", pid, rv, ndi);
}
std::string macHarqAck(int pid, bool ul, uint32_t pduId)
{
    return fmt("[NR_MAC] HARQ %s ACK pid=%d pduId=%u", ul ? "UL" : "DL", pid, pduId);
}
std::string macHarqNack(int pid, bool ul, uint32_t pduId, int retx)
{
    return fmt("[NR_MAC] HARQ %s NACK pid=%d pduId=%u retx=%d", ul ? "UL" : "DL", pid, pduId, retx);
}
std::string macHarqFailure(int pid, bool ul)
{
    return fmt("[NR_MAC] HARQ %s pid=%d max_retx exhausted -> failure", ul ? "UL" : "DL", pid);
}
std::string macCeTa(int stepTc, double measErrUs)
{
    return fmt("[NR_MAC] TA MAC CE step=%+d (16*Tc), measured_err=%.2fus", stepTc, measErrUs);
}
std::string rlcUmTraffic(uint32_t sdus, uint32_t bytes)
{
    return fmt("[NR_RLC] UM SDUs=%u bytes=%u (1:1 SDU=PDU stub)", sdus, bytes);
}
std::string rrcMeasReportA3(int targetCell, double rsrpDbm)
{
    return fmt("[NR_RRC] MeasurementReport event=A3 targetCell=%d rsrp=%.1fdBm", targetCell, rsrpDbm);
}
std::string rrcMeasReportA5(int targetCell, double rsrpDbm)
{
    return fmt("[NR_RRC] MeasurementReport event=A5 targetCell=%d rsrp=%.1fdBm", targetCell, rsrpDbm);
}
std::string rrcHandoverCommand(int targetCell)
{
    return fmt("[NR_RRC] RRCReconfiguration with reconfigurationWithSync (CHO target cellId=%d)", targetCell);
}

} // namespace oai
} // namespace ntn::signaling
