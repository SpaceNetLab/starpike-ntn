/*
 * watcher_synth_gnb.c — gNB PHY-Less synthesizer. See watcher_synth_gnb.h.
 * Mirrors OAI-native nr_fill_indication / the uespec_RX UL_INFO loop only.
 */
#include "watcher_synth_gnb.h"
#include "watcher_sideband.h"
#include "watcher_mode.h"
#include "watcher_ntn.h"
#include "watcher_bler.h"

#include "PHY/defs_gNB.h"
#include "nfapi_nr_interface_scf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- sideband lazy-open (gNB creates the segment) ---- */
static watcher_sb_shm_t *g_sb = NULL;
static int g_sb_tried = 0;

static watcher_sb_shm_t *sb(void)
{
  if (!g_sb && !g_sb_tried) {
    g_sb_tried = 1;
    const char *e = getenv("WATCHER_PAIR_ID");
    g_sb = watcher_sb_open(e ? atoi(e) : 0, /*create=*/1);
  }
  return g_sb;
}

static uint8_t infer_rnti_type(uint16_t rnti)
{
  if (rnti == 0xFFFF)
    return WATCHER_RNTI_SI; /* SI-RNTI */
  /* RA-RNTI is 0x0001..0xFFEF; we cannot perfectly distinguish from C-RNTI here.
   * The UE routes primarily by matching its own RA-/C-RNTI, so this is a hint. */
  return WATCHER_RNTI_C;
}

/* ---- Phase C Option C: per-slot DCI accumulator (filled during the scheduler,
 * flushed to the sideband by watcher_gnb_dl_ship in the same tx_func slot) ---- */
static watcher_dci_frame_t g_dci_accum;
static watcher_mode_snapshot_t g_dci_snapshot;
static int g_dci_capture_enabled;

void watcher_gnb_dci_slot_begin(int frame_tx, int slot_tx, int slots_per_frame)
{
  memset(&g_dci_accum, 0, sizeof(g_dci_accum));
  memset(&g_dci_snapshot, 0, sizeof(g_dci_snapshot));
  g_dci_capture_enabled = watcher_mode_snapshot(frame_tx,
                                                slot_tx,
                                                slots_per_frame,
                                                &g_dci_snapshot)
                            == 0
                          && g_dci_snapshot.mode == WATCHER_LITE;
}

void watcher_gnb_capture_dci(int rnti, int format, int ss_type, int coreset_type,
                             int n_cce, int aggr, int payload_bits, const unsigned char *payload)
{
  if (!g_dci_capture_enabled)
    return;
  if (g_dci_accum.num_dci >= WATCHER_MAX_DCI)
    return;
  watcher_dci_t *d = &g_dci_accum.dci[g_dci_accum.num_dci++];
  d->rnti = (uint16_t)rnti;
  /* Map the gNB's nr_dci_format_t to the UE's nfapi_nr_dci_formats_e (a size
   * class): the UE recovers DL vs UL from the format-flag bit in the payload.
   *   NR_DL_DCI_FORMAT_1_0(0)/NR_UL_DCI_FORMAT_0_0(6) -> FORMAT_0_0_AND_1_0(0)
   *   NR_DL_DCI_FORMAT_1_1(1)/NR_UL_DCI_FORMAT_0_1(7) -> FORMAT_0_1_AND_1_1(1)
   * Without this, the UL grant (gNB format 7) is out of the UE enum -> dropped. */
  d->format = (format == 1 /*DL_1_1*/ || format == 7 /*UL_0_1*/) ? 1 : 0;
  d->ss_type = (uint8_t)ss_type;
  d->coreset_type = (uint8_t)coreset_type;
  d->n_cce = (uint8_t)n_cce;
  d->aggregation = (uint8_t)aggr;
  d->payload_bits = (uint8_t)payload_bits;
  int nb = (payload_bits + 7) / 8;
  if (nb > WATCHER_DCI_PAYLOAD)
    nb = WATCHER_DCI_PAYLOAD;
  memset(d->payload, 0, WATCHER_DCI_PAYLOAD);
  if (payload && nb > 0)
    memcpy(d->payload, payload, nb);
}

