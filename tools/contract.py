"""The one contract loader (RULES.md R1, R5 Part 1.4). Every interface number this repo uses comes from here.

    uv run --no-project --python 3.12 --with mujoco==4.1.0 --with numpy python tools/contract.py --check
    ... tools/contract.py --pin      # deliberate: re-pin contracts.lock.json from UNITE
    ... tools/contract.py --header   # regenerate Source/PoBoxUnreal/BoxContract.gen.h

What it reads (never copies, R26/R27): the creature contract and the training envelope in UNITE, at
``<workspace>/PoPunkouterSoftware/docs/unite`` (override with ``POBOX_UNITE``). What it pins: ``contracts.lock.json``.
What it writes: ``Source/PoBoxUnreal/BoxContract.gen.h``, the constants the C++ side compiles in.

UNITE contract v3 (2026-12-02): the interface hash covers ``{archetype, observation, action, roles, obs_rules}``.
This file re-derives it with its own code, not UNITE's.

``--check`` exits 1 when any of these is stale:
  * the lock vs the UNITE contract (stated hashes, *and* the hashes re-derived from the contract's own blocks, so a
    hand-edited contract is caught even if its ``hashes`` block was edited too);
  * the contract major (this app is built for v3);
  * the lock vs the UNITE envelope (version and sha256);
  * the generated header vs the contract (or, on a checkout without UNITE, vs the lock);
  * the MuJoCo in this interpreter vs the contract's pin (R17).
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import sys
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
LOCK_PATH = ROOT / "contracts.lock.json"
HEADER_PATH = ROOT / "Source" / "PoBoxUnreal" / "BoxContract.gen.h"
WORLD_PATH = ROOT / "world.json"
CREATURE = "unitree_r1_a5"
CONTRACT_MAJOR = 4  # upgraded to UNITE v4 (MuJoCo 4.1.0)

# App-side choices that are *not* contract numbers (the contract leaves them to the policy, R8 slot rules).
# They travel in every card and sidecar so a consumer can read them back.
# The skill being trained is chosen with POBOX_SKILL (default footwork). "stand" is the first, simplest skill: zero
# velocity commands; the full real-Earth envelope (pushes, slopes, roughness, weak motors, latency, noise) applies.
SKILLS = {
    "footwork": {
        "skill": "footwork",
        "gait_period_s": 0.8,
        # vx, vy (m/s), wz (rad/s): PRD §4
        "command_ranges": {"vx": [-0.5, 1.0], "vy": [-0.3, 0.3], "wz": [-1.0, 1.0]},
    },
    "stand": {
        "skill": "stand",
        "gait_period_s": 0.8,
        "command_ranges": {"vx": [0.0, 0.0], "vy": [0.0, 0.0], "wz": [0.0, 0.0]},
    },
}
APP = SKILLS[os.environ.get("POBOX_SKILL", "footwork")]


class ContractError(RuntimeError):
    pass


def unite_dir() -> Path:
    return Path(os.environ.get("POBOX_UNITE", ROOT.parent / "PoPunkouterSoftware" / "unite"))


def unite_available() -> bool:
    return (unite_dir() / "creatures" / CREATURE / "contract.json").is_file()


def _canonical(obj) -> bytes:
    return json.dumps(obj, sort_keys=True, separators=(",", ":"), ensure_ascii=False).encode("utf-8")


def _sha(obj) -> str:
    return hashlib.sha256(_canonical(obj)).hexdigest()


def _strip_comments(obj):
    if isinstance(obj, dict):
        return {k: _strip_comments(v) for k, v in obj.items() if not k.startswith("_")}
    if isinstance(obj, list):
        return [_strip_comments(v) for v in obj]
    return obj


def envelope_sha256(env: dict) -> str:
    return _sha(_strip_comments(env))


def derived_hashes(c: dict) -> dict:
    """The three hashes re-derived from the contract's own blocks (authoritative UNITE v4 recipe)."""
    roles = c["roles"]
    iface = _sha(
        {
            "archetype": roles["archetype"],
            "observation": c["observation"],
            "action": c["action"],
            "roles": {
                "canonical_order": roles["canonical_order"],
                "mask": roles["mask"],
                "morphology_desc": roles["morphology_desc"],
            },
        }
    )
    return {
        "morphology_sha256": _sha(c["morphology"]),
        "interface_sha256": iface,
        "physics_sha256": _sha(c["physics"]),
    }


