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

#include <gnb/types.hpp>
#include <lib/ntn/access/cell_access_coordinator.hpp>
#include <lib/ntn/ntn_runtime.hpp>
#include <lib/rls/delay_queue.hpp>
#include <lib/rls/rls_pdu.hpp>
#include <lib/udp/server.hpp>
#include <random>
#include <utils/nts.hpp>

namespace nr::gnb
{

class RlsUdpTask : public NtsTask
{
  private:
    struct UeInfo
    {
        uint64_t sti{};
        InetAddress address;
        int64_t lastSeen{};
        Vector3 lastUePos{};
        ntn::NtnLinkState ntnLink{};
        ntn::NtnDerived lastDerived{};
        bool hasDerived{};
        int64_t lastCsiLogMs{};
        bool accessGranted{};
        bool accessFailed{};
    };

  private:
    std::unique_ptr<Logger> m_logger;
    udp::UdpServer *m_server;
    NtsTask *m_ctlTask;
    uint64_t m_sti;
    Vector3 m_phyLocation;
    int64_t m_lastLoop;
    std::unordered_map<uint64_t, int> m_stiToUe;
    std::unordered_map<int, UeInfo> m_ueMap;
    int m_newIdCounter;

    std::unique_ptr<ntn::NtnRuntime> m_ntn;
    rls::DelayQueue m_delayQueue;
    int64_t m_lastNtnSnapshot{};
    std::mt19937_64 m_harqRng{0xCAFEBABEull};
    std::unique_ptr<ntn::access::CellAccessCoordinator> m_access;

    friend class GnbCmdHandler;

  public:
    explicit RlsUdpTask(TaskBase *base, uint64_t sti, Vector3 phyLocation);
    ~RlsUdpTask() override = default;

  protected:
    void onStart() override;
    void onLoop() override;
    void onQuit() override;

  private:
    void receiveRlsPdu(const InetAddress &addr, std::unique_ptr<rls::RlsMessage> &&msg);
    void sendRlsPdu(int ueId, const InetAddress &addr, const rls::RlsMessage &msg);
    void heartbeatCycle(int64_t time);
    void drainDelayQueue();
    double updateLinkGeometry(UeInfo &ue, int64_t wall_unix_ms);
    void logNtnSnapshotIfDue(int64_t wall_unix_ms);
    ntn::NtnPosition uePosAsNtn(const UeInfo &ue) const;
    ntn::NtnPosition gnbPosForLink(const ntn::NtnSample &sat_now) const;
    void processAccess(int64_t nowUnixMs);
    void grantAccess(uint64_t sti);

  public:
    void initialize(NtsTask *ctlTask);
    void send(int ueId, const rls::RlsMessage &msg);
};

} // namespace nr::gnb
