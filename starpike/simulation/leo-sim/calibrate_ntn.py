#!/usr/bin/env python3
"""Recompute all NTN calibration constants for the standalone conf/ baseline
(gnb/ue-ntn-{trans,regen}.conf) from an orbital trace + gNB/UE ECEF positions.

Formulas follow docs/oai_extension.md checklist (items 3-7) and the project's
docker/generate-configs.py. Geometry was cross-validated against OAI runtime
logs (feeder 53.4 kHz, service 51.2 kHz, total delay 30.48 ms at t=0).

Prints a per-mode table; does NOT edit confs (apply after review).
"""
import csv, math, sys
from pathlib import Path

C = 299_792_458.0
FC_DL = 2_488_400_000.0          # DL carrier center (from gNB log "DL frequency")
R17_POS = 1.3                     # m/unit  (38.331 NCellEphemerisCoords-r17)
R17_VEL = 0.06                    # m/s/unit
TA_UNIT = 4.072e-9                # ta-Common-r17 unit (s)
DRIFT_UNIT = 0.2e-9               # ta-CommonDrift-r17 unit (s/s)
SLOT_MS = 1.0                     # mu0 slot duration

GNB_SF = (-2706714.0, -4261882.0, 3885680.0)   # San Francisco feeder station
UE_NY  = (1333998.0, -4654044.0, 4138300.0)    # New York

def load_trace(path):
    rows = []
    with open(path) as f:
        r = csv.reader(f); next(r)
        for c in r:
            if not c: continue
            rows.append([float(x) for x in c])  # t,px,py,pz,vx,vy,vz
    return rows

def dist(a, b):
    return math.sqrt(sum((a[i]-b[i])**2 for i in range(3)))

def radial_vel(sat_p, sat_v, ground):
    """d(|ground-sat|)/dt = -(sat_v . unit(ground-sat))."""
    d = [ground[i]-sat_p[i] for i in range(3)]
    r = math.sqrt(sum(x*x for x in d))
    u = [x/r for x in d]
    return -(sat_v[0]*u[0]+sat_v[1]*u[1]+sat_v[2]*u[2]), r

def link_series(rows, ground):
    """Return per-sample (t, one_way_delay_s, doppler_hz) for ground<->sat link."""
    out = []
    for row in rows:
        t = row[0]; sp = (row[1],row[2],row[3]); sv = (row[4],row[5],row[6])
        drdt, r = radial_vel(sp, sv, ground)   # drdt = d(distance)/dt
        delay = r / C
        # Doppler at UE/gnd: closing (drdt<0) => positive freq shift.
        doppler = -drdt / C * FC_DL
        out.append((t, delay, doppler, drdt))
    return out

def deriv(series, idx_val):
    """Finite diff of series[*][idx_val] vs time at t=0 (per second)."""
    t0,t1 = series[0][0], series[1][0]
    dt = (t1 - t0)
    return (series[1][idx_val] - series[0][idx_val]) / dt

def r17(v, scale): return int(round(v/scale))

