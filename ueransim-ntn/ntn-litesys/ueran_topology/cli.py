"""Command-line interface for generic NTN-LiteSys topologies."""

from __future__ import annotations

import argparse
import json
import sys
from datetime import datetime, timezone
from pathlib import Path

from .model import TopologyError
from .render import TOPOLOGY_ROOT, render_bundle
from .runtime import collect, launch, ping, status, stop
from .scenario import load_scenario


def _scenario(path: str):
    return load_scenario(Path(path))


def _default_run_id(name: str) -> str:
    stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    return f"{name}-{stamp}"


def _cmd_validate(args) -> None:
    scenario = _scenario(args.scenario)
    print(json.dumps(scenario.topology.as_dict(), indent=2, sort_keys=True))


def _cmd_render(args) -> None:
    scenario = _scenario(args.scenario)
    bundle = render_bundle(
        scenario,
        Path(args.output_dir),
        start_unix_ms=args.start_unix_ms,
        lead_seconds=args.start_lead,
    )
    print(bundle.root)


def _cmd_up(args) -> None:
    scenario = _scenario(args.scenario)
    run_id = args.run_id or _default_run_id(scenario.topology.name)
    root = Path(args.state_root).resolve() / run_id
    bundle = launch(
        scenario,
        root,
        batch_size=args.batch_size,
        batch_delay_s=args.batch_delay,
        gnb_wait_s=args.gnb_wait,
        start_lead_s=args.start_lead,
    )
    print(bundle.root)


def _cmd_status(args) -> None:
    print(json.dumps(status(Path(args.state_dir)), indent=2))


def _cmd_collect(args) -> None:
    print(collect(Path(args.state_dir)))


def _cmd_ping(args) -> None:
    print(ping(Path(args.state_dir), args.ue, args.target, args.count))


def _cmd_down(args) -> None:
    print(stop(Path(args.state_dir), keep_subscribers=args.keep_subscribers))


def parser() -> argparse.ArgumentParser:
    root = argparse.ArgumentParser(description=__doc__)
    sub = root.add_subparsers(dest="command", required=True)

    validate = sub.add_parser("validate", help="validate and print an explicit topology")
    validate.add_argument("scenario")
    validate.set_defaults(func=_cmd_validate)

    render = sub.add_parser("render", help="render configs, Compose and manifest without starting Docker")
    render.add_argument("scenario")
    render.add_argument("--output-dir", required=True)
    render.add_argument("--start-unix-ms", type=int)
    render.add_argument("--start-lead", type=float, default=30.0)
    render.set_defaults(func=_cmd_render)

    up = sub.add_parser("up", help="render and launch a manifest-owned topology")
    up.add_argument("scenario")
    up.add_argument("--run-id")
    up.add_argument("--state-root", default=str(TOPOLOGY_ROOT / "generated"))
    up.add_argument("--batch-size", type=int, default=8)
    up.add_argument("--batch-delay", type=float, default=2.0)
    up.add_argument("--gnb-wait", type=float, default=5.0)
    up.add_argument("--start-lead", type=float, default=30.0)
    up.set_defaults(func=_cmd_up)

    for name, handler, help_text in (
        ("status", _cmd_status, "show manifest-owned container state"),
        ("collect", _cmd_collect, "capture logs and inspect output"),
        ("down", _cmd_down, "stop only this topology and remove its subscribers"),
    ):
        command = sub.add_parser(name, help=help_text)
        command.add_argument("state_dir")
        if name == "down":
            command.add_argument("--keep-subscribers", action="store_true")
        command.set_defaults(func=handler)

    ping_cmd = sub.add_parser("ping", help="ping through one UE TUN interface")
    ping_cmd.add_argument("state_dir")
    ping_cmd.add_argument("--ue", type=int, required=True)
    ping_cmd.add_argument("--target", default="8.8.8.8")
    ping_cmd.add_argument("--count", type=int, default=3)
    ping_cmd.set_defaults(func=_cmd_ping)
    return root


def main(argv: list[str] | None = None) -> None:
    args = parser().parse_args(argv)
    try:
        args.func(args)
    except TopologyError as exc:
        print(f"error: {exc}", file=sys.stderr)
        raise SystemExit(2) from exc