# ---------------------------------------------------------------------------------------------------- reading


def read_lock() -> dict:
    if not LOCK_PATH.is_file():
        raise ContractError(f"{LOCK_PATH.name} missing: run contract.py --pin")
    return json.loads(LOCK_PATH.read_text(encoding="utf-8"))


def _flat(e: dict) -> dict:
    """A lock entry with its hashes at the top level. emit_contract.py's lock_version 2 nests them under "hashes"
    (adopt_creature.py writes that form); the older --pin form has them flat. Both read the same here."""
    return {**e, **e["hashes"]} if isinstance(e.get("hashes"), dict) else dict(e)


def lock_entry(creature: str = CREATURE) -> dict:
    for e in read_lock()["creatures"]:
        if e["id"] == creature:
            return _flat(e)
    raise ContractError(f"{creature} is not in {LOCK_PATH.name}")


def lock_interfaces() -> set[str]:
    """Every creature's interface_sha256 in the lock: a brain for any locked creature conforms (R13)."""
    return {_flat(e)["interface_sha256"] for e in read_lock()["creatures"]}


def _raw_contract(creature: str) -> dict:
    p = unite_dir() / "creatures" / creature / "contract.json"
    if not p.is_file():
        raise ContractError(f"no contract for {creature!r} at {p} (R28: stop and report, never invent one)")
    return json.loads(p.read_text(encoding="utf-8"))


def raw_envelope() -> dict:
    p = unite_dir() / "training-envelope.json"
    if not p.is_file():
        raise ContractError(f"no training envelope at {p}")
    return json.loads(p.read_text(encoding="utf-8"))


def load_contract(creature: str = CREATURE) -> dict:
    """The contract, after proving it equals the lock (R14 on the training side)."""
    c = _raw_contract(creature)
    errs = contract_errors(c, lock_entry(creature))
    if errs:
        raise ContractError("; ".join(errs))
    return c


def load_envelope() -> dict:
    env = raw_envelope()
    pin = read_lock()["envelope"]
    got = {"version": env["envelope_version"], "sha256": envelope_sha256(env)}
    if got != {"version": pin["version"], "sha256": pin["sha256"]}:
        raise ContractError(
            f"envelope v{got['version']} {got['sha256'][:16]} != lock v{pin['version']} {pin['sha256'][:16]}"
        )
    return env


def contract_errors(c: dict, entry: dict) -> list[str]:
    E = []
    if int(c.get("contract_version", 0)) != CONTRACT_MAJOR:
        E.append(f"contract_version {c.get('contract_version')} != {CONTRACT_MAJOR} (this app targets UNITE v3)")
    d = derived_hashes(c)
    entry_hashes = entry.get("hashes") if isinstance(entry.get("hashes"), dict) else entry
    for k in ("interface_sha256", "morphology_sha256", "physics_sha256"):
        if c["hashes"][k] != entry_hashes[k]:
            E.append(f"{k}: contract states {c['hashes'][k][:16]}, lock pins {entry_hashes[k][:16]}")
        if d[k] != c["hashes"][k]:
            E.append(
                f"{k}: contract blocks hash to {d[k][:16]}, contract states {c['hashes'][k][:16]} (edited by hand?)"
            )
    if c["physics"]["mujoco"] != entry["mujoco"]:
        E.append(f"mujoco: contract {c['physics']['mujoco']} != lock {entry['mujoco']}")
    return E


# ---------------------------------------------------------------------------------------------------- the interface


