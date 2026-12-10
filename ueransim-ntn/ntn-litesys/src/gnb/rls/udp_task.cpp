//
// This file is a part of UERANSIM project.
// Copyright (c) 2023 ALİ GÜNGÖR.
//
// https://github.com/aligungr/UERANSIM/
// See README, LICENSE, and CONTRIBUTING files for licensing details.
//

#include "udp_task.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <set>

#include <gnb/nts.hpp>
#include <lib/ntn/ntn_config.hpp>
#include <lib/ntn/ntn_geometry.hpp>
#include <lib/ntn/signaling/phy_lite.hpp>
#include <utils/common.hpp>
#include <utils/constants.hpp>
#include <utils/libc_error.hpp>

static constexpr const int BUFFER_SIZE = 16384;

static constexpr const int LOOP_PERIOD = 1000;
static constexpr const int RECEIVE_TIMEOUT = 200;
static constexpr const int RECEIVE_TIMEOUT_NTN = 50;
static constexpr const int NTN_SNAPSHOT_PERIOD_MS = 1000;
static constexpr const int HEARTBEAT_THRESHOLD = 15000; // NTN-tuned

static constexpr const int MIN_ALLOWED_DBM = -120;

static constexpr const size_t MAX_UE_COUNT = 1024;

static int EstimateSimulatedDbm(const Vector3 &myPos, const Vector3 &uePos)
{
    double deltaX = static_cast<double>(myPos.x) - static_cast<double>(uePos.x);
    double deltaY = static_cast<double>(myPos.y) - static_cast<double>(uePos.y);
    double deltaZ = static_cast<double>(myPos.z) - static_cast<double>(uePos.z);

    double distSq = deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ;
    int distance = static_cast<int>(std::sqrt(distSq));
    if (distance == 0)
        return -1; // 0 may be confusing for people
    return -distance;
}

