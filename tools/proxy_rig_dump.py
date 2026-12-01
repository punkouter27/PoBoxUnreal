"""Dump the R1 proxy rig from the ring scene at keyframe "home" (R29/R31 bind pose).

    uv run --no-project --python 3.12 --with mujoco==4.0.0 --with numpy python training/tools/proxy_rig_dump.py

Writes Art/Export/r1_proxy_rig.json: every creature body {name, parent, xpos, xquat (w,x,y,z)} in MuJoCo world
coordinates (metres, right-handed, Z-up, faces +X), and every visual mesh geom {mesh, file, body, xpos, xquat,
scale, rgba}. Scripts/blender/build_r1_proxy.py builds SK_unitree_r1_a5_Proxy from it.
"""

import json
from pathlib import Path

import mujoco
import numpy as np

ROOT = Path(__file__).resolve().parents[2]
SCENE = (
    ROOT / "training" / "assets" / "ring.xml"
).resolve()  # absolute: MuJoCo 4.0.0 mis-resolves included meshes otherwise
CREATURE_DIR = (ROOT.parent / "PoPunkouterSoftware" / "docs" / "unite" / "creatures" / "unitree_r1_a5").resolve()
OUT = ROOT / "Art" / "Export" / "r1_proxy_rig.json"


def _aabb(m, d, g, mid):
    a, n = int(m.mesh_vertadr[mid]), int(m.mesh_vertnum[mid])
    v = m.mesh_vert[a : a + n] @ d.geom_xmat[g].reshape(3, 3).T + d.geom_xpos[g]
    return [[float(x) for x in v.min(0)], [float(x) for x in v.max(0)]]


def main():
    m = mujoco.MjModel.from_xml_path(str(SCENE))
    d = mujoco.MjData(m)
    mujoco.mj_resetDataKeyframe(m, d, mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_KEY, "home"))
    mujoco.mj_forward(m, d)
    T = mujoco.mjtObj
    root = mujoco.mj_name2id(m, T.mjOBJ_BODY, "pelvis")
    bodies = []
    for b in range(1, m.nbody):
        if int(m.body_rootid[b]) != root:
            continue
        p = int(m.body_parentid[b])
        bodies.append(
            {
                "name": mujoco.mj_id2name(m, T.mjOBJ_BODY, b),
                "parent": mujoco.mj_id2name(m, T.mjOBJ_BODY, p) if p != 0 else None,
                "xpos": [float(v) for v in d.xpos[b]],
                "xquat": [float(v) for v in d.xquat[b]],
            }
        )
    geoms = []
    for g in range(m.ngeom):
        if m.geom_type[g] != mujoco.mjtGeom.mjGEOM_MESH or int(m.body_rootid[m.geom_bodyid[g]]) != root:
            continue
        if m.geom_contype[g] or m.geom_conaffinity[g]:
            continue  # visual geoms only
        mid = int(m.geom_dataid[g])
        mesh = mujoco.mj_id2name(m, T.mjOBJ_MESH, mid)
        q = np.zeros(4)
        mujoco.mju_mat2Quat(q, d.geom_xmat[g])
        geoms.append(
            {
                "mesh": mesh,
                "file": str(CREATURE_DIR / "meshes" / f"{mesh}.STL"),
                "body": mujoco.mj_id2name(m, T.mjOBJ_BODY, m.geom_bodyid[g]),
                "xpos": [float(v) for v in d.geom_xpos[g]],
                "xquat": [float(v) for v in q],
                "scale": [float(v) for v in m.mesh_scale[mid]],
                # MuJoCo recentres a mesh on its inertial frame: the vertex offset that undoes it
                "mesh_pos": [float(v) for v in m.mesh_pos[mid]],
                "mesh_quat": [float(v) for v in m.mesh_quat[mid]],
                "rgba": [float(v) for v in m.geom_rgba[g]],
                # world AABB of MuJoCo's own compiled vertices: what the Blender build is checked against
                "world_aabb": _aabb(m, d, g, mid),
            }
        )
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(json.dumps({"scene": str(SCENE), "keyframe": "home", "bodies": bodies, "geoms": geoms}, indent=1))
    print(f"wrote {OUT}: {len(bodies)} bodies, {len(geoms)} visual meshes")


if __name__ == "__main__":
    main()
