//
// RRC FSM — lightweight 5G NR RRC + SI acquisition + RLF detection.
//
// Drives:
//   * SIB1/SIB2/SIB19 acquisition + periodic SIB19 re-decoding (T430)
//   * RRC setup / setup complete / state = CONNECTED
//   * Security mode + reconfiguration (radio bearer / measurement / ntn-Config)
//   * Out-of-sync (Qout) → N310 → T310 → RLF → RRC Release
//   * T300 (RRC Setup Request retry on failure)
//
// All state transitions are deterministic functions of NTN inputs and prior
// events. Timer durations are optionally scaled with prop_delay (NTN coupling).
//

#pragma once

#include "event_bus.hpp"
#include <lib/ntn/ntn_types.hpp>

#include <cstdint>
#include <functional>
#include <string>

namespace ntn::signaling
{

enum class RrcState
{
    Idle,
    SiAcquiring,
    Connecting,
    Connected,
    Releasing,
};

class RrcFsm
{
  public:
    using Emit = std::function<void(const std::string &)>;

    RrcFsm(const SignalingConfig &cfg, EventBus &bus, TimerWheel &timers, Emit emit, int ueId);

    // --- Inputs ----------------------------------------------------------

    // First synchronisation to a cell. Triggers SI acquisition.
    void onCellSync(int64_t now_ms, int cellId);

    // Per-tick link quality update; drives Qout/Qin/N310/N311/T310.
    void onLinkSnapshot(int64_t now_ms, double pseudo_dbm, double prop_delay_ms);

    // PHY-fed CSI report (Step 1). Updates the same Qout/Qin path but uses
    // RSRP from the link budget rather than raw pseudo_dbm thresholds.
    void onCsiIndication(int64_t now_ms, const EvCsiIndication &ind, double prop_delay_ms);

    // Successful RA result; promotes Idle/SiAcquiring → Connecting → Connected sequence.
    void onRaSuccess(int64_t now_ms);
    void onRaFailed(int64_t now_ms);

    // External (NAS) request to (re)attach. If currently Connected, triggers
    // RRCConnectionReconfiguration emission. Otherwise marks pending so the
    // RRC will start once SI is acquired and RA completes.
    void requestAttach(int64_t now_ms);

    // Apply a CHO target — triggers RRC release with re-attach to new cell.
    void onHandoverCommand(int64_t now_ms, int targetCellId);

    [[nodiscard]] RrcState state() const { return m_state; }

  private:
    int scaledTimer(int base_ms) const;
    void emitRrcSetupSequence(int64_t now_ms);
    void scheduleSib19Refresh(int64_t now_ms);
    void onSib19Refresh(int64_t now_ms);
    void onT300Expire();
    void onT310Expire();
    void scheduleReconfig(int64_t now_ms);
    void onReconfig(int64_t now_ms);
    void releaseConnection(int64_t now_ms, const std::string &cause);

    const SignalingConfig &m_cfg;
    EventBus &m_bus;
    TimerWheel &m_timers;
    Emit m_emit;
    int m_ueId{0};
    int m_cellId{-1};

    RrcState m_state{RrcState::Idle};
    double m_lastPseudoDbm{0.0};
    double m_lastPropDelayMs{0.0};
    int m_n310{0};
    int m_n311{0};
    bool m_t310Active{false};
    bool m_siAcquired{false};

    TimerWheel::Id m_sib19Id{TimerWheel::kInvalid};
    TimerWheel::Id m_t300Id{TimerWheel::kInvalid};
    TimerWheel::Id m_t310Id{TimerWheel::kInvalid};
    TimerWheel::Id m_reconfigId{TimerWheel::kInvalid};
};

const char *rrcStateName(RrcState s);

} // namespace ntn::signaling
