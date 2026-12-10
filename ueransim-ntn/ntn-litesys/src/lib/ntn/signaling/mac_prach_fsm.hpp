//
// MacPrachFsm — converts a RACH preamble transmission into an
// EvRachIndication carrying a measured TA (ground-truth + Gaussian jitter)
// and the current SNR. This is the PHY/MAC bridge for the RACH FSM.
//
// Reference: 3GPP TS 38.321 §5.1 (RA procedure), §6.1.3.4 (TA MAC CE).
//

#pragma once

#include "event_bus.hpp"
#include <lib/ntn/ntn_types.hpp>

#include <cstdint>
#include <random>

namespace ntn::signaling
{

class MacPrachFsm
{
  public:
    MacPrachFsm(const SignalingConfig &cfg, EventBus &bus, uint64_t seed);

    // Called when the RACH FSM transmits a preamble. Synthesizes a
    // RACH.indication with TA jitter on the ground-truth prop_delay.
    void onPrachTx(int64_t now_ms, int rapid, int attempt, double snrDb, double prop_delay_ms);

  private:
    const SignalingConfig &m_cfg;
    EventBus &m_bus;
    std::mt19937_64 m_rng;
};

} // namespace ntn::signaling
