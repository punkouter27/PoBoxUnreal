"""The scene fingerprint Unreal writes back over URLab's rebuild (RULES.md R15).

    uv run --no-project --python 3.12 --with mujoco==4.0.0 --with numpy python tools/fingerprint.py          # write
    uv run --no-project --python 3.12 --with mujoco==4.0.0 --with numpy python tools/fingerprint.py --check  # exit 1 if
    stale

URLab rebuilds an MJCF from components and loses part of it: the <option> block, the free joint's defaults (MuJoCo's
own compile of ring.xml gives the R1's free joint the creature's global joint default: damping 0.05, armature 0.01,
frictionloss 0.2), site positions, and double precision. This writes Content/Data/ring_fingerprint.json from MuJoCo's
own
compile of training/assets/ring.xml: the contract's physics.option plus every dof, joint, actuator, body and geom
number,
by name. The creature part is cross-checked against the contract (masses, actuator gains/ranges, joint ranges) so the
fingerprint can never carry a body the contract does not describe. Unreal (BoxController) applies it at bind time,
then asserts the counts and a checksum.
"""

import argparse
import json
import sys
from pathlib import Path

import mujoco
import numpy as np

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "training"))
import contract as C  # noqa: E402

SCENE = ROOT / "training" / "assets" / "ring.xml"
OUT = ROOT / "Content" / "Data" / "ring_fingerprint.json"


def fl(x):
    return [float(v) for v in np.asarray(x).ravel()]


def name(m, t, i):
    return mujoco.mj_id2name(m, t, i) or ""


