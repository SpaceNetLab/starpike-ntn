"""Docker Compose rendering for UERANSIM pairs."""

from __future__ import annotations

from .config import (
    AMF_IP,
    IMAGE,
    MCC,
    MNC,
    NETWORK,
    NTN_TRACE_MOUNT,
    SIG_FIELDS,
    TAC,
    UE_AMF,
    UE_IMEI,
    UE_IMEISV,
    UE_KI,
    UE_OP,
)

SERVICE_TMPL = """\
  {name}:
    image: {image}
    container_name: {name}
    stdin_open: true
    tty: true
{ipc}    environment:
      MCC: "{mcc}"
      MNC: "{mnc}"
      TAC: "{tac}"
      AMF_IP: "{amf_ip}"
      # TODO(bxhu): ASan for memory debugging — uncomment to inject
      # ASAN_OPTIONS into the multi-pair containers (the docker .env
      # file is NOT read by ueran.py's generated compose, so this is
      # the only effective injection point for ASan-built binaries).
      # See memory/project_ntn_litesys_delayqueue_race.md.
      # ASAN_OPTIONS: "detect_leaks=0:abort_on_error=1:halt_on_error=1:print_stacktrace=1:symbolize=1"
{extra_env}
    volumes:
      - ../configs:/configs:ro
      - ../scripts:/scripts:ro
      - /etc/timezone:/etc/timezone:ro
      - /etc/localtime:/etc/localtime:ro
{extra_mount}
    entrypoint: ["/bin/bash", "{entrypoint}"]
    cap_add:
      - NET_ADMIN
    privileged: true
{depends}
    networks:
      default:
        ipv4_address: {ipv4}
"""

# cee_lite daemon container — only emitted when --cee-lite is passed.
CEE_LITE_DAEMON_TMPL = """\
  ntn_cee_lite:
    image: {image}
    container_name: ntn_cee_lite
    ipc: "host"
    volumes:
      - {trace_host_path}:{trace_mount}:ro
    entrypoint: ["/UERANSIM/build/cee_lite_daemon"]
    command: ["--trace", "{trace_mount}", "--start-unix-ms", "{start_unix_ms}", "--tick-ms", "1"]
    restart: unless-stopped
"""


def _render_ntn_env(ntn: dict | None) -> str:
    """Emit YAML env lines for the NTN block. Empty if ntn is None."""
    if not ntn:
        return ""
    lines = [
        f'      NTN_MODE: "{ntn["mode"]}"',
        f'      NTN_TRACE_FILE: "{NTN_TRACE_MOUNT}"',
        f'      NTN_START_UNIX_MS: "{ntn["startUnixMs"]}"',
        f'      NTN_UE_X: "{ntn["uePosition"]["x"]}"',
        f'      NTN_UE_Y: "{ntn["uePosition"]["y"]}"',
        f'      NTN_UE_Z: "{ntn["uePosition"]["z"]}"',
        f'      NTN_CARRIER_HZ: "{ntn.get("carrierHz", 2.0e9)}"',
        f'      NTN_TA_MODE: "{ntn.get("taMode", "precompensate")}"',
        f'      NTN_TA_REFRESH_MS: "{ntn.get("taRefreshMs", 1000)}"',
    ]
    if ntn["mode"] == "transparent":
        lines += [
            f'      NTN_GNB_X: "{ntn["gnbPosition"]["x"]}"',
            f'      NTN_GNB_Y: "{ntn["gnbPosition"]["y"]}"',
            f'      NTN_GNB_Z: "{ntn["gnbPosition"]["z"]}"',
        ]
    sig = ntn.get("signaling") or {}
    enabled = sig.get("enabled", True)
    lines.append(f'      NTN_SIG_ENABLED: "{"true" if enabled else "false"}"')
    for k in SIG_FIELDS:
        if k in sig:
            lines.append(f'      NTN_SIG_{k.upper()}: "{sig[k]}"')
    return "\n" + "\n".join(lines)