@dataclass
class Interface:
    """Every number the brain path needs, role-ordered, derived only from the contract."""

    creature: str
    contract: dict
    roles: list[str]
    mask: np.ndarray  # (28,) float
    joint: list[str | None]  # joint name per role (None where masked)
    actuator: list[str | None]
    default: np.ndarray
    action_scale: np.ndarray
    soft_lo: np.ndarray
    soft_hi: np.ndarray
    range_lo: np.ndarray
    range_hi: np.ndarray
    kp: np.ndarray
    kd: np.ndarray
    effort: np.ndarray
    slots: dict  # name -> (start, size, scale)
    n_obs: int
    n_action: int
    action_clip: tuple[float, float]
    soft_limit_factor: float
    morphology_id: int
    onehot_size: int
    morphology_desc: list  # v3: 8 continuous descriptors, the last observation slot (replaces the one-hot)
    timestep: float
    decimation: int
    control_dt: float
    option: dict
    root_body: str
    hashes: dict = field(default_factory=dict)

    @property
    def n_roles(self) -> int:
        return len(self.roles)


def interface(creature: str = CREATURE, c: dict | None = None) -> Interface:
    c = c if c is not None else load_contract(creature)
    roles = list(c["roles"]["canonical_order"])
    n = len(roles)
    mask = np.asarray(c["roles"]["mask"], dtype=np.float64)
    by_role = {j["role"]: j for j in c["morphology"]["joints"] if j.get("role")}
    f = float(c["action"]["soft_limit_factor"])
    arrays = {k: np.zeros(n) for k in ("default", "scale", "lo", "hi", "rlo", "rhi", "kp", "kd", "effort")}
    joint, act = [None] * n, [None] * n
    for i, r in enumerate(roles):
        j = by_role.get(r)
        if j is None or mask[i] == 0:
            continue
        joint[i], act[i] = j["name"], j.get("actuator")
        lo, hi = (float(x) for x in j["range"])
        arrays["default"][i] = float(j.get("default") or 0.0)
        arrays["rlo"][i], arrays["rhi"][i] = lo, hi
        arrays["lo"][i] = lo + (1 - f) * 0.5 * (hi - lo)
        arrays["hi"][i] = hi - (1 - f) * 0.5 * (hi - lo)
        kp = j.get("kp")
        arrays["kp"][i] = float(kp or 0.0)
        arrays["kd"][i] = float(j.get("kd") or 0.0)  # RULES §9.6: null kd means 0, not "missing"
        arrays["effort"][i] = float(j.get("effort") or 0.0)
        s = j.get("action_scale")
        arrays["scale"][i] = float(s) if s else 0.25 * float(j.get("effort") or 1.0) / float(kp or 1.0)
    ph = c["physics"]
    if abs(ph["timestep"] * ph["decimation"] - ph["control_dt"]) > 1e-12:  # R19
        raise ContractError("timestep * decimation != control_dt")
    if [float(g) for g in ph["option"]["gravity"]] != [0.0, 0.0, -9.81]:  # R19
        raise ContractError(f"gravity {ph['option']['gravity']} is not Earth")
    return Interface(
        creature=creature,
        contract=c,
        roles=roles,
        mask=mask,
        joint=joint,
        actuator=act,
        default=arrays["default"],
        action_scale=arrays["scale"],
        soft_lo=arrays["lo"],
        soft_hi=arrays["hi"],
        range_lo=arrays["rlo"],
        range_hi=arrays["rhi"],
        kp=arrays["kp"],
        kd=arrays["kd"],
        effort=arrays["effort"],
        slots={s["name"]: (int(s["start"]), int(s["size"]), float(s["scale"])) for s in c["observation"]["slots"]},
        n_obs=int(c["observation"]["n_obs"]),
        n_action=int(c["action"]["n_action"]),
        action_clip=(float(c["action"]["clip"][0]), float(c["action"]["clip"][1])),
        soft_limit_factor=f,
        morphology_id=int(c["roles"].get("morphology_id", 0)),
        onehot_size=int(c["roles"].get("morphology_onehot_size", 0)),
        morphology_desc=[float(v) for v in c["roles"]["morphology_desc"]],
        timestep=float(ph["timestep"]),
        decimation=int(ph["decimation"]),
        control_dt=float(ph["control_dt"]),
        option=dict(ph["option"]),
        root_body=c["morphology"]["root_body"],
        hashes=dict(c["hashes"]),
    )