/* =========================== UL: synthesize NR_UL_IND_t =========================== */
int watcher_gnb_ul_indications(struct PHY_VARS_gNB_s *gNBv, int frame_rx, int slot_rx, NR_UL_IND_t *UL_INFO)
{
  PHY_VARS_gNB *gNB = (PHY_VARS_gNB *)gNBv;
  watcher_sb_shm_t *s = sb();
  watcher_mode_snapshot_t snapshot = {0};
  const int snapshot_ok = watcher_mode_snapshot(frame_rx,
                                                slot_rx,
                                                gNB->frame_parms.slots_per_frame,
                                                &snapshot)
                          == 0;
  watcher_frame_t slot_frame = {0};
  int slot_found = s != NULL
                   && watcher_sb_find(&s->ul, (uint16_t)frame_rx, (uint8_t)slot_rx, &slot_frame);
  int slot_stale = 0;
  if (slot_found && (!snapshot_ok || snapshot.mode != WATCHER_LITE
                     || slot_frame.session_id != watcher_sb_session_id(s)
                     || slot_frame.transition_epoch != snapshot.epoch)) {
    slot_stale = 1;
    slot_found = 0;
  }
  int result = WATCHER_SYNTH_PATH | (slot_found ? WATCHER_SYNTH_PEER : 0);
  /* per-PDU scratch so pdu->pdu stays valid until NR_UL_indication consumes it */
  static uint8_t pdubuf[MAX_UL_PDUS_PER_SLOT][WATCHER_MAX_TBS];

  /* ---- PUCCH -> UCI (HARQ-ACK / SR), mirror phy_procedures_nr_gNB.c:1024-1061 ---- */
  for (int i = 0; i < gNB->max_nb_pucch; i++) {
    NR_gNB_PUCCH_t *pucch = &gNB->pucch[i];
    if (!(pucch && pucch->active && pucch->frame == frame_rx && pucch->slot == slot_rx))
      continue;
    nfapi_nr_pucch_pdu_t *pp = &pucch->pucch_pdu;

    UL_INFO->uci_ind.uci_list = UL_INFO->uci_pdu_list;
    UL_INFO->uci_ind.sfn = frame_rx;
    UL_INFO->uci_ind.slot = slot_rx;
    nfapi_nr_uci_t *uci = &UL_INFO->uci_ind.uci_list[UL_INFO->uci_ind.num_ucis];
    uci->pdu_type = NFAPI_NR_UCI_FORMAT_0_1_PDU_TYPE;
    uci->pdu_size = sizeof(nfapi_nr_uci_pucch_pdu_format_0_1_t);
    nfapi_nr_uci_pucch_pdu_format_0_1_t *u = &uci->pucch_pdu_format_0_1;
    memset(u, 0, sizeof(*u));
    u->handle = 0;
    u->rnti = pp->rnti;
    u->pucch_format = 0;
    u->ul_cqi = 255; /* >=148 so MAC accepts SR; high quality */
    u->timing_advance = 31;
    u->rssi = 0;
    u->pduBitmap = 0;
    if (pp->sr_flag) {
      /* bit0 = SR present. In LITE the gNB never sees the UE's real PUCCH SR, so
       * reporting "no SR pending" starves the UL: the UE can never get the first
       * grant to send its BSR, so steady-state user-plane (e.g. ping/iperf) stalls
       * right after a REAL->LITE switch. Report SR POSITIVE on every SR occasion so
       * the scheduler grants UL; the UE then ships its real BSR over the sideband
       * and the scheduler follows the actual buffer (idle -> tiny padding grants). */
      u->pduBitmap |= 0x1;
      u->sr.sr_indication = 1;
      u->sr.sr_confidence_level = 0;
    }
    if (pp->bit_len_harq > 0) { /* bit1 = HARQ present; ideal channel -> ACK */
      u->pduBitmap |= 0x2;
      int nh = pp->bit_len_harq > 2 ? 2 : pp->bit_len_harq;
      u->harq.num_harq = nh;
      u->harq.harq_confidence_level = 0;
      for (int b = 0; b < nh; b++)
        u->harq.harq_list[b].harq_value = 0; /* 0 = ACK/pass */
    }
    UL_INFO->uci_ind.num_ucis += 1;
    pucch->active = false;
    fprintf(stderr, "[WATCHER] gNB UCI synth %d.%d rnti %x harqbits %d sr %d\n",
            frame_rx, slot_rx, pp->rnti, pp->bit_len_harq, pp->sr_flag);
  }

  /* ---- crc/rx indication headers ---- */
  UL_INFO->crc_ind.sfn = frame_rx;
  UL_INFO->crc_ind.slot = slot_rx;
  UL_INFO->crc_ind.crc_list = UL_INFO->crc_pdu_list;
  UL_INFO->rx_ind.sfn = frame_rx;
  UL_INFO->rx_ind.slot = slot_rx;
  UL_INFO->rx_ind.pdu_list = UL_INFO->rx_pdu_list;

  /* ---- PUSCH -> CRC + RX_data, mirror nr_fill_indication ---- */
  for (int id = 0; id < gNB->max_nb_pusch; id++) {
    NR_gNB_ULSCH_t *ulsch = &gNB->ulsch[id];
    if (!(ulsch->active && ulsch->frame == frame_rx && ulsch->slot == slot_rx && !ulsch->handled))
      continue;
    NR_UL_gNB_HARQ_t *harq = ulsch->harq_process;
    nfapi_nr_pusch_pdu_t *pp = &harq->ulsch_pdu;

    int ci = UL_INFO->crc_ind.number_crcs;
    nfapi_nr_crc_t *crc = &UL_INFO->crc_ind.crc_list[UL_INFO->crc_ind.number_crcs++];
    nfapi_nr_rx_data_pdu_t *pdu = &UL_INFO->rx_ind.pdu_list[UL_INFO->rx_ind.number_of_pdus++];

    watcher_frame_t fr = slot_frame;
    int found = slot_found;
    int crc_flag = (found && !(fr.flags & WATCHER_F_NULL) && fr.pdu_length > 0) ? 0 : 1;
    if (crc_flag && (!found || (fr.flags & WATCHER_F_NULL) || fr.pdu_length == 0)) {
      if (slot_stale)
        watcher_mode_report_sideband_stale();
      else
        watcher_mode_report_sideband_missing();
    }

    /* NTN-aware BLER: a delivered UL block can still "error" per the geometry
     * SNR -> the gNB reports CRC FAIL, MAC NACKs, the UE retransmits. */
    if (crc_flag == 0) {
      double snr_db = 0.0;
      if (watcher_ntn_current(NULL, NULL, NULL, &snr_db) && watcher_bler_crc_fail(snr_db, pp->mcs_index)) {
        crc_flag = 1;
        fprintf(stderr, "[WATCHER] BLER UL fail %d.%d rnti %x snr %.1f mcs %d\n",
                frame_rx, slot_rx, pp->rnti, snr_db, pp->mcs_index);
      }
    }

    crc->handle = pp->handle;
    crc->rnti = pp->rnti;
    crc->harq_id = ulsch->harq_pid;
    crc->tb_crc_status = crc_flag;
    crc->num_cb = pp->pusch_data.num_cb;
    crc->ul_cqi = 255;
    crc->timing_advance = 31; /* nominal; UE autonomous-TA tracks NTN delay */
    crc->rssi = 0;

    pdu->handle = pp->handle;
    pdu->rnti = pp->rnti;
    pdu->harq_id = ulsch->harq_pid;
    pdu->ul_cqi = 255;
    pdu->timing_advance = 31;
    pdu->rssi = 0;
    if (crc_flag) {
      pdu->pdu_length = 0;
      pdu->pdu = NULL;
    } else {
      int n = fr.pdu_length > WATCHER_MAX_TBS ? WATCHER_MAX_TBS : fr.pdu_length;
      if (ci < MAX_UL_PDUS_PER_SLOT) {
        memcpy(pdubuf[ci], fr.pdu, n);
        pdu->pdu = pdubuf[ci];
      } else {
        pdu->pdu = harq->b; /* fallback */
      }
      pdu->pdu_length = n;
    }
    ulsch->handled = 1;
    fprintf(stderr, "[WATCHER] gNB UL synth %d.%d rnti %x harq %d crc %s len %d\n",
            frame_rx, slot_rx, pp->rnti, ulsch->harq_pid, crc_flag ? "FAIL" : "PASS", pdu->pdu_length);
    if (!crc_flag)
      result |= WATCHER_SYNTH_PAYLOAD;
  }
  return result;
}

