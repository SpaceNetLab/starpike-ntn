/*
 * watcher_sideband.h — fresh POSIX-SHM MAC-PDU sideband for the Watcher LITE path.
 *
 * In LITE mode there is no I/Q: the gNB and UE exchange MAC PDUs (+ the FAPI
 * metadata the synth needs) over directional MPSC rings in one SHM segment:
 *   ul : UE  -> gNB   (PUSCH/PRACH MAC PDU + RACH event)
 *   dl : gNB -> UE    (PDSCH/RAR/SIB MAC PDU + HARQ/k1 meta)
 *
 * OAI can run adjacent UE UL slots on multiple actor threads, so producers
 * reserve monotonic tickets atomically. Consumers remain lock-free. A
 * per-entry seqlock protects publication and bounded-ring wrap.
 *
 * Connectionless by design: a REAL<->LITE hot-switch never tears this down
 * (the "hot connection"). A per-slot null entry (flags bit0) is a liveness
 * heartbeat. The sideband has a Watcher-owned /dev/shm name and layout.
 *
 * Single host, gNB and UE are separate processes (the REGEN testbed). One pair
 * per SHM segment, selected by pair_id (Phase A: pair 0).
 */
#ifndef WATCHER_SIDEBAND_H
#define WATCHER_SIDEBAND_H

#include <stdint.h>

#include "watcher_transition.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WATCHER_SB_MAGIC      0x57544348u /* 'WTCH' */
#define WATCHER_RING_SLOTS    512         /* power of 2; covers OAI's 483-slot NTN TX window */
#define WATCHER_RING_MASK     (WATCHER_RING_SLOTS - 1)
#define WATCHER_MAX_TBS       8192        /* max MAC PDU bytes per entry */

/* flags */
#define WATCHER_F_NULL        0x01u       /* slot happened, no PDU (keep-alive) */
#define WATCHER_F_RACH        0x02u       /* RACH (Msg1) event in this entry     */
#define WATCHER_F_CRCFAIL     0x04u       /* NTN-aware BLER: this DL block errored */

/* Synth helper result bits.  PATH means the selected implementation ran,
 * PAYLOAD means a real MAC PDU was transferred, and PEER means a current
 * session/epoch heartbeat from the other process was observed. */
enum {
  WATCHER_SYNTH_PATH = 1u << 0,
  WATCHER_SYNTH_PAYLOAD = 1u << 1,
  WATCHER_SYNTH_PEER = 1u << 2,
};

/* rnti_type */
enum { WATCHER_RNTI_C = 0, WATCHER_RNTI_RA = 1, WATCHER_RNTI_SI = 2, WATCHER_RNTI_TC = 3 };

/* One per-slot frame. `seq` is a per-entry seqlock: odd = being written. */
typedef struct {
  volatile uint32_t seq;
  uint32_t reserved;
  uint64_t session_id;
  uint64_t transition_epoch;
  uint64_t write_ticket;
  uint16_t frame;
  uint8_t  slot;
  uint8_t  rnti_type;
  uint16_t rnti;
  uint8_t  harq_id;
  uint8_t  mcs;
  uint8_t  ndi;
  uint8_t  k1;             /* DL->UL HARQ-ACK timing carried from the scheduler */
  uint8_t  flags;
  uint8_t  preamble_index; /* valid if WATCHER_F_RACH */
  uint16_t ta_raw;         /* NTN TA hint (samples or quantized) */
  uint16_t pdu_length;
  uint8_t  pdu[WATCHER_MAX_TBS];
} watcher_frame_t;

typedef struct {
  uint64_t        write_ticket;         /* atomic monotonic ticket allocator */
  watcher_frame_t entries[WATCHER_RING_SLOTS];
} watcher_ring_t;