def creature_xml(creature: str = CREATURE) -> Path:
    return unite_dir() / "creatures" / creature / "creature.xml"


def banner(iface: Interface, env: dict | None = None) -> str:
    """R24: the one line a training log opens with."""
    h = iface.hashes
    e = f" envelope v{env['envelope_version']} {envelope_sha256(env)}" if env else ""
    return (
        f"[pobox] training {iface.creature} contract interface {h['interface_sha256']} "
        f"morphology {h['morphology_sha256'][:16]} physics {h['physics_sha256'][:16]}{e}"
    )


# ---------------------------------------------------------------------------------------------------- lock + header


def build_lock() -> dict:
    c = _raw_contract(CREATURE)
    if int(c.get("contract_version", 0)) != CONTRACT_MAJOR:
        raise ContractError(f"refusing to pin: contract_version {c.get('contract_version')} != {CONTRACT_MAJOR}")
    d = derived_hashes(c)
    if d != {k: c["hashes"][k] for k in d}:
        raise ContractError("refusing to pin: the contract's blocks do not hash to its stated hashes")
    env = raw_envelope()
    return {
        "_comment": "Pinned by tools/contract.py --pin (a deliberate run, never by hand). RULES.md R26.",
        "contract_version": CONTRACT_MAJOR,
        "creatures": [
            {
                "id": CREATURE,
                "path": f"PoPunkouterSoftware/docs/unite/creatures/{CREATURE}/contract.json",
                "archetype": c["roles"]["archetype"],
                "interface_sha256": c["hashes"]["interface_sha256"],
                "morphology_sha256": c["hashes"]["morphology_sha256"],
                "physics_sha256": c["hashes"]["physics_sha256"],
                "interface_sha256_16": c["hashes"]["interface_sha256_16"],
                "mujoco": c["physics"]["mujoco"],
                "hardware": "hardware" in c,
            }
        ],
        "envelope": {
            "path": "PoPunkouterSoftware/docs/unite/training-envelope.json",
            "version": env["envelope_version"],
            "sha256": envelope_sha256(env),
        },
    }


