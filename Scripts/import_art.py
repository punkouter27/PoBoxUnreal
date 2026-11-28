"""Unreal Editor Python (UE 5.8): import the PoBoxUnreal art built by Scripts/blender/*. Idempotent.

    & "C:\\Program Files\\Epic Games\\UE_5.8\\Engine\\Binaries\\Win64\\UnrealEditor-Cmd.exe" PoBoxUnreal.uproject `
        -run=pythonscript -script="<abs path>\\Scripts\\import_art.py" -unattended -nosplash

Run from PowerShell, not Git Bash (Git Bash rewrites "/Game/..." arguments into Windows paths).

Imports (replacing what is there):
  Art/Export/SK_unitree_r1_a5_Proxy.fbx -> /Game/Creatures/unitree_r1_a5/SK_unitree_r1_a5_Proxy  (skeletal, no anims)
                                           + PHYS_unitree_r1_a5_Query (query-only: every body kinematic, R33)
  Art/Export/arena/SM_*.fbx             -> /Game/Project/Environments/Arena/SM_*  (static, Nanite, no collision)
  Art/Source/Textures/PolyHaven/*.hdr   -> /Game/Project/Environments/Arena/Textures  (TextureCube for the sky light)
  Art/Source/Audio/{Kenney,Real}/*.wav  -> /Game/Project/Audio/{Kenney,Real}
and replaces the FBX importer's guesses for the materials an FBX cannot describe: the crowd's vertex colours and the
emissive screen and lamp lenses.

Axes (documented in the report of the art build): the FBX files declare Blender's own system, Z-up, right-handed,
metres. With convert_scene=True and force_front_x_axis=False, Unreal's importer turns that into its Z-up left-handed
centimetres by mirroring Y and scaling by 100, which is the repo's one MuJoCo->UE conversion
(x,y,z)->(100x,-100y,100z), quaternion (w,x,y,z)->(w,-x,y,-z). The proxy-vs-MuJoCo test (<= 1 mm, <= 0.5 deg) is
what proves it on the imported asset.
"""

import os

import unreal

PROJ = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
ART = os.path.join(PROJ, "Art")
ASSETS = unreal.EditorAssetLibrary
TOOLS = unreal.AssetToolsHelpers.get_asset_tools()
MEL = unreal.MaterialEditingLibrary

CREATURE_DIR = "/Game/Creatures/unitree_r1_a5"
PROXY = "SK_unitree_r1_a5_Proxy"
PHYS = "PHYS_unitree_r1_a5_Query"
ARENA_DIR = "/Game/Project/Environments/Arena"
AUDIO_DIR = "/Game/Project/Audio"

unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous(["/Game"], True)
imported, failed = [], []


def log(msg):
    unreal.log(f"[import_art] {msg}")


def task(src, dest, name="", options=None):
    if not os.path.isfile(src):
        failed.append(f"missing source {src}")
        unreal.log_error(f"[import_art] missing source {src}")
        return []
    t = unreal.AssetImportTask()
    t.filename = src
    t.destination_path = dest
    t.destination_name = name
    t.automated = True
    t.replace_existing = True
    t.replace_existing_settings = True
    t.save = True
    if options is not None:
        t.options = options
    TOOLS.import_asset_tasks([t])
    paths = list(t.imported_object_paths)
    if not paths:
        failed.append(f"nothing imported from {src}")
        unreal.log_error(f"[import_art] nothing imported from {src}")
    for p in paths:
        imported.append(p)
    log(f"{os.path.relpath(src, PROJ)} -> {paths}")
    return paths


def fbx_ui(skeletal):
    ui = unreal.FbxImportUI()
    ui.set_editor_property("import_mesh", True)
    ui.set_editor_property("import_animations", False)
    ui.set_editor_property("import_materials", True)
    ui.set_editor_property("import_textures", True)
    ui.set_editor_property("import_as_skeletal", skeletal)
    ui.set_editor_property("automated_import_should_detect_type", False)
    ui.set_editor_property(
        "mesh_type_to_import",
        unreal.FBXImportType.FBXIT_SKELETAL_MESH if skeletal else unreal.FBXImportType.FBXIT_STATIC_MESH,
    )
    ui.set_editor_property("create_physics_asset", skeletal)
    data = ui.skeletal_mesh_import_data if skeletal else ui.static_mesh_import_data
    data.set_editor_property("convert_scene", True)
    data.set_editor_property("force_front_x_axis", False)
    data.set_editor_property("convert_scene_unit", True)
    data.set_editor_property("import_uniform_scale", 1.0)
    data.set_editor_property("normal_import_method", unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS_AND_TANGENTS)
    if skeletal:
        data.set_editor_property("import_morph_targets", False)
        data.set_editor_property("update_skeleton_reference_pose", True)
        data.set_editor_property("use_t0_as_ref_pose", False)
    else:
        data.set_editor_property("combine_meshes", True)
        data.set_editor_property("auto_generate_collision", False)  # MuJoCo owns all contact (R16): no Chaos geometry
        data.set_editor_property("generate_lightmap_u_vs", False)  # Lumen, no baked lighting
        for prop, value in (("build_nanite", True),):
            try:
                data.set_editor_property(prop, value)
            except Exception as e:  # property name moved between engine versions: log and go on
                log(f"static mesh option {prop} not set: {e}")
    return ui


# ---------------------------------------------------------------- the R1 proxy (R29) + query-only physics asset (R33)