/* ---- Phase C UE-side Option C: PHY-less control plane (DCI over sideband) ---- */
#define WATCHER_MAX_DCI       4          /* DCIs carried per slot */
#define WATCHER_DCI_PAYLOAD   16         /* bytes; matches fapi_nr_dci_indication_pdu_t.payloadBits */

/* One scheduled DCI, mirroring fapi_nr_dci_indication_pdu_t so the UE can rebuild
 * it verbatim and reuse nr_ue_process_dci_indication_pdu (no PDCCH decode). */
typedef struct {
  uint16_t rnti;
  uint8_t  format;        /* nr_dci_format_t                 */
  uint8_t  ss_type;       /* search-space type               */
  uint8_t  coreset_type;  /* CoreSetType                     */
  uint8_t  n_cce;         /* first CCE index                 */
  uint8_t  aggregation;   /* L = N_CCE                       */
  uint8_t  payload_bits;  /* DCI payload size in bits        */
  uint8_t  payload[WATCHER_DCI_PAYLOAD];
} watcher_dci_t;

/* One per-slot DCI bundle (gNB producer -> UE consumer). Own seqlock. */
typedef struct {
  volatile uint32_t seq;
  uint32_t reserved;
  uint64_t session_id;
  uint64_t transition_epoch;
  uint64_t write_ticket;
  uint16_t frame;
  uint8_t  slot;
  uint8_t  num_dci;
  watcher_dci_t dci[WATCHER_MAX_DCI];
} watcher_dci_frame_t;

typedef struct {
  uint64_t            write_ticket; /* atomic monotonic ticket allocator */
  watcher_dci_frame_t entries[WATCHER_RING_SLOTS];
} watcher_dci_ring_t;

typedef struct {
  watcher_shared_header_t header;
  watcher_transition_ctrl_t transition;

  watcher_ring_t ul;   /* UE producer, gNB consumer */
  watcher_ring_t dl;   /* gNB producer, UE consumer */
  watcher_dci_ring_t dlc; /* gNB producer, UE consumer: per-slot DCI bundles */
} watcher_sb_shm_t;

/* The gNB is the sole creator.  A follower waits up to wait_ms for a READY ABI.
 * Every call in one process reuses the same validated mapping. */
watcher_sb_shm_t *watcher_sb_open_master(int pair_id, uint32_t initial_mode);
watcher_sb_shm_t *watcher_sb_open_follower(int pair_id, unsigned wait_ms);

/* Compatibility wrapper for existing synth call sites.  New code should use
 * the role-specific APIs above; create!=0 maps to the master API. */
watcher_sb_shm_t *watcher_sb_open(int pair_id, int create);

uint64_t watcher_sb_session_id(const watcher_sb_shm_t *sb);

/* Publish one entry into `ring` (copies only `f->pdu_length` payload bytes).
 * Safe for concurrent producer actor threads in the owning endpoint process. */
void watcher_sb_write(watcher_ring_t *ring, const watcher_frame_t *f);

/* Find the newest entry matching (frame,slot), selected by monotonic write
 * ticket; copy into `out`. Safe against a concurrent writer (seqlock). */
int watcher_sb_find(watcher_ring_t *ring, uint16_t frame, uint8_t slot, watcher_frame_t *out);

/* DCI ring (Phase C Option C). Same seqlock discipline. */
void watcher_sb_dci_write(watcher_dci_ring_t *ring, const watcher_dci_frame_t *f);
int watcher_sb_dci_find(watcher_dci_ring_t *ring, uint16_t frame, uint8_t slot, watcher_dci_frame_t *out);

/* Signed slot-distance over the NR 1024-frame wrap (frames*20 + slot units for
 * mu=1; here we use frame*100+slot at mu0/REGEN — only sign/recency matters).
 * Returns a - b folded into [-N/2, N/2). */
int watcher_slot_cmp(uint16_t fa, uint8_t sa, uint16_t fb, uint8_t sb);

#ifdef __cplusplus
}
#endif

#endif /* WATCHER_SIDEBAND_H */