def render_header(iface: Interface, entry: dict) -> str:
    def f(v):
        t = f"{float(v):.9g}"
        return t if any(ch in t for ch in ".en") else t + ".0"  # "1" is an int literal in C++; "1.0f" is a float

    def farr(a):
        return "{ " + ", ".join(f(v) + "f" for v in a) + " }"

    def sarr(a):
        return "{ " + ", ".join(f'TEXT("{v}")' if v else "nullptr" for v in a) + " }"

    s = iface.slots
    opt = iface.option
    mj_major, mj_minor, mj_patch = (int(x) for x in entry["mujoco"].split("."))
    lines = [
        "// GENERATED by tools/contract.py from the UNITE contract - do not edit.",
        "// Regenerate: uv run --no-project --python 3.12 --with mujoco==4.1.0 --with numpy python "
        "tools/contract.py --header",
        "#pragma once",
        "",
        '#include "CoreMinimal.h"',
        "",
        "namespace BoxContract",
        "{",
        f"\tinline constexpr int ContractMajor = {CONTRACT_MAJOR};",
        f'\tinline constexpr const TCHAR* Creature = TEXT("{iface.creature}");',
        f'\tinline constexpr const TCHAR* InterfaceSha256 = TEXT("{entry["interface_sha256"]}");',
        f'\tinline constexpr const TCHAR* MorphologySha256 = TEXT("{entry["morphology_sha256"]}");',
        f'\tinline constexpr const TCHAR* PhysicsSha256 = TEXT("{entry["physics_sha256"]}");',
        f'\tinline constexpr const TCHAR* InterfaceSha16 = TEXT("{entry["interface_sha256_16"]}");',
        f'\tinline constexpr const TCHAR* MuJoCoVersion = TEXT("{entry["mujoco"]}");',
        f"\tinline constexpr int MuJoCoVersionHeader = {mj_major}{mj_minor:03d}{mj_patch:03d};",
        "",
        f"\tinline constexpr int NObs = {iface.n_obs};",
        f"\tinline constexpr int NAction = {iface.n_action};",
        f"\tinline constexpr int NRoles = {iface.n_roles};",
        f"\tinline constexpr int MorphologyId = {iface.morphology_id};",
        f"\tinline constexpr int OnehotSize = {iface.onehot_size};",
        f"\tinline constexpr float MorphologyDesc[{len(iface.morphology_desc)}] = {farr(iface.morphology_desc)};",
        f"\tinline constexpr float ActionClipLo = {f(iface.action_clip[0])}f;",
        f"\tinline constexpr float ActionClipHi = {f(iface.action_clip[1])}f;",
        "",
        f"\tinline constexpr double Timestep = {f(iface.timestep)};",
        f"\tinline constexpr int Decimation = {iface.decimation};",
        f"\tinline constexpr double ControlDt = {f(iface.control_dt)};",
        f"\tinline constexpr int Integrator = {int(opt['integrator'])};",
        f"\tinline constexpr int Cone = {int(opt['cone'])};",
        f"\tinline constexpr int Solver = {int(opt['solver'])};",
        f"\tinline constexpr int Jacobian = {int(opt['jacobian'])};",
        f"\tinline constexpr int Iterations = {int(opt['iterations'])};",
        f"\tinline constexpr int LsIterations = {int(opt['ls_iterations'])};",
        f"\tinline constexpr double Impratio = {f(opt['impratio'])};",
        f"\tinline constexpr double Tolerance = {f(opt['tolerance'])};",
        f"\tinline constexpr double Gravity[3] = {{ {', '.join(f(g) for g in opt['gravity'])} }};",
        f"\tinline constexpr double OSolref[2] = {{ {', '.join(f(g) for g in opt['o_solref'])} }};",
        f"\tinline constexpr double OSolimp[5] = {{ {', '.join(f(g) for g in opt['o_solimp'])} }};",
        f"\tinline constexpr double OFriction[5] = {{ {', '.join(f(g) for g in opt['o_friction'])} }};",
        f'\tinline constexpr const TCHAR* RootBody = TEXT("{iface.root_body}");',
        "",
        "\t// observation slots: start, size, scale (contract.observation.slots)",
    ]
    for name in s:
        cname = "".join(p.capitalize() for p in name.split("_"))
        st, sz, sc = s[name]
        lines.append(
            f"\tinline constexpr int {cname}Start = {st}; inline constexpr int {cname}Size = {sz}; "
            f"inline constexpr float {cname}Scale = {f(sc)}f;"
        )
    lines += [
        "",
        "\t// per role, in contract.roles.canonical_order",
        f"\tinline constexpr const TCHAR* Role[NRoles] = {sarr(iface.roles)};",
        f"\tinline constexpr const TCHAR* Joint[NRoles] = {sarr(iface.joint)};",
        f"\tinline constexpr const TCHAR* Actuator[NRoles] = {sarr(iface.actuator)};",
        f"\tinline constexpr float Mask[NRoles] = {farr(iface.mask)};",
        f"\tinline constexpr float Default[NRoles] = {farr(iface.default)};",
        f"\tinline constexpr float ActionScale[NRoles] = {farr(iface.action_scale)};",
        f"\tinline constexpr float SoftLo[NRoles] = {farr(iface.soft_lo)};",
        f"\tinline constexpr float SoftHi[NRoles] = {farr(iface.soft_hi)};",
        f"\tinline constexpr float Kp[NRoles] = {farr(iface.kp)};",
        f"\tinline constexpr float Kd[NRoles] = {farr(iface.kd)};",
        f"\tinline constexpr float Effort[NRoles] = {farr(iface.effort)};",
        "",
        "\t// app-side (not contract) numbers, carried in every card and sidecar",
        f"\tinline constexpr float GaitPeriodS = {f(APP['gait_period_s'])}f;",
        f"\tinline constexpr float CmdVx[2] = {farr(APP['command_ranges']['vx'])};",
        f"\tinline constexpr float CmdVy[2] = {farr(APP['command_ranges']['vy'])};",
        f"\tinline constexpr float CmdWz[2] = {farr(APP['command_ranges']['wz'])};",
        "}",
        "",
    ]
    return "\n".join(lines)


