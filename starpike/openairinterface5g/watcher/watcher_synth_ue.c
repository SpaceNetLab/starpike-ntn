/*
 * watcher_synth_ue.c — UE-side Watcher helpers. See watcher_synth_ue.h.
 * Reads OAI-native UE UL structures and writes the Watcher sideband.
 */
#include "watcher_synth_ue.h"
#include "watcher_sideband.h"
#include "watcher_mode.h"

#include "SCHED_NR_UE/defs.h"               /* nr_fill_dl_indication, nr_fill_rx_indication */
#include "fapi_nr_ue_constants.h"           /* FAPI_NR_RX_PDU_TYPE_* */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static watcher_sb_shm_t *g_sb = NULL;
static int g_sb_tried = 0;

static watcher_sb_shm_t *sb(void)
{
  if (!g_sb && !g_sb_tried) {
    g_sb_tried = 1;
    const char *e = getenv("WATCHER_PAIR_ID");
    g_sb = watcher_sb_open_follower(e ? atoi(e) : 0, 5000);
  }
  return g_sb;
}

int watcher_ue_ul_ship(PHY_VARS_NR_UE *UE, const UE_nr_rxtx_proc_t *proc, nr_phy_data_tx_t *phy_data)
{
  watcher_sb_shm_t *s = sb();
  if (!s)
    return 0;

  watcher_mode_snapshot_t snapshot = {0};
  if (watcher_mode_snapshot(proc->frame_tx,
                            proc->nr_slot_tx,
                            UE->frame_parms.slots_per_frame,
                            &snapshot)
        != 0
      || snapshot.mode != WATCHER_LITE)
    return 0;

  watcher_frame_t fr;
  memset(&fr, 0, sizeof(fr));
  fr.session_id = watcher_sb_session_id(s);
  fr.transition_epoch = snapshot.epoch;
  fr.frame = (uint16_t)proc->frame_tx;
  fr.slot = (uint8_t)proc->nr_slot_tx;

  NR_UE_ULSCH_t *ulsch = &phy_data->ulsch;
  nfapi_nr_ue_pusch_pdu_t *pp = &ulsch->pusch_pdu;
  nfapi_nr_ue_pusch_data_t *pd = &pp->pusch_data;

  if (pd->tb_size == 0 || pp->rnti == 0) { /* publish an idle heartbeat */
    fr.flags = WATCHER_F_NULL;
    watcher_sb_write(&s->ul, &fr);
    return WATCHER_SYNTH_PATH;
  }

  uint8_t hp = pd->harq_process_id;
  NR_UL_UE_HARQ_t *harq = &UE->ul_harq_processes[hp];
  if (!harq->payload_AB) {
    fr.flags = WATCHER_F_NULL;
    watcher_sb_write(&s->ul, &fr);
    return WATCHER_SYNTH_PATH;
  }

  int n = (int)pd->tb_size;
  if (n > WATCHER_MAX_TBS)
    n = WATCHER_MAX_TBS;

  fr.rnti = pp->rnti;
  fr.rnti_type = WATCHER_RNTI_C;
  fr.harq_id = hp;
  fr.mcs = pp->mcs_index;
  fr.ndi = pd->new_data_indicator ? 1 : 0;
  fr.pdu_length = (uint16_t)n;
  memcpy(fr.pdu, harq->payload_AB, n);
  watcher_sb_write(&s->ul, &fr);

  fprintf(stderr, "[WATCHER] UE UL ship %d.%d rnti %x harq %d len %d\n",
          proc->frame_tx, proc->nr_slot_tx, pp->rnti, hp, n);
  return WATCHER_SYNTH_PATH | WATCHER_SYNTH_PAYLOAD;
}

