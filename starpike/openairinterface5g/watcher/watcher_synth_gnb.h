/*
 * watcher_synth_gnb.h — gNB-side PHY-Less synthesizer for the Watcher LITE path.
 *
 *  watcher_gnb_ul_indications(): in place of phy_procedures_gNB_uespec_RX, fill
 *    NR_UL_IND_t (CRC + RX_data from the UL sideband, UCI HARQ-ACK, no decode).
 *  watcher_gnb_dl_ship(): in place of phy_procedures_gNB_TX, push the scheduled
 *    DL MAC PDUs (from sched_response.TX_req) to the DL sideband (no encode/I-Q).
 *
 * Mirrors OAI-native code (nr_fill_indication and the uespec_RX loop).
 */
#ifndef WATCHER_SYNTH_GNB_H
#define WATCHER_SYNTH_GNB_H

#include "NR_PHY_INTERFACE/NR_IF_Module.h" /* NR_UL_IND_t, NR_Sched_Rsp_t */
#include "watcher_sideband.h"              /* WATCHER_SYNTH_* result bits */

#ifdef __cplusplus
extern "C" {
#endif

struct PHY_VARS_gNB_s;

int watcher_gnb_ul_indications(struct PHY_VARS_gNB_s *gNB, int frame_rx, int slot_rx, NR_UL_IND_t *UL_INFO);
int watcher_gnb_dl_ship(struct PHY_VARS_gNB_s *gNB, NR_Sched_Rsp_t *sched, int frame_tx, int slot_tx);

/* Freeze the per-slot routing decision before the scheduler starts emitting
 * DCI callbacks. Capture and flush then use the same slot/epoch snapshot. */
void watcher_gnb_dci_slot_begin(int frame_tx, int slot_tx, int slots_per_frame);

/* Phase C Option C: capture one fully-built DCI (called as a weak hook from the
 * MAC's fill_dci_pdu_rel15). Buffers per-slot; watcher_gnb_dl_ship flushes the
 * bundle to the sideband DCI ring. No-op unless LITE. */
void watcher_gnb_capture_dci(int rnti, int format, int ss_type, int coreset_type,
                             int n_cce, int aggr, int payload_bits, const unsigned char *payload);

/* Phase B guard: returns 1 when it is safe to commit a REAL<->LITE switch, i.e.
 * no UL HARQ retransmission (soft-combine) is in flight on any active ULSCH —
 * switching mid-combine would lose the gNB soft buffer / the LITE synth's ideal
 * CRC would mask a real retx. Consulted by the master (gNB) only. */
int watcher_gnb_guard_ok(struct PHY_VARS_gNB_s *gNB);

#ifdef __cplusplus
}
#endif

#endif /* WATCHER_SYNTH_GNB_H */