def import_proxy():
    paths = task(os.path.join(ART, "Export", f"{PROXY}.fbx"), CREATURE_DIR, PROXY, fbx_ui(skeletal=True))
    mesh = ASSETS.load_asset(f"{CREATURE_DIR}/{PROXY}")
    if not mesh:
        return
    # UE names the generated physics asset <mesh>_PhysicsAsset: rename it to the standard name and make it query-only
    gen = next((p for p in paths if "PhysicsAsset" in p), f"{CREATURE_DIR}/{PROXY}_PhysicsAsset")
    gen = gen.split(".")[0]
    target = f"{CREATURE_DIR}/{PHYS}"
    if ASSETS.does_asset_exist(gen) and gen != target:
        if ASSETS.does_asset_exist(target):
            ASSETS.delete_asset(target)
        ASSETS.rename_asset(gen, target)
    pa = ASSETS.load_asset(target)
    if pa:
        n = 0
        for bs in pa.get_editor_property("skeletal_body_setups"):
            bs.set_editor_property("physics_type", unreal.PhysicsType.PHYS_TYPE_KINEMATIC)  # never simulated
            n += 1
        mesh.set_editor_property("physics_asset", pa)
        ASSETS.save_loaded_asset(pa)
        log(f"{PHYS}: {n} bodies, all kinematic (query only)")
    else:
        failed.append(f"{PHYS} not created")
    ASSETS.save_loaded_asset(mesh)
    skel = mesh.get_editor_property("skeleton")
    if skel:
        log(f"skeleton {skel.get_name()}")


# ---------------------------------------------------------------- the arena


def flat_material(name, base=None, emissive=None, vertex_color=False, roughness=0.6):
    path = f"{ARENA_DIR}/Materials/{name}"
    if ASSETS.does_asset_exist(path):
        ASSETS.delete_asset(path)
    m = TOOLS.create_asset(name, f"{ARENA_DIR}/Materials", unreal.Material, unreal.MaterialFactoryNew())
    if vertex_color:
        vc = MEL.create_material_expression(m, unreal.MaterialExpressionVertexColor, -400, 0)
        MEL.connect_material_property(vc, "", unreal.MaterialProperty.MP_BASE_COLOR)
    elif base:
        c = MEL.create_material_expression(m, unreal.MaterialExpressionConstant3Vector, -400, 0)
        c.set_editor_property("constant", unreal.LinearColor(*base, 1.0))
        MEL.connect_material_property(c, "", unreal.MaterialProperty.MP_BASE_COLOR)
    if emissive:
        e = MEL.create_material_expression(m, unreal.MaterialExpressionConstant3Vector, -400, 200)
        e.set_editor_property("constant", unreal.LinearColor(*[v * emissive[1] for v in emissive[0]], 1.0))
        MEL.connect_material_property(e, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    r = MEL.create_material_expression(m, unreal.MaterialExpressionConstant, -400, 400)
    r.set_editor_property("r", roughness)
    MEL.connect_material_property(r, "", unreal.MaterialProperty.MP_ROUGHNESS)
    MEL.recompile_material(m)
    ASSETS.save_loaded_asset(m)
    return m


# slot name (the Blender material) -> the Unreal material that replaces the importer's guess
OVERRIDES = {
    "M_Crowd": dict(vertex_color=True, roughness=0.75),
    "M_Screen": dict(base=(0.02, 0.02, 0.03), emissive=((0.25, 0.45, 1.0), 4.0), roughness=0.2),
    "M_Lamp_Lens": dict(base=(1.0, 0.96, 0.9), emissive=((1.0, 0.95, 0.85), 30.0), roughness=0.1),
}


def import_arena():
    folder = os.path.join(ART, "Export", "arena")
    if not os.path.isdir(folder):
        failed.append(f"missing {folder}")
        return
    made = {}
    for f in sorted(os.listdir(folder)):
        if not f.lower().endswith(".fbx"):
            continue
        name = os.path.splitext(f)[0]
        task(os.path.join(folder, f), ARENA_DIR, name, fbx_ui(skeletal=False))
        sm = ASSETS.load_asset(f"{ARENA_DIR}/{name}")
        if not sm:
            continue
        for i, slot in enumerate(sm.get_editor_property("static_materials")):
            slot_name = str(slot.get_editor_property("material_slot_name"))
            if slot_name in OVERRIDES:
                if slot_name not in made:
                    made[slot_name] = flat_material(slot_name + "_UE", **OVERRIDES[slot_name])
                sm.set_material(i, made[slot_name])
                log(f"{name} slot {slot_name} -> {made[slot_name].get_name()}")
        ASSETS.save_loaded_asset(sm)
    hdr_dir = os.path.join(ART, "Source", "Textures", "PolyHaven")
    for f in sorted(os.listdir(hdr_dir)) if os.path.isdir(hdr_dir) else []:
        if f.lower().endswith(".hdr"):
            task(os.path.join(hdr_dir, f), f"{ARENA_DIR}/Textures")


def import_audio():
    for sub in ("Kenney", "Real"):
        d = os.path.join(ART, "Source", "Audio", sub)
        if not os.path.isdir(d):
            failed.append(f"missing {d}")
            continue
        for f in sorted(os.listdir(d)):
            if f.lower().endswith(".wav"):
                task(os.path.join(d, f), f"{AUDIO_DIR}/{sub}")


import_proxy()
import_arena()
import_audio()
unreal.get_editor_subsystem(unreal.EditorAssetSubsystem).save_directory("/Game", only_if_is_dirty=True, recursive=True)
log(f"done: {len(imported)} assets imported, {len(failed)} problems")
for f in failed:
    unreal.log_error(f"[import_art] PROBLEM: {f}")
