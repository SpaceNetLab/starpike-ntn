"""Open5GS MongoDB subscriber management."""

from __future__ import annotations

import os
import subprocess
import tempfile

from .config import MONGO_CONTAINER, UE_AMF, UE_KI, UE_OP
from .shell import run

_SUB_DOC_TMPL = """{{
  imsi: "{imsi}",
  security: {{ k: "{k}", amf: "{amf}", op: "{op}", opc: null }},
  ambr: {{ downlink: {{ value: 1, unit: 3 }},
          uplink:   {{ value: 1, unit: 3 }} }},
  slice: [{{
    sst: 1, default_indicator: true,
    session: [{{
      name: "internet", type: 3,
      ambr: {{ downlink: {{ value: 1, unit: 3 }},
              uplink:   {{ value: 1, unit: 3 }} }},
      qos: {{ index: 9,
              arp: {{ priority_level: 8,
                      pre_emption_capability: 1,
                      pre_emption_vulnerability: 1 }} }}
    }}]
  }}],
  schema_version: 1,
  access_restriction_data: 32
}}"""


def _mongosh(script: str, check: bool = True):
    """Run a mongosh script in the open5gs database."""
    with tempfile.NamedTemporaryFile(mode="w", suffix=".js", delete=False) as f:
        f.write(script)
        local_path = f.name
    remote_path = f"/tmp/{os.path.basename(local_path)}"
    try:
        run(["docker", "cp", local_path, f"{MONGO_CONTAINER}:{remote_path}"])
        run(
            ["docker", "exec", MONGO_CONTAINER, "mongosh", "--quiet", "open5gs", "--file", remote_path],
            check=check,
        )
    finally:
        try:
            os.unlink(local_path)
        except OSError:
            pass
        subprocess.run(
            ["docker", "exec", MONGO_CONTAINER, "rm", "-f", remote_path],
            capture_output=True,
            text=True,
        )


def mongo_upsert_many(imsis: list[str]):
    """Batch-upsert all subscribers in one mongosh call (bulkWrite)."""
    ops = []
    for imsi in imsis:
        doc = _SUB_DOC_TMPL.format(imsi=imsi, k=UE_KI, op=UE_OP, amf=UE_AMF)
        ops.append(
            f'{{ updateOne: {{ filter: {{ imsi: "{imsi}" }}, '
            f"update: {{ $set: {doc} }}, upsert: true }} }}"
        )
    script = "db.subscribers.bulkWrite([\n  " + ",\n  ".join(ops) + "\n], { ordered: false });\n"
    _mongosh(script)


def mongo_delete_many(imsis: list[str]):
    """Batch-delete subscribers in one mongosh call."""
    quoted = ", ".join(f'"{i}"' for i in imsis)
    script = f"db.subscribers.deleteMany({{ imsi: {{ $in: [{quoted}] }} }});\n"
    _mongosh(script, check=False)

