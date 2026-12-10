#include "mac_prach_fsm.hpp"

namespace ntn::signaling
{

MacPrachFsm::MacPrachFsm(const SignalingConfig &cfg, EventBus &bus, uint64_t seed)
    : m_cfg{cfg}, m_bus{bus}, m_rng{seed ? seed : 0xBEEFFACEull}
{
}

void MacPrachFsm::onPrachTx(int64_t /*now_ms*/, int rapid, int attempt, double snrDb, double prop_delay_ms)
{
    const double sigma_ns = static_cast<double>(m_cfg.sigma_ta_ns);
    std::normal_distribution<double> jitter(0.0, sigma_ns);
    // RAR-encoded TA reflects the gNB-observed round-trip (UE→gNB→UE),
    // matching applied_ta_ms = N_UE_TA + N_common_TA in NtnDerived.
    const double ta_true_ns = 2.0 * prop_delay_ms * 1e6;
    const double ta_meas_ns = ta_true_ns + jitter(m_rng);
    m_bus.publish(EvRachIndication{rapid, ta_meas_ns, snrDb, attempt});
}

} // namespace ntn::signaling