def main():
    default_trace = Path(__file__).resolve().parent / "data/orbital_trace_s_300.csv"
    trace = sys.argv[1] if len(sys.argv) > 1 else str(default_trace)
    rows = load_trace(trace)
    feeder = link_series(rows, GNB_SF)   # SAT<->gNB(SF)
    service = link_series(rows, UE_NY)   # SAT<->UE(NY)

    # t=0
    f0d, f0dop = feeder[0][1], feeder[0][2]
    s0d, s0dop = service[0][1], service[0][2]
    tot0_delay = f0d + s0d
    tot0_dop   = f0dop + s0dop

    # drifts (s/s and Hz/s) at t=0
    f_delay_drift = deriv(feeder, 1)      # feeder one-way delay drift s/s
    s_delay_drift = deriv(service, 1)
    tot_delay_drift = f_delay_drift + s_delay_drift

    # maxima over whole trace (for koffset / prop_delay safety)
    tot_oneway = [feeder[i][1]+service[i][1] for i in range(len(rows))]
    svc_oneway = [service[i][1] for i in range(len(rows))]
    max_tot_oneway_ms = max(tot_oneway)*1e3
    max_svc_oneway_ms = max(svc_oneway)*1e3

    # ephemeris r17 from t=0
    eph = dict(
        posX=r17(rows[0][1],R17_POS), posY=r17(rows[0][2],R17_POS), posZ=r17(rows[0][3],R17_POS),
        velX=r17(rows[0][4],R17_VEL), velY=r17(rows[0][5],R17_VEL), velZ=r17(rows[0][6],R17_VEL))

    print(f"trace = {trace}  ({len(rows)} rows)")
    print(f"VALIDATION vs OAI logs: feeder_dop={f0dop/1e3:.1f}kHz (exp 53.4), "
          f"service_dop={s0dop/1e3:.1f}kHz (exp 51.2), "
          f"total_delay={tot0_delay*1e3:.2f}ms (exp 30.48), "
          f"total_dop={tot0_dop/1e3:.1f}kHz (exp 104.6)")
    print()
    print("=== Ephemeris (both modes; SIB19 init, from trace t=0) ===")
    print(f"  positionX/Y/Z-r17  = {eph['posX']}, {eph['posY']}, {eph['posZ']}")
    print(f"  velocityVX/VY/VZ-r17 = {eph['velX']}, {eph['velY']}, {eph['velZ']}")
    print()

    # ---- TRANS (feeder + service) ----
    ta_common = round(2*f0d / TA_UNIT)                 # feeder RTT / unit
    ta_drift  = round(2*f_delay_drift / DRIFT_UNIT)    # feeder RTT drift / unit
    trans_koffset = math.ceil(2*max_tot_oneway_ms)     # max total RTT ms
    trans_propdelay = math.ceil(tot0_delay*1e3)        # total one-way ms (t=0)
    trans_initfo = round(tot0_dop)                     # total doppler
    trans_drift_us = round(2*f_delay_drift*1e6)        # feeder RTT drift us/s
    print("=== TRANS (gnb/ue-ntn-trans.conf) ===")
    print(f"  ta-Common-r17           = {ta_common}   # feeder RTT {2*f0d*1e3:.3f} ms")
    print(f"  ta-CommonDrift-r17      = {ta_drift}   # feeder RTT drift {2*f_delay_drift*1e6:.2f} us/s")
    print(f"  cellSpecificKoffset_r17 = {trans_koffset}   # max total RTT {2*max_tot_oneway_ms:.2f} ms")
    print(f"  rfsim prop_delay        = {trans_propdelay}   # total one-way {tot0_delay*1e3:.2f} ms")
    print(f"  --initial-fo            = {trans_initfo}   # total Doppler {tot0_dop/1e3:.2f} kHz")
    print(f"  --ntn-initial-time-drift= {trans_drift_us}   # feeder RTT drift us/s")
    print()

    # ---- REGEN (service only; gNB on sat) ----
    regen_koffset = math.ceil(2*max_svc_oneway_ms)
    regen_propdelay = math.ceil(s0d*1e3)
    regen_initfo = round(s0dop)
    regen_drift_us = round(s_delay_drift*1e6)
    print("=== REGEN (gnb/ue-ntn-regen.conf) ===")
    print(f"  ta-Common-r17           = 0")
    print(f"  ta-CommonDrift-r17      = 0")
    print(f"  cellSpecificKoffset_r17 = {regen_koffset}   # max service RTT {2*max_svc_oneway_ms:.2f} ms")
    print(f"  rfsim prop_delay        = {regen_propdelay}   # service one-way {s0d*1e3:.2f} ms")
    print(f"  --initial-fo            = {regen_initfo}   # service Doppler {s0dop/1e3:.2f} kHz")
    print(f"  --ntn-initial-time-drift= {regen_drift_us}   # service one-way drift us/s")

if __name__ == "__main__":
    main()
