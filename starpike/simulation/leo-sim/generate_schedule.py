#!/usr/bin/env python3
"""Generate the Watcher REAL/LITE schedule from a leo-sim orbital trace.

The Watcher (in the OAI emulation) hot-switches a node between the real PHY
(REAL) and the PHY-Less LITE path. This script is the SINGLE source of LEO
truth for that decision: from the orbital trace (ECEF position/velocity) and a
ground UE position it derives, per trace timestep, the satellite elevation +
range + Doppler, and emits a schedule CSV the C-side ``watcher_ntn`` just reads.

Policy: REAL while the satellite is high (elevation >= threshold = healthy,
low-delay link the real PHY handles well), LITE once it drops below (delay
grows, real PHY degrades / rfsim RACH limit -> cheap sim suffices). A warmup
window forces REAL at the start so RACH/attach always completes on the real PHY.

The same file also carries delay_ms / doppler_hz / snr_db so watcher_bler (the
NTN-aware SNR->BLER step) can reuse it without recomputation.

Columns: time_s, sfn, elevation_deg, delay_ms, doppler_hz, snr_db, mode
"""

from __future__ import annotations

import argparse
import csv
import math
import os

from trace_utils import (
    SPEED_OF_LIGHT_MPS,
    doppler_hz,
    look_angles,
    parse_position_triplet,
)

# REGEN sub-point UE used by the baseline conf (ue-ntn-regen.conf position0).
DEFAULT_UE = "-3943409.9,-4831432.7,1336939.7"
# Carrier from absoluteFrequencySSB=497770 (NR-ARFCN, FR1) -> 497770 * 5 kHz.
DEFAULT_CARRIER_HZ = 497770 * 5_000.0  # 2.48885 GHz


def load_trace(path: str) -> list[dict]:
    with open(path, newline="") as f:
        return list(csv.DictReader(f))


def build_schedule(rows, ue, elev_threshold, warmup_real_s, carrier_hz,
                   snr_ref_db, slots_per_frame):
    # time key: s_300 has time_s, ms traces have time_ms.
    def t_of(r):
        if "time_s" in r:
            return float(r["time_s"])
        return float(r["time_ms"]) / 1000.0

    sats = []
    for r in rows:
        t = t_of(r)
        sat = (float(r["pos_x"]), float(r["pos_y"]), float(r["pos_z"]))
        vel = (float(r["vel_x"]), float(r["vel_y"]), float(r["vel_z"]))
        elev, rng, rate = look_angles(sat, ue, vel)
        sats.append((t, elev, rng, rate))

    min_range = min(s[2] for s in sats)
    frames_per_s = 1000.0 / (10.0)  # mu0: 10 ms/frame -> 100 frames/s
    out = []
    for (t, elev, rng, rate) in sats:
        delay_ms = rng / SPEED_OF_LIGHT_MPS * 1000.0
        dopp = doppler_hz(rate, carrier_hz)
        # Placeholder range->SNR proxy (free-space spreading vs the closest
        # approach); refined later in watcher_bler.
        snr_db = snr_ref_db - 20.0 * math.log10(rng / min_range)
        if t < warmup_real_s or elev >= elev_threshold:
            mode = "REAL"
        else:
            mode = "LITE"
        sfn = int(math.floor(t * frames_per_s)) % 1024
        out.append({
            "time_s": f"{t:.3f}",
            "sfn": sfn,
            "elevation_deg": f"{elev:.3f}",
            "delay_ms": f"{delay_ms:.4f}",
            "doppler_hz": f"{dopp:.1f}",
            "snr_db": f"{snr_db:.2f}",
            "mode": mode,
        })
    return out


def summarize(sched):
    print(f"rows={len(sched)}  span={sched[0]['time_s']}..{sched[-1]['time_s']} s")
    last = None
    transitions = []
    for row in sched:
        if row["mode"] != last:
            transitions.append((row["time_s"], row["sfn"], row["mode"]))
            last = row["mode"]
    print("mode windows (start_t, sfn, mode):")
    for (t, sfn, m) in transitions:
        print(f"  t={t:>8} s  sfn={sfn:<4}  -> {m}")
    n_real = sum(1 for r in sched if r["mode"] == "REAL")
    print(f"REAL rows={n_real}  LITE rows={len(sched)-n_real}  transitions={len(transitions)-1}")


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--trace", default=os.path.join(here, "data/orbital_trace_s_300.csv"))
    ap.add_argument("--ue", default=DEFAULT_UE,
                    help="ground UE ECEF (x,y,z metres or JSON)")
    ap.add_argument("--elev-threshold", type=float, default=50.0,
                    help="REAL when elevation >= this (deg), else LITE")
    ap.add_argument("--warmup-real-s", type=float, default=25.0,
                    help="force REAL for the first N seconds (attach window)")
    ap.add_argument("--carrier-hz", type=float, default=DEFAULT_CARRIER_HZ)
    ap.add_argument("--snr-ref-db", type=float, default=20.0,
                    help="SNR (dB) at the trace's closest approach")
    ap.add_argument("--slots-per-frame", type=int, default=10, help="mu0 = 10")
    ap.add_argument("--out", default=os.path.join(here, "data/watcher_schedule_s_300.csv"))
    args = ap.parse_args()

    ue = parse_position_triplet(args.ue)
    rows = load_trace(args.trace)
    sched = build_schedule(rows, ue, args.elev_threshold, args.warmup_real_s,
                           args.carrier_hz, args.snr_ref_db, args.slots_per_frame)

    with open(args.out, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=["time_s", "sfn", "elevation_deg",
                                          "delay_ms", "doppler_hz", "snr_db", "mode"])
        w.writeheader()
        w.writerows(sched)

    print(f"wrote {args.out}")
    print(f"UE={ue}  elev_threshold={args.elev_threshold} deg  "
          f"warmup_real={args.warmup_real_s} s  carrier={args.carrier_hz/1e9:.5f} GHz")
    summarize(sched)


if __name__ == "__main__":
    main()
