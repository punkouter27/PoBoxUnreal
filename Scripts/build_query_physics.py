"""Unreal Editor Python: PHYS_unitree_r1_a5_Query, the proxy's query-only Physics Asset (UNREAL-HUMANOID.md §6, R33).

    UnrealEditor-Cmd.exe PoBoxUnreal.uproject -run=pythonscript -script="<abs path>/Scripts/build_query_physics.py"
    -unattended

UE 5.8's Python has no Physics Asset factory, so the editor module's UBoxEditorLibrary.CreateQueryPhysicsAsset does it
(FPhysicsAssetUtils, then every body kinematic + QueryOnly, no constraints) and assigns it to the proxy. Used only for
traces and overlaps; MuJoCo moves the creature, never Chaos. The automation test PoBox.Render.QueryOnlyPhysicsAsset
checks it.
"""

import unreal

FOLDER = "/Game/Creatures/unitree_r1_a5"
MESH = f"{FOLDER}/SK_unitree_r1_a5_Proxy"
NAME = "PHYS_unitree_r1_a5_Query"
ASSETS = unreal.EditorAssetLibrary


def log(msg):
    unreal.log_warning(f"[build_query_physics] {msg}")  # warning level: visible on the commandlet's stdout


mesh = ASSETS.load_asset(MESH)
pa, msg = unreal.BoxEditorLibrary.create_query_physics_asset(mesh, FOLDER, NAME)
log(msg if pa else f"FAILED: {msg}")
if pa:
    ASSETS.save_loaded_asset(mesh)
    bodies, sim = unreal.BoxEditorLibrary.count_simulating_bodies(pa)
    log(f"{NAME}: {bodies} bodies, {sim} simulating -> {'PASS' if bodies and sim == 0 else 'FAIL'}")
