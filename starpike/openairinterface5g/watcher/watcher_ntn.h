/*
 * watcher_ntn.h — leo-sim schedule consumer for the Watcher (Phase C).
 *
 * All LEO orbital math lives in leo-sim (Python); this module is a thin reader.
 * leo-sim/generate_schedule.py precomputes, from the orbital trace + UE ground
 * position, a per-time REAL/LITE schedule (elevation/delay threshold) plus the
 * NTN channel columns (delay/doppler/snr). watcher_ntn loads that CSV (env
 * WATCHER_SCHED) and, on the gNB master, returns the scheduled mode for the
 * current elapsed time so watcher_mode_tick can drive the switch automatically.
 *
 * The schedule's snr/delay/doppler are also exposed for watcher_bler (the later
 * NTN-aware SNR->BLER step) to reuse without re-reading the trace.
 *
 * Shared by the Watcher synthetic PHY path.
 */
#ifndef WATCHER_NTN_H
#define WATCHER_NTN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Load the schedule from env WATCHER_SCHED if set (else stays disabled). `role`
 * is "gNB"/"UE" for logs. Idempotent. */
void watcher_ntn_init(const char *role);

/* 1 if a schedule was loaded, 0 otherwise. */
int watcher_ntn_enabled(void);

/* Advance the internal per-slot clock by one slot (call once per slot tick on
 * the master). No-op if disabled. At mu0 one slot = 1 ms. */
void watcher_ntn_tick(void);

/* Scheduled mode (WATCHER_REAL=0 / WATCHER_LITE=1) for the current elapsed
 * time, or -1 if no schedule is loaded. */
int watcher_ntn_desired_mode(void);

/* NTN channel params from the schedule row at the current elapsed time (for
 * watcher_bler reuse). Returns 1 on success (values filled), 0 if disabled.
 * Any out pointer may be NULL. */
int watcher_ntn_current(double *elevation_deg, double *delay_ms,
                        double *doppler_hz, double *snr_db);

#ifdef __cplusplus
}
#endif

#endif /* WATCHER_NTN_H */
