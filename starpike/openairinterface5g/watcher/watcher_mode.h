/*
 * watcher_mode.h — Watcher REAL/LITE runtime mode (fresh, v2.4.0-native).
 *
 * The Watcher hot-switches an OAI node at slot boundaries between:
 *   REAL : the real L1/PHY over rfsimulator (encode/decode, I/Q).
 *   LITE : a from-scratch PHY-Less synthesizer (no LDPC/FFT/I-Q); MAC PDUs
 *          move over a POSIX-SHM sideband, FAPI indications are fabricated
 *          NTN-aware.
 *
 * This module uses OAI-native code paths and the Watcher-owned sideband.
 *
 * Phase A: static mode chosen once at startup from env WATCHER_MODE (0/1).
 * Phase B: runtime REAL<->LITE hot-switch, committed at a slot boundary that is
 *   agreed across the gNB+UE processes via the sideband SHM control plane, gated
 *   by a transient-state guard (no in-flight HARQ retransmission). The switch is
 *   requested by writing 0/1 into the control file (env WATCHER_CTRL, default
 *   /tmp/watcher_ctrl_<pair>); the gNB is the master that arms the commit slot.
 */
#ifndef WATCHER_MODE_H
#define WATCHER_MODE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { WATCHER_REAL = 0, WATCHER_LITE = 1 } watcher_mode_e;

/* Read WATCHER_MODE env once and log. `role` is "gNB" or "UE" (for logs). */
void watcher_mode_init(const char *role);

/* Current LIVE mode (what the per-slot seam branches test). Lock-free read. */
int watcher_mode_get(void);

typedef struct {
  int mode;
  uint64_t epoch;
  uint64_t abs_slot;
  uint64_t commit_abs_slot;
  uint32_t phase;
} watcher_mode_snapshot_t;

/* Numerology-aware tick and deterministic per-slot routing.  The legacy tick
 * remains as a mu=0 wrapper until every OAI call site is migrated. */
void watcher_mode_tick_spf(int is_master,
                           int cur_frame,
                           int cur_slot,
                           int slots_per_frame,
                           int guard_ok);
int watcher_mode_snapshot(int frame,
                          int slot,
                          int slots_per_frame,
                          watcher_mode_snapshot_t *snapshot);

enum {
  WATCHER_BACKEND_TX = 1u << 0,
  WATCHER_BACKEND_RX = 1u << 1,
  WATCHER_BACKEND_CONTROL = 1u << 2,
  WATCHER_BACKEND_TRANSPORT = 1u << 3,
  WATCHER_BACKEND_PEER = 1u << 4,
};

/* Report that an actually selected backend path made progress for this slot.
 * The transition cannot become ACTIVE until the role-specific required bits
 * have been observed after the commit boundary. */
void watcher_mode_report_backend(int mode,
                                 uint32_t progress_bits,
                                 int frame,
                                 int slot,
                                 int slots_per_frame);

/* Sideband consumers report an expected-slot miss separately from a stale
 * session/epoch hit.  These are cumulative validation counters, not FSM input. */
void watcher_mode_report_sideband_missing(void);
void watcher_mode_report_sideband_stale(void);

uint64_t watcher_mode_session_id(void);
uint64_t watcher_mode_epoch(void);

/* Option C WIP: 1 iff env WATCHER_DCI_SIDEBAND=1 — enables the (still-debugging)
 * UE PHY-less-control path (DCI from sideband, skip PDCCH). Default 0 -> LITE
 * uses the real PDCCH (working). Cached. */
int watcher_dci_sideband_enabled(void);

/* Option-C transport-on native return prewarm.  While this is true the UE is
 * still LITE-routed and must continue delivering DCI/data from the sideband,
 * but may run native PBCH in shadow to refill the delayed rfsim channel and
 * prove that serving-cell I/Q is usable before the route commit. */
int watcher_mode_native_prewarm(void);

/* Sparse Option-C sync maintenance while the transition phase is ACTIVE Lite.
 * The rfsim channel and indication-free PBCH probe run only on the configured
 * serving-SSB cadence; zero cadence disables this backward-compatibly. */
int watcher_mode_native_maintenance(void);
void watcher_mode_report_native_maintenance(int frame, int slot, int slots_per_frame);

/* Report one successful native PBCH/timing observation during the prewarm
 * above.  The UE's PREPARING acknowledgement is withheld until the configured
 * number of distinct observations has been reported for the current epoch. */
void watcher_mode_report_native_ready(int frame, int slot, int slots_per_frame);

/* C3 PHY-idle: 1 iff this is the gNB AND live mode is LITE — the rfsim device
 * (radio/rfsimulator) calls this (as a weak symbol) to skip the channel model
 * on the gNB's unused UL RX. Returns 0 on the UE / in REAL. */
int watcher_skip_rx_channel(void);

/* No-radio LITE (rfsim transport floor): 1 iff live mode is LITE AND full
 * Option C is on (WATCHER_DCI_SIDEBAND) — then BOTH gNB and UE carry DCI+SSB+
 * PDSCH+PUSCH over the SHM sideband and NEITHER needs the rfsim I/Q at all. The
 * rfsim device calls this (weak symbol) to drop the socket WRITE and the read
 * combine entirely; the wall-clock pacer keeps the slot clock. True on both
 * sides simultaneously (same env + lockstep mode), so the link stays symmetric.
 * Returns 0 in REAL or in default (gNB-only PHY-idle) LITE, where the I/Q is
 * still consumed by the peer. */
int watcher_skip_iq_transport(void);

/* Phase B per-slot tick, called once per slot at the slot boundary by BOTH
 * roles with the over-the-air SFN (cur_frame.cur_slot).
 *   is_master != 0 (gNB): polls the control file and, when guard_ok, arms a
 *     switch by publishing the commit SFN + target mode into the SHM.
 *   both roles: commit live<-pending exactly once when their SFN reaches the
 *     broadcast commit slot. `guard_ok` is only consulted by the master. */
void watcher_mode_tick(int is_master, int cur_frame, int cur_slot, int guard_ok);

#ifdef __cplusplus
}
#endif

#endif /* WATCHER_MODE_H */