def build():
    iface = C.interface()
    c = iface.contract
    m = mujoco.MjModel.from_xml_path(
        str(SCENE.resolve())
    )  # absolute: MuJoCo 4.0.0 mis-resolves included meshes otherwise
    T = mujoco.mjtObj
    E = []

    # options: the contract's, and the compiled scene must already equal them (ring.xml's <option> is the contract's)
    opt = dict(c["physics"]["option"])
    for k, v in opt.items():
        got = getattr(m.opt, k)
        if not np.allclose(np.asarray(got, dtype=float), np.asarray(v, dtype=float)):
            E.append(f"ring.xml option {k} = {fl(got) if np.ndim(got) else float(got)} != contract {v}")

    bodies = {}
    for b in range(1, m.nbody):
        n = name(m, T.mjOBJ_BODY, b)
        bodies[n] = {
            "mass": float(m.body_mass[b]),
            "inertia": fl(m.body_inertia[b]),
            "ipos": fl(m.body_ipos[b]),
            "iquat": fl(m.body_iquat[b]),
        }
        cb = c["morphology"]["bodies"].get(n)
        if cb is None:
            E.append(f"body {n} is not in the contract")
        elif abs(cb["mass"] - bodies[n]["mass"]) > 1e-6:
            E.append(f"body {n} mass {bodies[n]['mass']} != contract {cb['mass']}")

    dofs = []
    joints = []
    for j in range(m.njnt):
        jn = name(m, T.mjOBJ_JOINT, j)
        nd = {int(mujoco.mjtJoint.mjJNT_FREE): 6, int(mujoco.mjtJoint.mjJNT_BALL): 3}.get(int(m.jnt_type[j]), 1)
        d0 = int(m.jnt_dofadr[j])
        joints.append(
            {
                "name": jn,
                "type": int(m.jnt_type[j]),
                "range": fl(m.jnt_range[j]),
                "damping": fl(m.dof_damping[d0 : d0 + nd]),
                "armature": fl(m.dof_armature[d0 : d0 + nd]),
                "frictionloss": fl(m.dof_frictionloss[d0 : d0 + nd]),
            }
        )
        dofs.append(nd)
    by_joint = {j["name"]: j for j in c["morphology"]["joints"]}
    for jj in joints:
        cj = by_joint.get(jj["name"])
        if cj is not None and not np.allclose(jj["range"], cj["range"], atol=1e-6):
            E.append(f"joint {jj['name']} range {jj['range']} != contract {cj['range']}")

    actuators = {}
    for a in range(m.nu):
        an = name(m, T.mjOBJ_ACTUATOR, a)
        actuators[an] = {
            "gainprm": fl(m.actuator_gainprm[a]),
            "biasprm": fl(m.actuator_biasprm[a]),
            "ctrlrange": fl(m.actuator_ctrlrange[a]),
            "forcerange": fl(m.actuator_forcerange[a]),
            "gear": fl(m.actuator_gear[a]),
        }
        ca = c["morphology"]["actuators"].get(an)
        if ca is None:
            E.append(f"actuator {an} is not in the contract")
            continue
        for k in ("gainprm", "biasprm", "ctrlrange", "forcerange", "gear"):
            if not np.allclose(actuators[an][k], ca[k], atol=1e-9):
                E.append(f"actuator {an} {k} {actuators[an][k]} != contract {ca[k]}")

    geoms = []
    count = {}
    for g in range(m.ngeom):
        b = int(m.geom_bodyid[g])
        k = count.get(b, 0)
        count[b] = k + 1
        geoms.append(
            {
                "name": name(m, T.mjOBJ_GEOM, g),
                "body": "world" if b == 0 else name(m, T.mjOBJ_BODY, b),
                "index": k,
                "type": int(m.geom_type[g]),
                # full geometry: URLab rebuilds fromto capsules (the R1's 14 foot contacts) as spheres, losing the
                # half-length; Unreal writes these back (R15), including the broadphase bounds MuJoCo derived from them
                "size": fl(m.geom_size[g]),
                "pos": fl(m.geom_pos[g]),
                "quat": fl(m.geom_quat[g]),
                "rbound": float(m.geom_rbound[g]),
                "aabb": fl(m.geom_aabb[g]),
                "visual": bool(m.geom_contype[g] == 0 and m.geom_conaffinity[g] == 0),
                "friction": fl(m.geom_friction[g]),
                "solref": fl(m.geom_solref[g]),
                "solimp": fl(m.geom_solimp[g]),
                "condim": int(m.geom_condim[g]),
                "priority": int(m.geom_priority[g]),
                "contype": int(m.geom_contype[g]),
                "conaffinity": int(m.geom_conaffinity[g]),
                "margin": float(m.geom_margin[g]),
                "gap": float(m.geom_gap[g]),
            }
        )
    if E:
        raise SystemExit("fingerprint refused:\n  - " + "\n  - ".join(E))

    home = fl(m.key_qpos[0]) if m.nkey else fl(m.qpos0)
    return {
        "_comment": (
            "GENERATED by tools/fingerprint.py from MuJoCo's own compile of training/assets/ring.xml. Do not edit."
        ),
        "creature": iface.creature,
        "interface_sha256": iface.hashes["interface_sha256"],
        "morphology_sha256": iface.hashes["morphology_sha256"],
        "physics_sha256": iface.hashes["physics_sha256"],
        "mujoco": mujoco.__version__,
        "counts": {"nq": m.nq, "nv": m.nv, "nu": m.nu, "nbody": m.nbody, "njnt": m.njnt, "ngeom": m.ngeom},
        "total_mass": float(np.sum(m.body_mass)),
        "option": opt,
        "home_qpos": home,
        "bodies": bodies,
        "joints": joints,
        "actuators": actuators,
        "geoms": geoms,
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    if mujoco.__version__ != C.lock_entry()["mujoco"]:
        raise SystemExit(f"MuJoCo {mujoco.__version__} != the contract's {C.lock_entry()['mujoco']} (R17)")
    text = json.dumps(build(), indent=1) + "\n"
    if a.check:
        if not OUT.is_file() or OUT.read_text(encoding="utf-8") != text:
            print(f"STALE: {OUT.relative_to(ROOT)}")
            return 1
        print(f"OK: {OUT.relative_to(ROOT)}")
        return 0
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(text, encoding="utf-8", newline="\n")
    print(f"wrote {OUT.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
