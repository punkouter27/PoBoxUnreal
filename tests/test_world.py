"""R18/R37: world.json is inside the envelope and records the contact block training/assets/ring.xml compiles to."""

import json
import subprocess
import sys

import mujoco
import numpy as np
import pytest

import contract

WORLD = json.loads(contract.WORLD_PATH.read_text(encoding="utf-8"))
ASSETS = contract.ROOT / "training" / "assets"


def test_world_json_fields():
    assert WORLD["condim"] == 3 and WORLD["gravity"] == [0.0, 0.0, -9.81] and WORLD["control_dt"] == 0.02
    assert WORLD["creatures"] == [contract.CREATURE]


@pytest.mark.unite
def test_check_training_world():
    tool = contract.unite_dir() / "tools" / "check_training.py"
    p = subprocess.run([sys.executable, str(tool), "world", str(contract.WORLD_PATH)], capture_output=True, text=True)
    assert p.returncode == 0 and "WORLD INSIDE ENVELOPE" in p.stdout, p.stdout + p.stderr


@pytest.mark.unite
@pytest.mark.parametrize("scene", ["ring.xml", "train_terrain.xml"])
def test_scene_matches_contract_and_world(scene, iface):
    m = mujoco.MjModel.from_xml_path(str((ASSETS / scene).resolve()))
    o = iface.option
    for k in ("timestep", "integrator", "cone", "solver", "jacobian", "iterations", "ls_iterations", "impratio"):
        assert getattr(m.opt, k) == pytest.approx(o[k]), k
    assert m.opt.tolerance == pytest.approx(o["tolerance"])
    for k in ("gravity", "o_solref", "o_solimp", "o_friction"):
        assert np.allclose(getattr(m.opt, k), o[k]), k
    fl = mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_GEOM, "floor")
    c = WORLD["contact"]["floor"]
    assert int(m.geom_priority[fl]) == c["priority"] and int(m.geom_condim[fl]) == c["condim"] == WORLD["condim"]
    assert np.allclose(m.geom_friction[fl], c["friction"]) and np.allclose(m.geom_solref[fl], c["solref"])
    assert np.allclose(m.geom_solimp[fl], c["solimp"])
    if scene == "ring.xml":
        assert m.geom_friction[fl][0] == WORLD["floor_friction"]
        names = [mujoco.mj_id2name(m, mujoco.mjtObj.mjOBJ_GEOM, g) or "" for g in range(m.ngeom)]
        ropes = [g for g, n in enumerate(names) if n.startswith(("rope", "post"))]
        assert len(ropes) == 16
        rc = WORLD["contact"]["ropes_and_posts"]
        for g in ropes:
            assert int(m.geom_priority[g]) == rc["priority"] and int(m.geom_condim[g]) == rc["condim"]
            assert np.allclose(m.geom_friction[g], rc["friction"])


@pytest.mark.unite
def test_every_world_contact_is_condim_3():
    m = mujoco.MjModel.from_xml_path(str((ASSETS / "ring.xml").resolve()))
    d = mujoco.MjData(m)
    mujoco.mj_resetDataKeyframe(m, d, 0)
    for _ in range(50):
        mujoco.mj_step(m, d)
    assert d.ncon > 0
    root = mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_BODY, "pelvis")
    for i in range(d.ncon):
        c = d.contact[i]
        if any(m.body_rootid[m.geom_bodyid[g]] != root for g in (c.geom1, c.geom2)):
            assert c.dim == 3