/* =========================== DL: ship scheduled MAC PDUs =========================== */
int watcher_gnb_dl_ship(struct PHY_VARS_gNB_s *gNBv, NR_Sched_Rsp_t *sched, int frame_tx, int slot_tx)
{
  PHY_VARS_gNB *gNB = (PHY_VARS_gNB *)gNBv;
  watcher_sb_shm_t *s = sb();
  if (!s)
    return 0;
  watcher_mode_snapshot_t snapshot = {0};
  if (watcher_mode_snapshot(frame_tx,
                            slot_tx,
                            gNB->frame_parms.slots_per_frame,
                            &snapshot)
        != 0
      || snapshot.mode != WATCHER_LITE)
    return 0;
  const uint64_t session = watcher_sb_session_id(s);
  nfapi_nr_dl_tti_request_t *dl = &sched->DL_req;
  nfapi_nr_tx_data_request_t *tx = &sched->TX_req;
  int shipped = 0;

  for (int i = 0; i < dl->dl_tti_request_body.nPDUs; i++) {
    nfapi_nr_dl_tti_request_pdu_t *p = &dl->dl_tti_request_body.dl_tti_pdu_list[i];
    if (p->PDUType != NFAPI_NR_DL_TTI_PDSCH_PDU_TYPE)
      continue;
    nfapi_nr_dl_tti_pdsch_pdu_rel15_t *r15 = &p->pdsch_pdu.pdsch_pdu_rel15;
    int idx = r15->pduIndex;
    if (idx < 0 || idx >= tx->Number_of_PDUs)
      continue;

    uint8_t *bytes = (uint8_t *)tx->pdu_list[idx].TLVs[0].value.direct;
    int len = (int)tx->pdu_list[idx].PDU_length;
    if (len > WATCHER_MAX_TBS)
      len = WATCHER_MAX_TBS;

    watcher_frame_t fr;
    memset(&fr, 0, sizeof(fr));
    fr.session_id = session;
    fr.transition_epoch = snapshot.epoch;
    fr.frame = (uint16_t)frame_tx;
    fr.slot = (uint8_t)slot_tx;
    fr.rnti = r15->rnti;
    fr.rnti_type = infer_rnti_type(r15->rnti);
    fr.mcs = (uint8_t)r15->mcsIndex[0];
    fr.pdu_length = (uint16_t)len;
    if (len > 0)
      memcpy(fr.pdu, bytes, len);
    /* NTN-aware BLER: mark this DL block as errored per the geometry SNR; the UE
     * reads the flag and NACKs -> HARQ retransmits (no real decoding done). */
    double snr_db = 0.0;
    if (watcher_ntn_current(NULL, NULL, NULL, &snr_db) && watcher_bler_crc_fail(snr_db, r15->mcsIndex[0])) {
      fr.flags |= WATCHER_F_CRCFAIL;
      fprintf(stderr, "[WATCHER] BLER DL fail %d.%d rnti %x snr %.1f mcs %d\n",
              frame_tx, slot_tx, r15->rnti, snr_db, r15->mcsIndex[0]);
    }
    watcher_sb_write(&s->dl, &fr);
    shipped++;
    fprintf(stderr, "[WATCHER] gNB DL ship %d.%d rnti %x len %d\n", frame_tx, slot_tx, r15->rnti, len);
  }

  if (!shipped) { /* keep-alive heartbeat so the UE can tell "slot happened, idle" */
    watcher_frame_t fr;
    memset(&fr, 0, sizeof(fr));
    fr.session_id = session;
    fr.transition_epoch = snapshot.epoch;
    fr.frame = (uint16_t)frame_tx;
    fr.slot = (uint8_t)slot_tx;
    fr.flags = WATCHER_F_NULL;
    watcher_sb_write(&s->dl, &fr);
  }

  /* Flush the DCIs the scheduler captured for this slot (Option C control plane).
   * The accumulator was filled during NR_slot_indication earlier in this tx_func. */
  g_dci_accum.session_id = session;
  g_dci_accum.transition_epoch = snapshot.epoch;
  g_dci_accum.frame = (uint16_t)frame_tx;
  g_dci_accum.slot = (uint8_t)slot_tx;
  watcher_sb_dci_write(&s->dlc, &g_dci_accum);
  if (g_dci_accum.num_dci > 0) {
    fprintf(stderr, "[WATCHER] gNB DCI ship %d.%d num %d (rnti %x fmt %d ss %d)\n",
            frame_tx, slot_tx, g_dci_accum.num_dci, g_dci_accum.dci[0].rnti,
            g_dci_accum.dci[0].format, g_dci_accum.dci[0].ss_type);
  }
  g_dci_accum.num_dci = 0;
  g_dci_capture_enabled = 0;
  return WATCHER_SYNTH_PATH | (shipped ? WATCHER_SYNTH_PAYLOAD : 0);
}

/* =========================== Phase B switch guard =========================== */
int watcher_gnb_guard_ok(struct PHY_VARS_gNB_s *gNBv)
{
  PHY_VARS_gNB *gNB = (PHY_VARS_gNB *)gNBv;
  for (int i = 0; i < gNB->max_nb_pusch; i++) {
    NR_gNB_ULSCH_t *ulsch = &gNB->ulsch[i];
    if (ulsch->active && ulsch->harq_process && ulsch->harq_process->round > 0)
      return 0; /* UL HARQ retransmission in flight -> not safe to switch */
  }
  return 1;
}
