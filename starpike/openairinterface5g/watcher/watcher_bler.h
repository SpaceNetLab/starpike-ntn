/*
 * watcher_bler.h — NTN-aware SNR->BLER for the Watcher LITE path.
 *
 * In LITE the data plane is bypassed and CRC is declared PASS unconditionally —
 * i.e. an IDEAL channel. That is fast but unrealistic for NTN, where the link
 * quality (SNR) swings with the satellite pass geometry (elevation/range), so a
 * real link sees errors -> HARQ retransmissions -> throughput drop at the cell
 * edge / low elevation.
 *
 * watcher_bler restores that NTN behaviour WITHOUT doing any real signal
 * processing: from the schedule's per-slot SNR (leo-sim, via watcher_ntn) and
 * the scheduled MCS it computes a BLER and rolls a coin to decide CRC pass/fail.
 * The result: a LITE link whose errors/retx/throughput track the orbit — at
 * (still) near-zero CPU. Gated by env WATCHER_BLER=1 (default off = ideal).
 *
 * Used by the Watcher synthetic PHY path.
 */
#ifndef WATCHER_BLER_H
#define WATCHER_BLER_H

#ifdef __cplusplus
extern "C" {
#endif

/* 1 iff env WATCHER_BLER=1 (cached). Default 0 -> ideal channel (always PASS). */
int watcher_bler_enabled(void);

/* Returns 1 if this transport block should be a block error (CRC FAIL) given the
 * link SNR (dB) and the scheduled MCS, 0 if it passes. Probabilistic (rolls a
 * uniform against a BLER waterfall). Returns 0 when disabled. */
int watcher_bler_crc_fail(double snr_db, int mcs);

#ifdef __cplusplus
}
#endif

#endif /* WATCHER_BLER_H */