/* ===================== DL control: rebuild DCI from the sideband ===================== */
int watcher_ue_dl_dci(PHY_VARS_NR_UE *UE, const UE_nr_rxtx_proc_t *proc, nr_phy_data_t *phy_data)
{
  watcher_sb_shm_t *s = sb();
  if (!s)
    return 0;

  watcher_dci_frame_t fr;
  if (!watcher_sb_dci_find(&s->dlc, (uint16_t)proc->frame_rx, (uint8_t)proc->nr_slot_rx, &fr))
    return 0; /* gNB shipped no DCI for this slot */
  watcher_mode_snapshot_t snapshot = {0};
  if (watcher_mode_snapshot(proc->frame_rx,
                            proc->nr_slot_rx,
                            UE->frame_parms.slots_per_frame,
                            &snapshot)
        != 0
      || snapshot.mode != WATCHER_LITE || fr.session_id != watcher_sb_session_id(s)
      || fr.transition_epoch != snapshot.epoch)
    return 0;
  if (fr.num_dci == 0)
    return 0;

  nr_downlink_indication_t dl_indication;
  fapi_nr_dci_indication_t dci_ind = {.SFN = proc->frame_rx, .slot = proc->nr_slot_rx};
  dci_ind.number_of_dcis = 0;
  for (int i = 0; i < fr.num_dci && dci_ind.number_of_dcis < 10; i++) {
    watcher_dci_t *d = &fr.dci[i];
    fapi_nr_dci_indication_pdu_t *o = &dci_ind.dci_list[dci_ind.number_of_dcis++];
    memset(o, 0, sizeof(*o));
    o->rnti = d->rnti;
    o->dci_format = d->format;
    o->ss_type = d->ss_type;
    o->coreset_type = d->coreset_type;
    o->n_CCE = d->n_cce;
    o->N_CCE = d->aggregation;
    o->payloadSize = d->payload_bits;
    memcpy(o->payloadBits, d->payload, sizeof(o->payloadBits));
  }

  /* Hand to the MAC exactly like nr_pdcch_dci_indication: reuses the UE's normal
   * nr_ue_process_dci_indication_pdu -> sets phy_data->dlsch[0] / the UL grant. */
  nr_fill_dl_indication(&dl_indication, &dci_ind, NULL, proc, UE, phy_data);
  if (UE->if_inst && UE->if_inst->dl_indication)
    UE->if_inst->dl_indication(&dl_indication);

  fprintf(stderr, "[WATCHER] UE DCI inject %d.%d num %d rnti0 %x fmt0 %d\n",
          proc->frame_rx, proc->nr_slot_rx, dci_ind.number_of_dcis,
          dci_ind.dci_list[0].rnti, dci_ind.dci_list[0].dci_format);
  return 1;
}

