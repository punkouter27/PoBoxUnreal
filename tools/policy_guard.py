"""R23 / R39 / R22: every .onnx in this repo must have its sidecar, its training card and its train_log.csv beside it,
a sidecar interface hash that matches the lock, a policy_sha256 that matches the file, and an entry in
agents/registry.json. A brain the registry marks ``legacy`` is fenced, not migrated: it still needs all of that,
but its sidecar may carry an older contract's interface hash (it is refused at load, R14/R46).
Used by tests/test_policies.py (CI) and runnable on its own:

    python tools/policy_guard.py            # exit 1 if any .onnx breaks the rule
"""

from __future__ import annotations

import hashlib
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import contract  # noqa: E402

SKIP_DIRS = {"Plugins", "Saved", "Intermediate", "Binaries", "DerivedDataCache", ".git", ".venv", "node_modules"}
REGISTRY = contract.ROOT / "agents" / "registry.json"


def all_onnx(root: Path = contract.ROOT) -> list[Path]:
    out = []
    for p in root.rglob("*.onnx"):
        if not SKIP_DIRS.intersection(p.relative_to(root).parts):
            out.append(p)
    return sorted(out)


def registry_shas() -> set[str]:
    if not REGISTRY.is_file():
        return set()
    return {p.get("policy_sha256") for p in json.loads(REGISTRY.read_text(encoding="utf-8")).get("policies", [])}


def legacy_shas() -> set[str]:
    if not REGISTRY.is_file():
        return set()
    pols = json.loads(REGISTRY.read_text(encoding="utf-8")).get("policies", [])
    return {p.get("policy_sha256") for p in pols if p.get("status") == "legacy"}


def problems(
    onnx: Path, lock_entry: dict | None = None, shas: set[str] | None = None, legacy: set[str] | None = None
) -> list[str]:
    allowed = {lock_entry["interface_sha256"]} if lock_entry else contract.lock_interfaces()
    shas = registry_shas() if shas is None else shas
    legacy = legacy_shas() if legacy is None else legacy
    E = []
    sidecar = onnx.with_suffix(".json")
    card = onnx.with_name(onnx.stem + ".training.json")
    log = onnx.with_name("train_log.csv")
    if not sidecar.is_file():
        E.append("no sidecar (R10/R23)")
    else:
        sc = json.loads(sidecar.read_text(encoding="utf-8"))
        if sc.get("interface_sha256") not in allowed and sc.get("policy_sha256") not in legacy:
            E.append(f"sidecar interface_sha256 {str(sc.get('interface_sha256'))[:16]} matches no contract in the lock")
        digest = hashlib.sha256(onnx.read_bytes()).hexdigest()
        if sc.get("policy_sha256") != digest:
            E.append("sidecar policy_sha256 != the file (the onnx changed after export)")
        elif digest not in shas:
            E.append("not listed in agents/registry.json (R22)")
    if not card.is_file():
        E.append(f"no training card {card.name} (R39)")
    if not log.is_file():
        E.append("no train_log.csv (R39)")
    return E


def main() -> int:
    bad = 0
    for p in all_onnx():
        E = problems(p)
        rel = p.relative_to(contract.ROOT).as_posix()
        print(f"{'FAIL' if E else 'OK  '} {rel}" + ("".join(f"\n       - {e}" for e in E)))
        bad += bool(E)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