namespace nr::gnb
{

RlsUdpTask::RlsUdpTask(TaskBase *base, uint64_t sti, Vector3 phyLocation)
    : m_server{}, m_ctlTask{}, m_sti{sti}, m_phyLocation{phyLocation}, m_lastLoop{}, m_stiToUe{}, m_ueMap{},
      m_newIdCounter{}
{
    m_logger = base->logBase->makeUniqueLogger("rls-udp");

    try
    {
        m_server = new udp::UdpServer(base->config->linkIp, cons::RadioLinkPort);
    }
    catch (const LibError &e)
    {
        m_logger->err("RLS failure [%s]", e.what());
        quit();
        return;
    }

    // NOTE(bxhu): NTN Specific
    const auto &ntnCfg = base->config->ntn;
    if (ntnCfg.enabled)
    {
        try
        {
            m_ntn = std::make_unique<ntn::NtnRuntime>();
            m_ntn->initialize(ntnCfg, ntn::configFileDir(base->config->configFilePath));
            if (ntnCfg.mode == ntn::NtnMode::Transparent)
                m_phyLocation = Vector3{static_cast<int>(ntnCfg.gnb->x), static_cast<int>(ntnCfg.gnb->y),
                                        static_cast<int>(ntnCfg.gnb->z)};
            m_logger->info("NTN enabled (mode=%s, trace=%s, startUnixMs=%ld)",
                           ntnCfg.mode == ntn::NtnMode::Transparent ? "transparent" : "regenerative",
                           ntnCfg.trace.file.c_str(), static_cast<long>(ntnCfg.trace.startUnixMs));
        }
        catch (const std::exception &e)
        {
            m_logger->err("NTN init failed: %s", e.what());
            m_ntn.reset();
        }
    }
    else
    {
        m_logger->info("NTN disabled");
    }

    if (ntnCfg.access.enabled)
    {
        m_access = std::make_unique<ntn::access::CellAccessCoordinator>(ntnCfg.access);
        m_logger->info("[NTN][ACCESS] enabled activation_unix_ms=%ld occasion_ms=%d preambles=%d "
                       "preambleTransMax=%d backoff_ms=%d..%d",
                       static_cast<long>(ntnCfg.access.activationUnixMs), ntnCfg.access.occasionPeriodMs,
                       ntnCfg.access.preambleCount, ntnCfg.access.preambleTransMax,
                       ntnCfg.access.backoffMinMs, ntnCfg.access.backoffMaxMs);
    }
}

void RlsUdpTask::onStart()
{
}

void RlsUdpTask::onLoop()
{
    auto current = utils::CurrentTimeMillis();
    processAccess(current);
    if (current - m_lastLoop > LOOP_PERIOD)
    {
        m_lastLoop = current;
        heartbeatCycle(current);
    }

    drainDelayQueue();
    logNtnSnapshotIfDue(current);

    if (m_ntn && m_ntn->isExhausted(current))
    {
        m_logger->warn("[NTN] trace exhausted (end=%.0fms); shutting down gNB",
                       m_ntn->traceEndMs());
        std::exit(0);
    }

    uint8_t buffer[BUFFER_SIZE];
    InetAddress peerAddress;

    const int recvTimeout = m_ntn ? RECEIVE_TIMEOUT_NTN : RECEIVE_TIMEOUT;
    int size = m_server->Receive(buffer, BUFFER_SIZE, recvTimeout, peerAddress);
    if (size > 0)
    {
        auto rlsMsg = rls::DecodeRlsMessage(OctetView{buffer, static_cast<size_t>(size)});
        if (rlsMsg == nullptr)
            m_logger->err("Unable to decode RLS message");
        else
            receiveRlsPdu(peerAddress, std::move(rlsMsg));
    }
}

void RlsUdpTask::onQuit()
{
    delete m_server;
}

void RlsUdpTask::receiveRlsPdu(const InetAddress &addr, std::unique_ptr<rls::RlsMessage> &&msg)
{
    if (msg->msgType == rls::EMessageType::HEARTBEAT)
    {
        const Vector3 uePos = ((const rls::RlsHeartBeat &)*msg).simPos;

        int ueId = 0;
        if (m_stiToUe.count(msg->sti))
        {
            ueId = m_stiToUe[msg->sti];
            m_ueMap[ueId].address = addr;
            m_ueMap[ueId].lastSeen = utils::CurrentTimeMillis();
            m_ueMap[ueId].lastUePos = uePos;
        }
        else
        {
            if (m_ueMap.size() >= MAX_UE_COUNT)
            {
                m_logger->warn("Max UE count reached, rejecting new UE");
                return;
            }

            ueId = ++m_newIdCounter;

            m_stiToUe[msg->sti] = ueId;
            m_ueMap[ueId].sti = msg->sti;
            m_ueMap[ueId].address = addr;
            m_ueMap[ueId].lastSeen = utils::CurrentTimeMillis();
            m_ueMap[ueId].lastUePos = uePos;
            if (m_access)
            {
                m_access->observe(msg->sti, utils::CurrentTimeMillis());
                m_logger->info("[NTN][ACCESS] arrival ueId=%d ue_sti=%lu pending=%zu", ueId,
                               static_cast<unsigned long>(msg->sti), m_access->pendingCount());
            }
            else
            {
                m_ueMap[ueId].accessGranted = true;
                auto w = std::make_unique<NmGnbRlsToRls>(NmGnbRlsToRls::SIGNAL_DETECTED);
                w->ueId = ueId;
                m_ctlTask->push(std::move(w));
            }
        }

        int dbm;
        if (m_ntn) // NTN mode
        {
            const int64_t wall = m_ntn->wallClockUnixMs();
            updateLinkGeometry(m_ueMap[ueId], wall); // NOTE(bxhu): core for NTN
            dbm = static_cast<int>(std::lround(m_ueMap[ueId].lastDerived.pseudo_dbm));
        }
        else // Original LTE mode
        {
            dbm = EstimateSimulatedDbm(m_phyLocation, uePos);
        }

        if (dbm < MIN_ALLOWED_DBM)
        {
            return;
        }

        if (m_access && !m_ueMap[ueId].accessGranted)
            return;

        rls::RlsHeartBeatAck ack{m_sti};
        ack.dbm = dbm;

        sendRlsPdu(ueId, addr, ack);
        return;
    }

    if (!m_stiToUe.count(msg->sti))
    {
        // if no HB received yet, and the message is not HB, then ignore the message
        return;
    }

    // HARQ FSM observation hook: when a *signaling* (RRC) PDU_TRANSMISSION
    // arrives, sample the NTN-LEO BLER waterfall and emit RLS_HARQ_FEEDBACK
    // with the deterministic pid = pduId % N convention. DATA-plane PDUs are
    // skipped — see the matching note in ue/rls/udp_task.cpp; with the
    // current ctl_task hard-coding pduId=0 for data, including them would
    // collapse every ping/iperf packet onto pid 0 and produce a feedback
    // storm. Real PDU delivery (the push into m_ctlTask below) is unchanged.
    if (m_ntn && msg->msgType == rls::EMessageType::PDU_TRANSMISSION)
    {
        const int ueId = m_stiToUe[msg->sti];
        auto &ue = m_ueMap[ueId];
        const auto &p = (const rls::RlsPduTransmission &)*msg;
        if (ue.hasDerived && p.pduType == rls::EPduType::RRC)
        {
            const auto &cfg = m_ntn->config();
            const int mcs = cfg.signaling.default_mcs;
            const int N = cfg.signaling.harq_processes > 0 ? cfg.signaling.harq_processes : 8;
            const double snr = ue.lastDerived.snr_db;
            const int cqi = ntn::signaling::PhyLite::snrToCqi(snr);
            const double bler = ntn::signaling::PhyLite::blerLookup(mcs, snr);
            std::uniform_real_distribution<double> u(0.0, 1.0);
            const bool ack = u(m_harqRng) >= bler;
            const int pid = static_cast<int>(p.pduId % static_cast<uint32_t>(N));
            rls::RlsHarqFeedback fb{m_sti};
            fb.harqPid = static_cast<uint8_t>(pid);
            fb.ack = ack ? 1u : 0u;
            fb.pduId = p.pduId;
            sendRlsPdu(ueId, addr, fb);

            // Throttled gNB-side PHY/MAC log lines so ./ntn_gnb.txt mirrors
            // the UE's [NTN][NR_*] line shapes.
            const int64_t wall = m_ntn->wallClockUnixMs();
            const int csi_period = cfg.signaling.csi_period_ms > 0 ? cfg.signaling.csi_period_ms : 200;
            if (ue.lastCsiLogMs == 0 || (wall - ue.lastCsiLogMs) >= csi_period)
            {
                ue.lastCsiLogMs = wall;
                m_logger->info("[NTN][NR_PHY] gNB-CSI ueId=%d cqi=%d snr=%.1fdB rsrp=%.1fdBm",
                               ueId, cqi, snr, ue.lastDerived.pseudo_dbm);
            }
            m_logger->info("[NTN][NR_MAC] HARQ UL %s gNB->UE pid=%d pduId=%u (snr=%.1fdB bler=%.3f)",
                           ack ? "ACK" : "NACK", pid, p.pduId, snr, bler);
        }
    }

    auto w = std::make_unique<NmGnbRlsToRls>(NmGnbRlsToRls::RECEIVE_RLS_MESSAGE);
    w->ueId = m_stiToUe[msg->sti];
    w->msg = std::move(msg);
    m_ctlTask->push(std::move(w));
}

void RlsUdpTask::processAccess(int64_t nowUnixMs)
{
    if (!m_access)
        return;
    for (const auto &event : m_access->advance(nowUnixMs))
    {
        auto id = m_stiToUe.find(event.sti);
        const int ueId = id == m_stiToUe.end() ? 0 : id->second;
        m_logger->info("[NTN][ACCESS] ueId=%d ue_sti=%lu occasion_unix_ms=%ld preamble=%d attempt=%d "
                       "contenders=%d outcome=%s",
                       ueId, static_cast<unsigned long>(event.sti), static_cast<long>(event.occasionUnixMs),
                       event.preamble, event.attempt, event.contenders, ntn::access::toString(event.outcome));
        if (event.grantsAccess())
            grantAccess(event.sti);
        else if (event.outcome == ntn::access::AccessOutcome::Exhausted && ueId != 0)
            m_ueMap[ueId].accessFailed = true;
    }
}

void RlsUdpTask::grantAccess(uint64_t sti)
{
    auto id = m_stiToUe.find(sti);
    if (id == m_stiToUe.end())
        return;
    const int ueId = id->second;
    auto &ue = m_ueMap[ueId];
    if (ue.accessGranted)
        return;
    ue.accessGranted = true;

    auto w = std::make_unique<NmGnbRlsToRls>(NmGnbRlsToRls::SIGNAL_DETECTED);
    w->ueId = ueId;
    m_ctlTask->push(std::move(w));

    int dbm = EstimateSimulatedDbm(m_phyLocation, ue.lastUePos);
    if (m_ntn)
    {
        updateLinkGeometry(ue, m_ntn->wallClockUnixMs());
        dbm = static_cast<int>(std::lround(ue.lastDerived.pseudo_dbm));
    }
    if (dbm < MIN_ALLOWED_DBM)
        return;
    rls::RlsHeartBeatAck ack{m_sti};
    ack.dbm = dbm;
    sendRlsPdu(ueId, ue.address, ack);
}

void RlsUdpTask::sendRlsPdu(int ueId, const InetAddress &addr, const rls::RlsMessage &msg)
{
    OctetString stream;
    rls::EncodeRlsMessage(msg, stream);

    if (!m_ntn)
    {
        m_server->Send(addr, stream.data(), static_cast<size_t>(stream.length()));
        return;
    }

    double effMs = 0.0;
    auto it = m_ueMap.find(ueId);
    if (it != m_ueMap.end())
    {
        const int64_t wall = m_ntn->wallClockUnixMs();
        effMs = updateLinkGeometry(it->second, wall);
    }
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::microseconds(static_cast<int64_t>(effMs * 1000.0));
    m_delayQueue.enqueue(deadline, addr, std::move(stream));
}

void RlsUdpTask::drainDelayQueue()
{
    if (!m_ntn)
        return;
    const auto now = std::chrono::steady_clock::now();
    m_delayQueue.drainDue(now, [this](const InetAddress &addr, const OctetString &bytes) {
        m_server->Send(addr, bytes.data(), static_cast<size_t>(bytes.length()));
    });
}

ntn::NtnPosition RlsUdpTask::uePosAsNtn(const UeInfo &ue) const
{
    return ntn::NtnPosition{static_cast<double>(ue.lastUePos.x), static_cast<double>(ue.lastUePos.y),
                            static_cast<double>(ue.lastUePos.z)};
}

ntn::NtnPosition RlsUdpTask::gnbPosForLink(const ntn::NtnSample &sat_now) const
{
    const auto &cfg = m_ntn->config();
    if (cfg.mode == ntn::NtnMode::Transparent && cfg.gnb.has_value()) // TRANS
        return cfg.gnb.value();
    return sat_now.pos; // REGEN
}

double RlsUdpTask::updateLinkGeometry(UeInfo &ue, int64_t wall_unix_ms)
{
    if (!m_ntn)
        return 0.0;
    const auto sample = m_ntn->interpolateAt(wall_unix_ms).sample;
    const ntn::NtnPosition gnbPos = gnbPosForLink(sample);
    ue.lastDerived = m_ntn->deriveForLink(uePosAsNtn(ue), gnbPos, sample, wall_unix_ms, ue.ntnLink, ue.sti);
    ue.hasDerived = true;
    return ue.lastDerived.effective_delay_ms;
}

void RlsUdpTask::logNtnSnapshotIfDue(int64_t wall_unix_ms)
{
    if (!m_ntn)
        return;
    if (m_lastNtnSnapshot != 0 && (wall_unix_ms - m_lastNtnSnapshot) < NTN_SNAPSHOT_PERIOD_MS)
        return;
    m_lastNtnSnapshot = wall_unix_ms;

    const auto ts = m_ntn->timeSnapshotNow();
    const char *modeStr = m_ntn->config().mode == ntn::NtnMode::Transparent ? "trans" : "regen";
    const double lag = m_delayQueue.maxDrainLagMs();
    m_delayQueue.resetMaxDrainLag();

    if (m_ueMap.empty())
    {
        m_logger->info("[NTN][%s] t_virt=%ldms t_wall=%ld ue_count=0 drain_lag_max=%.2fms", modeStr,
                       static_cast<long>(ts.virtual_time_ms), static_cast<long>(ts.wall_clock_unix_ms), lag);
        return;
    }

    for (auto &kv : m_ueMap)
    {
        UeInfo &ue = kv.second;
        updateLinkGeometry(ue, wall_unix_ms);
        const auto &d = ue.lastDerived;
        m_logger->info("[NTN][%s] ueId=%d t_virt=%ldms t_wall=%ld dist_ue_sat=%.1fkm dist_sat_gnb=%.1fkm "
                       "service=%.2fms feeder=%.2fms prop=%.2fms N_UE_TA=%.2fms N_common_TA=%.2fms "
                       "applied_TA=%.2fms eff_delay=%.3fms doppler=%.1fkHz "
                       "pseudo_dbm=%.1f drain_lag_max=%.2fms",
                       modeStr, kv.first, static_cast<long>(ts.virtual_time_ms),
                       static_cast<long>(ts.wall_clock_unix_ms), d.dist_ue_sat_m / 1000.0,
                       d.dist_sat_gnb_m / 1000.0, d.service_delay_ms, d.feeder_delay_ms, d.prop_delay_ms,
                       d.N_UE_TA_adj_ms, d.N_common_ta_adj_ms, d.applied_ta_ms,
                       d.effective_delay_ms, d.f_doppler_total_hz / 1000.0, d.pseudo_dbm, lag);
    }
}

void RlsUdpTask::heartbeatCycle(int64_t time)
{
    std::set<int> lostUeId{};
    std::set<uint64_t> lostSti{};

    for (auto &item : m_ueMap)
    {
        if (time - item.second.lastSeen > HEARTBEAT_THRESHOLD)
        {
            lostUeId.insert(item.first);
            lostSti.insert(item.second.sti);
        }
    }

    for (uint64_t sti : lostSti)
    {
        m_stiToUe.erase(sti);
        if (m_access)
            m_access->erase(sti);
    }

    for (int ueId : lostUeId)
        m_ueMap.erase(ueId);

    for (int ueId : lostUeId)
    {
        auto w = std::make_unique<NmGnbRlsToRls>(NmGnbRlsToRls::SIGNAL_LOST);
        w->ueId = ueId;
        m_ctlTask->push(std::move(w));
    }
}

void RlsUdpTask::initialize(NtsTask *ctlTask)
{
    m_ctlTask = ctlTask;
}

void RlsUdpTask::send(int ueId, const rls::RlsMessage &msg)
{
    if (ueId == 0)
    {
        for (auto &ue : m_ueMap)
            send(ue.first, msg);
        return;
    }

    if (!m_ueMap.count(ueId))
    {
        // ignore the message
        return;
    }

    sendRlsPdu(ueId, m_ueMap[ueId].address, msg);
}

} // namespace nr::gnb