def _render_ntn_mount(trace_host_path: str | None) -> str:
    if not trace_host_path:
        return ""
    return f"      - {trace_host_path}:{NTN_TRACE_MOUNT}:ro\n"


def _ipc_block(cee_lite: bool) -> str:
    return '    ipc: "host"\n' if cee_lite else ""


def _cee_env(cee_lite: bool) -> str:
    return '\n      NTN_CEE_LITE: "1"' if cee_lite else ""


def render_gnb_service(p: dict, ntn: dict | None = None, trace_host_path: str | None = None,
                      cee_lite: bool = False) -> str:
    extra_env = (
        f'      NCI: "{p["nci"]}"\n'
        f'      GNB_IP: "{p["gnb_ip"]}"'
        + _render_ntn_env(ntn)
        + _cee_env(cee_lite)
    )
    return SERVICE_TMPL.format(
        name=p["gnb_name"],
        image=IMAGE,
        mcc=MCC,
        mnc=MNC,
        tac=TAC,
        amf_ip=AMF_IP,
        extra_env=extra_env,
        extra_mount=_render_ntn_mount(trace_host_path),
        entrypoint="/scripts/gnb-entrypoint.sh",
        depends="",
        ipv4=p["gnb_ip"],
        ipc=_ipc_block(cee_lite),
    )


def render_ue_service(p: dict, ntn: dict | None = None, trace_host_path: str | None = None,
                     cee_lite: bool = False) -> str:
    extra_env = (
        f'      GNB_IP: "{p["gnb_ip"]}"\n'
        f'      UE_IMSI: "{p["imsi"]}"\n'
        f'      UE_KI: "{UE_KI}"\n'
        f'      UE_OP: "{UE_OP}"\n'
        f'      UE_AMF: "{UE_AMF}"\n'
        f'      UE_IMEI: "{UE_IMEI}"\n'
        f'      UE_IMEISV: "{UE_IMEISV}"'
        + _render_ntn_env(ntn)
        + _cee_env(cee_lite)
    )
    depends = f"    depends_on:\n" f"      - {p['gnb_name']}\n"
    extra_mount = _render_ntn_mount(trace_host_path)
    extra_mount += "      - ../generated/iperflogs:/iperflogs\n"
    extra_mount += "    devices:\n      - /dev/net/tun:/dev/net/tun\n"
    return SERVICE_TMPL.format(
        name=p["ue_name"],
        image=IMAGE,
        mcc=MCC,
        mnc=MNC,
        tac=TAC,
        amf_ip=AMF_IP,
        extra_env=extra_env,
        extra_mount=extra_mount,
        entrypoint="/scripts/ue-entrypoint.sh",
        depends=depends.rstrip("\n"),
        ipv4=p["ue_ip"],
        ipc=_ipc_block(cee_lite),
    )


def render_cee_lite_service(trace_host_path: str, start_unix_ms: int) -> str:
    return CEE_LITE_DAEMON_TMPL.format(
        image=IMAGE,
        trace_host_path=trace_host_path,
        trace_mount=NTN_TRACE_MOUNT,
        start_unix_ms=start_unix_ms,
    )


def render_compose(pairs: list[dict], ntn: dict | None = None, trace_host_path: str | None = None,
                   cee_lite: bool = False) -> str:
    services = []
    if cee_lite:
        if not trace_host_path or not ntn:
            raise ValueError("cee_lite requires a scenario with trace + startUnixMs")
        services.append(render_cee_lite_service(trace_host_path, int(ntn["startUnixMs"])))
    for p in pairs:
        services.append(render_gnb_service(p, ntn, trace_host_path, cee_lite=cee_lite))
        services.append(render_ue_service(p, ntn, trace_host_path, cee_lite=cee_lite))
    return (
        "# Auto-generated by ueran.py - do not edit by hand.\n"
        "services:\n"
        + "".join(services)
        + "\nnetworks:\n"
        "  default:\n"
        "    external: true\n"
        f"    name: {NETWORK}\n"
    )
