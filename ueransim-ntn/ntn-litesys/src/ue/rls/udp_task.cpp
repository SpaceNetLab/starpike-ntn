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
#include <netinet/in.h>
#include <set>
#include <stdexcept>

#include <lib/ntn/ntn_config.hpp>
#include <ue/nts.hpp>
#include <utils/common.hpp>
#include <utils/constants.hpp>

static constexpr const int BUFFER_SIZE = 16384;
static constexpr const int LOOP_PERIOD = 1000;
static constexpr const int RECEIVE_TIMEOUT = 200;
static constexpr const int RECEIVE_TIMEOUT_NTN = 50;
static constexpr const int NTN_SNAPSHOT_PERIOD_MS = 1000;
static constexpr const int HEARTBEAT_THRESHOLD = 15000; // NTN-tuned

static constexpr const size_t MAX_CELL_COUNT = 256;

namespace nr::ue
{
namespace
{
bool sameEndpoint(const InetAddress &left, const InetAddress &right)
{
    if (left.getIpVersion() != right.getIpVersion() || left.getPort() != right.getPort())
        return false;
    if (left.getIpVersion() == 4)
    {
        const auto *a = reinterpret_cast<const sockaddr_in *>(left.getSockAddr());
        const auto *b = reinterpret_cast<const sockaddr_in *>(right.getSockAddr());
        return a->sin_addr.s_addr == b->sin_addr.s_addr;
    }
    if (left.getIpVersion() == 6)
    {
        const auto *a = reinterpret_cast<const sockaddr_in6 *>(left.getSockAddr());
        const auto *b = reinterpret_cast<const sockaddr_in6 *>(right.getSockAddr());
        return std::memcmp(&a->sin6_addr, &b->sin6_addr, sizeof(in6_addr)) == 0;
    }
    return false;
}
} // namespace

RlsUdpTask::RlsUdpTask(TaskBase *base, RlsSharedContext *shCtx, const std::vector<std::string> &searchSpace)
    : m_server{}, m_ctlTask{}, m_shCtx{shCtx}, m_searchSpace{}, m_cells{}, m_cellIdToSti{}, m_lastLoop{},
      m_cellIdCounter{}
{
    m_logger = base->logBase->makeUniqueLogger(base->config->getLoggerPrefix() + "rls-udp");

    m_server = new udp::UdpServer();

    for (auto &ip : searchSpace)
        m_searchSpace.emplace_back(ip, cons::RadioLinkPort);

    m_simPos = Vector3{};

    // NOTE(bxhu): NTN Specific
    const auto &ntnCfg = base->config->ntn;
    if (ntnCfg.enabled)
    {
        try
        {
            m_ntn = std::make_unique<ntn::NtnRuntime>();
            m_ntn->initialize(ntnCfg, ntn::configFileDir(base->config->configFilePath));
            m_simPos = Vector3{static_cast<int>(ntnCfg.ue.x), static_cast<int>(ntnCfg.ue.y),
                               static_cast<int>(ntnCfg.ue.z)};
            m_logger->info("NTN enabled (mode=%s, trace=%s, startUnixMs=%ld)",
                           ntnCfg.mode == ntn::NtnMode::Transparent ? "transparent" : "regenerative",
                           ntnCfg.trace.file.c_str(), static_cast<long>(ntnCfg.trace.startUnixMs));
            m_logger->info("[NTN][IDENTITY] ue_sti=%lu", static_cast<unsigned long>(m_shCtx->sti));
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

    if (ntnCfg.mobility.enabled)
    {
        m_mobility = std::make_unique<ntn::mobility::ServingCellPolicy>(ntnCfg.mobility);
        m_mobilitySource = InetAddress{ntnCfg.mobility.sourceGnb, cons::RadioLinkPort};
        m_mobilityTarget = InetAddress{ntnCfg.mobility.targetGnb, cons::RadioLinkPort};
        bool hasSource = false;
        bool hasTarget = false;
        for (const auto &address : m_searchSpace)
        {
            hasSource = hasSource || sameEndpoint(address, m_mobilitySource);
            hasTarget = hasTarget || sameEndpoint(address, m_mobilityTarget);
        }
        if (!hasSource || !hasTarget)
            throw std::runtime_error("NTN mobility endpoints must both be present in gnbSearchList");
        m_logger->info("[NTN][MOBILITY] priming source_gnb=%s target_gnb=%s trigger_unix_ms=%ld ue_sti=%lu",
                       ntnCfg.mobility.sourceGnb.c_str(), ntnCfg.mobility.targetGnb.c_str(),
                       static_cast<long>(ntnCfg.mobility.triggerUnixMs),
                       static_cast<unsigned long>(m_shCtx->sti));
    }

    // NOTE(bxhu): SignalingStack is ONLY on UE side
    // UE logging
    if (ntnCfg.signaling.enabled)
    {
        Logger *log = m_logger.get();
        auto sink = [log](const std::string &line) { log->info("[NTN]%s", line.c_str()); };
        const uint64_t seed = m_shCtx ? static_cast<uint64_t>(m_shCtx->sti) : 0xC0FFEEull;
        /*
        * NOTE: ueId=0 is a shadow-local ID for the per-UE process (used solely for 
        * local logging/FSM). It is neither a global network UE ID nor a gNB RLS ueId. 
        * Hardcoding to 0 is valid under the current single-stack-per-UE (n_contenders=1) 
        * assumption.
        *
        * TODO: For future cross-UE unified modeling, for example, 'multi-UE towards one gNB',
        * then 'UE contention' exists! We need to refactor this to derive a globally unique ueId
        * from the STI, pair ID, or container index.
        */
        m_sig = std::make_unique<ntn::signaling::SignalingStack>(ntnCfg.signaling, std::move(sink),
                                                                 /*ueId=*/0, seed);
        m_logger->info("[NTN] signaling FSM enabled (preambleTransMax=%d, sib19_period_ms=%d)",
                       ntnCfg.signaling.preambleTransMax, ntnCfg.signaling.sib19_period_ms);
    }
}

void RlsUdpTask::onStart()
{
}

// NOTE(bxhu):
// - onCellSync(): setup and start for first-time connection
// - tick(): update 'stack status' when timer++, work in loop
// - EventBus: transmit event across diff layers
void RlsUdpTask::onLoop()
{
    auto current = utils::CurrentTimeMillis();
    processMobility(current);
    if (current - m_lastLoop > LOOP_PERIOD)
    {
        m_lastLoop = current;
        heartbeatCycle(current, m_simPos);
    }

    drainDelayQueue();
    logNtnSnapshotIfDue(current);

    // NOTE(bxhu): NTN signaling emit
    if (m_sig && m_ntn)
    {
        const int64_t wall = m_ntn->wallClockUnixMs();
        m_sig->tick(wall, m_hasLastDerived ? &m_lastDerived : nullptr); // core
    }

    if (m_ntn && m_ntn->isExhausted(current))
    {
        m_logger->warn("[NTN] trace exhausted (end=%.0fms); shutting down UE",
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
            receiveRlsPdu(peerAddress, std::move(rlsMsg)); // NOTE(bxhu): see `onCellSync()`
    }
}

void RlsUdpTask::onQuit()
{
    delete m_server;
}

void RlsUdpTask::sendRlsPdu(const InetAddress &addr, const rls::RlsMessage &msg)
{
    // HARQ FSM observation hook: every UL PDU_TRANSMISSION of *signaling*
    // (RRC) reserves a UL HARQ process keyed by pduId. DATA-plane PDUs are
    // skipped on purpose — they currently ship with pduId=0 (see
    // ctl_task.cpp:handleUplinkDataDelivery), so feeding them through HARQ
    // collapses every ping/iperf packet onto pid 0, producing a NACK storm
    // and spurious RLF. Modelling data-plane HARQ would need a real
    // independent transport-block id, not pduId reuse.
    if (m_sig && msg.msgType == rls::EMessageType::PDU_TRANSMISSION && m_ntn)
    {
        const auto &p = (const rls::RlsPduTransmission &)msg;
        if (p.pduType == rls::EPduType::RRC)
            m_sig->allocateUlHarq(m_ntn->wallClockUnixMs(), p.pduId, static_cast<uint32_t>(p.pdu.length()));
    }

    OctetString stream;
    rls::EncodeRlsMessage(msg, stream);

    // Original LTE mode
    if (!m_ntn)
    {
        m_server->Send(addr, stream.data(), static_cast<size_t>(stream.length()));
        return;
    }

    // NTN mode
    const int64_t wall = m_ntn->wallClockUnixMs();
    const double effMs = updateLinkGeometry(wall);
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

double RlsUdpTask::updateLinkGeometry(int64_t wall_unix_ms)
{
    if (!m_ntn)
        return 0.0;
    const auto sample = m_ntn->interpolateAt(wall_unix_ms).sample;
    const auto &cfg = m_ntn->config();
    const ntn::NtnPosition gnbStatic = cfg.gnb.value_or(ntn::NtnPosition{});
    m_lastDerived = m_ntn->deriveForLink(cfg.ue, gnbStatic, sample, wall_unix_ms, m_ntnLink, m_shCtx->sti);
    m_hasLastDerived = true;
    return m_lastDerived.effective_delay_ms;
}

void RlsUdpTask::logNtnSnapshotIfDue(int64_t wall_unix_ms)
{
    if (!m_ntn)
        return;
    if (m_lastNtnSnapshot != 0 && (wall_unix_ms - m_lastNtnSnapshot) < NTN_SNAPSHOT_PERIOD_MS)
        return;
    m_lastNtnSnapshot = wall_unix_ms;

    const double eff = updateLinkGeometry(wall_unix_ms);
    const auto ts = m_ntn->timeSnapshotNow();
    const char *modeStr = m_ntn->config().mode == ntn::NtnMode::Transparent ? "trans" : "regen";
    m_logger->info("[NTN][%s] t_virt=%ldms t_wall=%ld dist_ue_sat=%.1fkm service=%.2fms feeder=%.2fms prop=%.2fms "
                   "N_UE_TA=%.2fms N_common_TA=%.2fms applied_TA=%.2fms "
                   "eff_delay=%.3fms doppler=%.1fkHz pseudo_dbm=%.1f drain_lag_max=%.2fms",
                   modeStr, static_cast<long>(ts.virtual_time_ms), static_cast<long>(ts.wall_clock_unix_ms),
                   m_lastDerived.dist_ue_sat_m / 1000.0, m_lastDerived.service_delay_ms,
                   m_lastDerived.feeder_delay_ms, m_lastDerived.prop_delay_ms, m_lastDerived.N_UE_TA_adj_ms,
                   m_lastDerived.N_common_ta_adj_ms, m_lastDerived.applied_ta_ms,
                   eff, m_lastDerived.f_doppler_total_hz / 1000.0,
                   m_lastDerived.pseudo_dbm, m_delayQueue.maxDrainLagMs());
    m_delayQueue.resetMaxDrainLag();
}

void RlsUdpTask::send(int cellId, const rls::RlsMessage &msg)
{
    if (m_cellIdToSti.count(cellId))
    {
        auto sti = m_cellIdToSti[cellId];
        sendRlsPdu(m_cells[sti].address, msg);
    }
}

void RlsUdpTask::receiveRlsPdu(const InetAddress &addr, std::unique_ptr<rls::RlsMessage> &&msg)
{
    if (m_mobility && m_mobility->targetOnly() && sameEndpoint(addr, m_mobilitySource))
        return;

    if (msg->msgType == rls::EMessageType::HEARTBEAT_ACK)
    {
        if (!m_cells.count(msg->sti))
        {
            if (m_cells.size() >= MAX_CELL_COUNT)
            {
                m_logger->warn("Max cell count reached, ignoring new cell");
                return;
            }

            m_cells[msg->sti].cellId = ++m_cellIdCounter;
            m_cellIdToSti[m_cells[msg->sti].cellId] = msg->sti;
            if (m_mobility && m_mobility->targetOnly() && sameEndpoint(addr, m_mobilityTarget))
                m_logger->info("[NTN][MOBILITY] target-detected target_cell_id=%d target_sti=%lu ue_sti=%lu",
                               m_cells[msg->sti].cellId, static_cast<unsigned long>(msg->sti),
                               static_cast<unsigned long>(m_shCtx->sti));
        }

        int oldDbm = INT32_MIN;
        if (m_cells.count(msg->sti))
            oldDbm = m_cells[msg->sti].dbm;

        m_cells[msg->sti].address = addr;
        m_cells[msg->sti].lastSeen = utils::CurrentTimeMillis();

        int newDbm = ((const rls::RlsHeartBeatAck &)*msg).dbm;
        m_cells[msg->sti].dbm = newDbm;

        if (oldDbm != newDbm)
            onSignalChangeOrLost(m_cells[msg->sti].cellId);

        if (m_sig && m_ntn)
        {
            const int64_t wall = m_ntn->wallClockUnixMs();
            updateLinkGeometry(wall);
            // NOTE(bxhu): Start point of shadow full-stack, ONLY for first-time init
            m_sig->onCellSync(wall, m_cells[msg->sti].cellId, m_lastDerived.pseudo_dbm,
                              m_lastDerived.prop_delay_ms);
        }
        return;
    }

    if (!m_cells.count(msg->sti))
    {
        // if no HB-ACK received yet, and the message is not HB-ACK, then ignore the message
        return;
    }

    if (msg->msgType == rls::EMessageType::HARQ_FEEDBACK)
    {
        if (m_sig)
        {
            const auto &hf = (const rls::RlsHarqFeedback &)*msg;
            m_sig->onHarqFeedback(hf.harqPid, hf.ack != 0, hf.pduId);
        }
        return;
    }

    auto w = std::make_unique<NmUeRlsToRls>(NmUeRlsToRls::RECEIVE_RLS_MESSAGE);
    w->cellId = m_cells[msg->sti].cellId;
    w->msg = std::move(msg);
    m_ctlTask->push(std::move(w));
}

void RlsUdpTask::onSignalChangeOrLost(int cellId)
{
    int dbm = INT32_MIN;
    if (m_cellIdToSti.count(cellId))
    {
        auto sti = m_cellIdToSti[cellId];
        dbm = m_cells[sti].dbm;
    }

    auto w = std::make_unique<NmUeRlsToRls>(NmUeRlsToRls::SIGNAL_CHANGED);
    w->cellId = cellId;
    w->dbm = dbm;
    m_ctlTask->push(std::move(w));
}

void RlsUdpTask::heartbeatCycle(uint64_t time, const Vector3 &simPos)
{
    std::set<std::pair<uint64_t, int>> toRemove;

    for (auto &cell : m_cells)
    {
        auto delta = time - cell.second.lastSeen;
        if (delta > HEARTBEAT_THRESHOLD)
            toRemove.insert({cell.first, cell.second.cellId});
    }

    for (auto cell : toRemove)
    {
        m_cells.erase(cell.first);
        m_cellIdToSti.erase(cell.second);
    }

    for (auto cell : toRemove)
        onSignalChangeOrLost(cell.second);

    for (auto &addr : m_searchSpace)
    {
        if (!mobilityHeartbeatAllowed(addr))
            continue;
        rls::RlsHeartBeat msg{m_shCtx->sti};
        msg.simPos = simPos;
        sendRlsPdu(addr, msg);
    }
}

void RlsUdpTask::processMobility(int64_t nowUnixMs)
{
    if (!m_mobility)
        return;
    const auto event = m_mobility->advance(nowUnixMs);
    if (!event)
        return;

    std::vector<std::pair<uint64_t, int>> sourceCells;
    for (const auto &item : m_cells)
        if (sameEndpoint(item.second.address, m_mobilitySource))
            sourceCells.emplace_back(item.first, item.second.cellId);

    for (const auto &item : sourceCells)
    {
        m_cells.erase(item.first);
        m_cellIdToSti.erase(item.second);
    }

    m_logger->info("[NTN][MOBILITY] trigger trigger_unix_ms=%ld observed_unix_ms=%ld source_cells=%zu "
                   "source_gnb=%s target_gnb=%s ue_sti=%lu",
                   static_cast<long>(event->triggerUnixMs), static_cast<long>(event->observedUnixMs),
                   sourceCells.size(), m_mobility->config().sourceGnb.c_str(),
                   m_mobility->config().targetGnb.c_str(), static_cast<unsigned long>(m_shCtx->sti));
    for (const auto &item : sourceCells)
        onSignalChangeOrLost(item.second);
}

bool RlsUdpTask::mobilityHeartbeatAllowed(const InetAddress &address) const
{
    if (!m_mobility)
        return true;
    if (sameEndpoint(address, m_mobilitySource))
        return m_mobility->sourceHeartbeatAllowed();
    if (sameEndpoint(address, m_mobilityTarget))
        return m_mobility->targetHeartbeatAllowed();
    return false;
}

void RlsUdpTask::initialize(NtsTask *ctlTask)
{
    m_ctlTask = ctlTask;
}

} // namespace nr::ue
