# OAI-NTN data flow

## Trace to channel

Loading `sat_trace_file` fills the time, position, and velocity arrays in
`channel_desc_t`. During RF sample exchange, `rfsimulator_read()` calls
`update_channel_model()`; `interp_sat_trace()` supplies the satellite state.

Geometry determines `channel_offset` and the Doppler phase increment.
`rxAddInput()` applies sample delay, channel convolution, frequency shift,
path loss, and noise. REGEN uses service-link geometry; TRANS also includes
the feeder gNB geometry.

## SIB19 to UE compensation

The gNB broadcasts NTN assistance in SIB19. UE RRC/MAC processing, including
`configure_ntn_ta`, passes the FAPI NTN configuration to PHY
`phy_config_request` for timing and frequency compensation.

Initialize ephemeris, timing advance, drift, k-offset, and UE compensation
for the same trace epoch, endpoint positions, and numerology. Field
relationships are listed in the [configuration guide](oai_extension.md).

## Source references

| Path | Function |
| --- | --- |
| `starpike/deployment/conf/` | REGEN/TRANS gNB and UE templates |
| `starpike/simulation/leo-sim/` | Orbital CSV generation and compensation calibration |
| `starpike/openairinterface5g/openair1/SIMULATION/TOOLS/random_channel.c` | `load_sat_trace()` and channel trace storage |
| `starpike/openairinterface5g/radio/rfsimulator/simulator.c` | Link updates during RF sample exchange |
| `starpike/openairinterface5g/openair2/` | RRC/MAC NTN configuration |
| `starpike/openairinterface5g/openair1/` | UE PHY timing and frequency compensation |

## Prepare inputs

Generate orbital CSVs with the [trace tools](../starpike/simulation/leo-sim/README.md),
then select the trace and endpoint positions in the scenario.
Docker scenarios use `starpike/deployment/docker/generate-configs.py`.
For native templates, replace `@REPO_ROOT@` with the repository path.
See [environment setup](env_setting.md) for dependencies.
