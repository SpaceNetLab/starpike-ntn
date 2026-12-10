# Satellite traces

Generate orbital CSVs and ground-track maps from TLE data.

Install [Python dependencies](../../../docs/env_setting.md) from the
repository-root `requirements.txt`. Cartopy downloads Natural Earth map
data on first use; populate its cache for offline plotting.
`tle/default_leo600.tle` is the bundled local input.

## Generate a trace

```bash
cd starpike/simulation/leo-sim

python3 download_tle.py starlink --name-contains "[DTC]" -o tle/starlink_dtc.tle

python3 generate_orbital_trace.py -g s -t 600 \
  --tle tle/starlink_dtc.tle --sat-index 0 \
  --gnd-position '{"x": -2706714.0, "y": -4261882.0, "z": 3885680.0}' \
  -o data/orbital_trace_s_600.csv --demo-pdf demo_trace.pdf
```

## Filter TLE entries

```bash
# All Starlink entries
python3 download_tle.py starlink -o tle/starlink.tle

# Entries with the Direct-to-Cell name tag
python3 download_tle.py starlink --name-contains "[DTC]" -o tle/starlink_dtc.tle

# Entries in an altitude range
python3 download_tle.py starlink --min-alt-km 330 --max-alt-km 380 -o tle/starlink_350km.tle
```

## Parameters

| Argument | Meaning | Example |
| --- | --- | --- |
| `-g`, `-t` | Time unit and duration | `-g s -t 600` |
| `--tle` | Input TLE | `--tle tle/default_leo600.tle` |
| `--sat-index` | Zero-based satellite index | `--sat-index 0` |
| `--gnd-position` | Ground-station ECEF coordinates, metres | `'{"x": -2706714.0, "y": -4261882.0, "z": 3885680.0}'` |
| `-o` | Output CSV | `-o data/orbital_trace_s_600.csv` |
| `--demo-pdf` | Output map | `--demo-pdf demo_trace.pdf` |

Select the generated trace in an [OAI-NTN scenario](../../../docs/oai_extension.md).