def header_hashes(text: str) -> dict:
    """The hashes a header was generated against (for the lock-only check on a checkout without UNITE)."""
    out = {}
    for k, key in (
        ("InterfaceSha256", "interface_sha256"),
        ("MorphologySha256", "morphology_sha256"),
        ("PhysicsSha256", "physics_sha256"),
    ):
        tag = f'{k} = TEXT("'
        i = text.find(tag)
        out[key] = text[i + len(tag) : text.find('"', i + len(tag))] if i >= 0 else None
    return out


def check() -> list[str]:
    E = []
    try:
        lock = read_lock()
    except ContractError as e:
        return [str(e)]
    entry = lock_entry()
    major = lock.get("contract_version", entry.get("contract_version"))  # lock_version 2 keeps it per creature
    if major != CONTRACT_MAJOR:
        E.append(f"lock contract_version {major} != {CONTRACT_MAJOR}")
    try:
        import mujoco

        if mujoco.__version__ != entry["mujoco"]:
            E.append(f"this interpreter runs MuJoCo {mujoco.__version__}, the contract pins {entry['mujoco']} (R17)")
    except ImportError:
        E.append("mujoco is not installed")
    header = HEADER_PATH.read_text(encoding="utf-8") if HEADER_PATH.is_file() else ""
    if not header:
        E.append(f"{HEADER_PATH.name} missing: run contract.py --header")
    if unite_available():
        c = _raw_contract(CREATURE)
        E += contract_errors(c, entry)
        env = raw_envelope()
        if (env["envelope_version"], envelope_sha256(env)) != (lock["envelope"]["version"], lock["envelope"]["sha256"]):
            E.append("training-envelope.json changed since the lock was pinned")
        if header and not E and header.replace("\r\n", "\n") != render_header(interface(CREATURE, c), entry):
            E.append(f"{HEADER_PATH.name} is stale: run contract.py --header")
    elif header:
        hh = header_hashes(header)
        entry_hashes = entry.get("hashes", entry)
        for k, v in hh.items():
            if v != entry_hashes[k]:
                E.append(f"{HEADER_PATH.name} {k} {str(v)[:16]} != lock {entry_hashes[k][:16]}")
    return E


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--check", action="store_true", help="exit 1 if the lock or the header is stale")
    ap.add_argument("--pin", action="store_true", help="write contracts.lock.json from UNITE (deliberate)")
    ap.add_argument("--header", action="store_true", help="regenerate the C++ constants header")
    a = ap.parse_args(argv)
    if a.pin:
        LOCK_PATH.write_text(json.dumps(build_lock(), indent=2) + "\n", encoding="utf-8")
        print(f"pinned {LOCK_PATH.name}")
    if a.header:
        HEADER_PATH.parent.mkdir(parents=True, exist_ok=True)
        HEADER_PATH.write_text(render_header(interface(), lock_entry()), encoding="utf-8", newline="\n")
        print(f"wrote {HEADER_PATH.relative_to(ROOT)}")
    if a.check or not (a.pin or a.header):
        E = check()
        mode = "against UNITE" if unite_available() else "lock-only (UNITE not present)"
        if E:
            print(f"STALE ({mode})")
            for e in E:
                print("  -", e)
            return 1
        print(f"OK ({mode}): {CREATURE} v{CONTRACT_MAJOR} interface {lock_entry()['interface_sha256_16']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
