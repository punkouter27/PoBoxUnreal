"""Unreal Editor Python: LODs for SK_unitree_r1_a5_Proxy (UNREAL-HUMANOID.md §2 "LODs authored"). Idempotent.

    UnrealEditor-Cmd.exe PoBoxUnreal.uproject -run=pythonscript -script="<abs path>/Scripts/build_proxy_lods.py"
    -unattended

The proxy carries Unitree's own visual STLs, ~350k triangles per R1, drawn once per pass (base, depth, every shadow
caster). LOD0 stays exact (close-ups); the engine's skeletal reduction makes LOD1 and LOD2 for broadcast distances
(the reduction's default screen sizes).
Every LOD keeps every bone, so the pose copy (and R34's proxy-vs-MuJoCo check) is unchanged: only triangles go.
"""

import unreal

MESH = "/Game/Creatures/unitree_r1_a5/SK_unitree_r1_a5_Proxy"
ASSETS = unreal.EditorAssetLibrary


def log(msg):
    unreal.log_warning(f"[build_proxy_lods] {msg}")


mesh = ASSETS.load_asset(MESH)
sub = unreal.get_editor_subsystem(unreal.SkeletalMeshEditorSubsystem)
before = [sub.get_num_verts(mesh, i) for i in range(sub.get_lod_count(mesh))]
ok = sub.regenerate_lod(mesh, 3, True, False)
after = [sub.get_num_verts(mesh, i) for i in range(sub.get_lod_count(mesh))]
log(f"regenerate_lod -> {ok}; vertices per LOD before {before}, after {after}")
if ok and len(after) >= 3:
    ASSETS.save_loaded_asset(mesh)  # the reduction's default screen sizes switch LODs by on-screen size
    log(f"saved {len(after)} LODs")
