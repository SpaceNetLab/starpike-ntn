//
// This file is a part of UERANSIM project.
// Copyright (c) 2023 ALİ GÜNGÖR.
//
// https://github.com/aligungr/UERANSIM/
// See README, LICENSE, and CONTRIBUTING files for licensing details.
//

#pragma once

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include <lib/ntn/ntn_runtime.hpp>
#include <lib/ntn/mobility/serving_cell_policy.hpp>
#include <lib/ntn/signaling/signaling_stack.hpp>
#include <lib/rls/delay_queue.hpp>
#include <lib/rls/rls_pdu.hpp>
#include <lib/udp/server.hpp>
#include <ue/types.hpp>
#include <utils/nts.hpp>

namespace nr::ue
{

class RlsUdpTask : public NtsTask
{
  private:
    struct CellInfo
    {
        InetAddress address;
        int64_t lastSeen{};
        int dbm{};
        int cellId{};
    };

  private:
    std::unique_ptr<Logger> m_logger;
    udp::UdpServer *m_server;
    NtsTask *m_ctlTask;
    RlsSharedContext* m_shCtx;
    std::vector<InetAddress> m_searchSpace;
    std::unordered_map<uint64_t, CellInfo> m_cells;
    std::unordered_map<int, uint64_t> m_cellIdToSti;
    int64_t m_lastLoop;
    Vector3 m_simPos;
    int m_cellIdCounter;

    std::unique_ptr<ntn::NtnRuntime> m_ntn;
    ntn::NtnLinkState m_ntnLink;
    rls::DelayQueue m_delayQueue;
    int64_t m_lastNtnSnapshot{};
    ntn::NtnDerived m_lastDerived{};
    bool m_hasLastDerived{};

    std::unique_ptr<ntn::signaling::SignalingStack> m_sig;
    std::unique_ptr<ntn::mobility::ServingCellPolicy> m_mobility;
    InetAddress m_mobilitySource;
    InetAddress m_mobilityTarget;

    friend class UeCmdHandler;

  public:
    explicit RlsUdpTask(TaskBase *base, RlsSharedContext* shCtx, const std::vector<std::string> &searchSpace);
    ~RlsUdpTask() override = default;

  protected:
    void onStart() override;
    void onLoop() override;
    void onQuit() override;

  private:
    void sendRlsPdu(const InetAddress &addr, const rls::RlsMessage &msg);
    void receiveRlsPdu(const InetAddress &addr, std::unique_ptr<rls::RlsMessage> &&msg);
    void onSignalChangeOrLost(int cellId);
    void heartbeatCycle(uint64_t time, const Vector3 &simPos);
    void drainDelayQueue();
    double updateLinkGeometry(int64_t wall_unix_ms);
    void logNtnSnapshotIfDue(int64_t wall_unix_ms);
    void processMobility(int64_t nowUnixMs);
    [[nodiscard]] bool mobilityHeartbeatAllowed(const InetAddress &address) const;

  public:
    void initialize(NtsTask *ctlTask);
    void send(int cellId, const rls::RlsMessage &msg);
};

} // namespace nr::ue
