/*
 * watcher_synth_ue.h — UE-side helpers for the Watcher LITE path.
 *
 * Phase A / Option A (control-real, data-via-sideband), step 1 = gNB UL bypass:
 *   watcher_ue_ul_ship(): publish the UL MAC PDU (ul_harq_processes[].payload_AB,
 *   the buffer OAI's MAC filled via nr_ue_get_sdu) to the UL sideband ring so the
 *   gNB synthesizer can consume it instead of decoding PUSCH. The UE still runs
 *   its real TX in this step (gNB just ignores the I/Q); skipping the UE encode
 *   and adding watcher_ue_dl_indications() are later steps.
 *
 * Operates on OAI-native UE structures and the Watcher sideband.
 */
#ifndef WATCHER_SYNTH_UE_H
#define WATCHER_SYNTH_UE_H

#include "PHY/defs_nr_UE.h" /* PHY_VARS_NR_UE, UE_nr_rxtx_proc_t, nr_phy_data_{t,tx_t} */
#include "watcher_sideband.h" /* WATCHER_SYNTH_* result bits */

#ifdef __cplusplus
extern "C" {
#endif

/* Returns WATCHER_SYNTH_* result bits (declared by watcher_sideband.h). */
int watcher_ue_ul_ship(PHY_VARS_NR_UE *UE, const UE_nr_rxtx_proc_t *proc, nr_phy_data_tx_t *phy_data);

/* A-v3 DL bypass: in place of pdsch_processing, consume the DL MAC PDU from the
 * sideband and synthesize the FAPI dl/rx indication to the MAC (no FEP/LLR/LDPC).
 * Mirrors the indication-build tail of nr_ue_dlsch_procedures, including the
 * ACK-barrier join the UE TX thread waits on. Returns 1 if a DLSCH indication
 * The result also reports whether the current peer heartbeat was observed. */
int watcher_ue_dl_indications(PHY_VARS_NR_UE *UE, const UE_nr_rxtx_proc_t *proc, nr_phy_data_t *phy_data);

/* Option C: in place of pdcch_processing, rebuild the DCI indication from the
 * sideband DCI ring (the gNB shipped it) and hand it to the MAC verbatim, so
 * the UE gets its DL/UL grants without decoding PDCCH. Returns 1 if a DCI bundle
 * was delivered, 0 if none this slot. */
int watcher_ue_dl_dci(PHY_VARS_NR_UE *UE, const UE_nr_rxtx_proc_t *proc, nr_phy_data_t *phy_data);

/* Conservative follower-side transition guard. UL retransmission safety is
 * owned by the gNB guard; this blocks an active UE DL soft-combine round. */
int watcher_ue_guard_ok(PHY_VARS_NR_UE *UE);

#ifdef __cplusplus
}
#endif

#endif /* WATCHER_SYNTH_UE_H */