/* =========================== DL: synthesize the rx indication =========================== */
int watcher_ue_dl_indications(PHY_VARS_NR_UE *UE, const UE_nr_rxtx_proc_t *proc, nr_phy_data_t *phy_data)
{
  /* Pull the DL MAC PDU the gNB synth shipped for this (frame_rx,slot_rx). On a
   * hit we declare a clean decode (ideal channel); on a miss/NULL we NACK so the
   * scheduler retransmits — same semantics as a failed LDPC decode. */
  watcher_sb_shm_t *s = sb();
  watcher_frame_t fr = {0};
  int found = 0;
  if (s)
    found = watcher_sb_find(&s->dl, (uint16_t)proc->frame_rx, (uint8_t)proc->nr_slot_rx, &fr);
  watcher_mode_snapshot_t snapshot = {0};
  const int snapshot_ok = watcher_mode_snapshot(proc->frame_rx,
                                                proc->nr_slot_rx,
                                                UE->frame_parms.slots_per_frame,
                                                &snapshot)
                          == 0;
  int slot_stale = 0;
  if (found && (!snapshot_ok || snapshot.mode != WATCHER_LITE
                || fr.session_id != watcher_sb_session_id(s)
                || fr.transition_epoch != snapshot.epoch)) {
    slot_stale = 1;
    found = 0;
  }
  int result = WATCHER_SYNTH_PATH | (found ? WATCHER_SYNTH_PEER : 0);

  NR_UE_DLSCH_t *dlsch = &phy_data->dlsch[0];
  if (!dlsch[0].active) /* no PDSCH scheduled this slot (PDCCH/DCI stayed real) */
    return result;

  fapi_nr_dl_config_dlsch_pdu_rel15_t *cfg = &dlsch[0].dlsch_config;
  uint8_t hp = cfg->harq_process_nbr;
  NR_DL_UE_HARQ_t *dl_harq0 = &UE->dl_harq_processes[0][hp];

  if (found && !(fr.flags & WATCHER_F_NULL) && fr.pdu_length > 0 && !(fr.flags & WATCHER_F_CRCFAIL)) {
    int n = fr.pdu_length > WATCHER_MAX_TBS ? WATCHER_MAX_TBS : fr.pdu_length;
    memcpy(dl_harq0->b, fr.pdu, n);
    dl_harq0->decodeResult = true;
    dl_harq0->status = SCH_IDLE; /* decoded OK -> free the process (as nr_dlsch_decoding) */
    result |= WATCHER_SYNTH_PAYLOAD;
  } else {
    /* no PDU, or NTN-aware BLER marked this block as a CRC fail -> NACK; status
     * stays ACTIVE so the scheduler retransmits (as a failed real decode would). */
    dl_harq0->decodeResult = false;
    if (!found || (fr.flags & WATCHER_F_NULL) || fr.pdu_length == 0) {
      if (slot_stale)
        watcher_mode_report_sideband_stale();
      else
        watcher_mode_report_sideband_missing();
    }
  }

  int ind_type = -1;
  switch (dlsch[0].rnti_type) {
    case TYPE_RA_RNTI_: ind_type = FAPI_NR_RX_PDU_TYPE_RAR;   break;
    case TYPE_SI_RNTI_: ind_type = FAPI_NR_RX_PDU_TYPE_SIB;   break;
    case TYPE_C_RNTI_:  ind_type = FAPI_NR_RX_PDU_TYPE_DLSCH; break;
    default:
      LOG_E(PHY, "[WATCHER] unexpected DLSCH rnti_type %d\n", dlsch[0].rnti_type);
      return 0;
  }

  nr_downlink_indication_t dl_indication;
  fapi_nr_rx_indication_t rx_ind = {0};
  nr_fill_dl_indication(&dl_indication, NULL, &rx_ind, proc, UE, NULL);
  nr_fill_rx_indication(&rx_ind, ind_type, UE, &dlsch[0], NULL, 1, proc, NULL, dl_harq0->b);

  if (UE->if_inst && UE->if_inst->dl_indication)
    UE->if_inst->dl_indication(&dl_indication);

  /* CRITICAL: the UE TX thread blocks on this barrier waiting to know whether to
   * send ACK/NACK on PUCCH. The real decode path joins it here; we must too, or
   * processSlotTX deadlocks. Replicates nr_ue_dlsch_procedures:940-944. */
  if ((dlsch[0].rnti_type == TYPE_C_RNTI_ || dlsch[0].rnti_type == TYPE_RA_RNTI_) && cfg->k1_feedback) {
    const int ack_nack_slot_and_frame =
        (proc->nr_slot_rx + cfg->k1_feedback) + proc->frame_rx * UE->frame_parms.slots_per_frame;
    dynamic_barrier_join(&UE->process_slot_tx_barriers[ack_nack_slot_and_frame % NUM_PROCESS_SLOT_TX_BARRIERS]);
  }

  fprintf(stderr, "[WATCHER] UE DL synth %d.%d rnti %x harq %d type %d crc %s len %d\n",
          proc->frame_rx, proc->nr_slot_rx, dlsch[0].rnti, hp, ind_type,
          dl_harq0->decodeResult ? "PASS" : "FAIL", found ? fr.pdu_length : 0);
  return result;
}

int watcher_ue_guard_ok(PHY_VARS_NR_UE *UE)
{
  for (int cw = 0; cw < 2; cw++) {
    for (int pid = 0; pid < NR_MAX_DLSCH_HARQ_PROCESSES; pid++) {
      NR_DL_UE_HARQ_t *harq = &UE->dl_harq_processes[cw][pid];
      if (harq->status == ACTIVE && harq->DLround > 0)
        return 0;
    }
  }
  return 1;
}
