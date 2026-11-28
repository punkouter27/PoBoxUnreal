"""The two-R1 ring for Unreal: training/assets/ring.xml with its R1 replaced by two prefixed copies (red_, blue_).

    uv run --no-project --python 3.12 --with mujoco==4.0.0 --with numpy python tools/duel_scene.py

An MJCF <include> cannot mount the same creature twice (names clash), so this uses MuJoCo's own MjSpec.attach with a
prefix, which is the spec-level form of the R3 mount: the creature body comes unchanged from UNITE's creature.xml, the
host (ring.xml) supplies the compiler settings, the contract's <option> and the "floor" geom.

Writes (untracked, under Saved/, never into UNITE):
  Saved/PoBox/mjcf/ring_duel.xml   flat MJCF URLab imports
  Saved/PoBox/mjcf/meshes/*.STL    the creature meshes it references
and checks the result compiles to exactly 2 x the single-R1 creature (bodies, dofs, actuators, mass).
"""

import math
import shutil
import sys
from pathlib import Path

import mujoco
import numpy as np

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "training"))
import contract as C  # noqa: E402

SCENE = ROOT / "training" / "assets" / "ring.xml"
OUT_DIR = ROOT / "Saved" / "PoBox" / "mjcf"
OUT = OUT_DIR / "ring_duel.xml"
# corners of the fight: 2.4 m apart, facing each other (red faces +X, blue faces -X)
FIGHTERS = (("red_", (-1.2, 0.0), 0.0), ("blue_", (1.2, 0.0), math.pi))


def yaw_quat(yaw):
    return [math.cos(yaw / 2), 0.0, 0.0, math.sin(yaw / 2)]


def build():
    iface = C.interface()
    creature = C.creature_xml()
    host = mujoco.MjSpec.from_file(str(SCENE.resolve()))
    single = host.compile()

    # drop the single R1 and everything of the scene that names it (keyframe, imu sensor)
    host.delete(host.body(iface.root_body))
    for k in list(host.keys):
        host.delete(k)
    for s in list(host.sensors):
        host.delete(s)

    for prefix, (x, y), yaw in FIGHTERS:
        child = mujoco.MjSpec.from_file(str(creature))
        frame = host.worldbody.add_frame(pos=[x, y, 0.0], quat=yaw_quat(yaw))
        frame.attach_body(child.body(iface.root_body), prefix, "")
    m = host.compile()

    # 2 x the creature, nothing else changed
    assert m.nu == 2 * single.nu, (m.nu, single.nu)
    assert m.nv == 2 * single.nv and m.nq == 2 * single.nq
    assert m.nbody == 1 + 2 * (single.nbody - 1)
    assert abs(float(np.sum(m.body_mass)) - 2 * float(np.sum(single.body_mass))) < 1e-9
    for k in iface.option:
        assert np.allclose(np.asarray(getattr(m.opt, k), dtype=float), np.asarray(iface.option[k], dtype=float)), k

    # home: each fighter at UNITE's stand keyframe, in its corner
    home = []
    for _prefix, (x, y), yaw in FIGHTERS:
        q = list(single.key_qpos[0])
        q[0], q[1] = x, y
        q[3:7] = yaw_quat(yaw)
        home += q
    host.add_key(name="home", qpos=home)

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    meshes = OUT_DIR / "meshes"
    meshes.mkdir(exist_ok=True)
    for mesh in host.meshes:
        src = creature.parent / mesh.file
        shutil.copy2(src, meshes / Path(mesh.file).name)
        mesh.file = (meshes / Path(mesh.file).name).resolve().as_posix()  # to_xml recompiles: absolute while writing
    host.meshdir = ""
    xml = host.to_xml().replace(meshes.resolve().as_posix() + "/", "meshes/")  # then relative to the staged XML
    OUT.write_text(xml, encoding="utf-8")
    check = mujoco.MjModel.from_xml_path(str(OUT.resolve()))
    assert check.nu == m.nu and check.nq == m.nq and check.nkey == 1
    print(
        f"wrote {OUT.relative_to(ROOT)}: 2 x {iface.creature}, nq {check.nq}, nu {check.nu}, "
        f"mass {float(np.sum(check.body_mass)):.3f} kg, {len(host.meshes)} meshes staged"
    )


if __name__ == "__main__":
    build()
