"""Unreal Editor Python: builds /Game/Project/Levels/L_Ring, the two-R1 boxing ring. Idempotent.

    UnrealEditor-Cmd.exe PoBoxUnreal.uproject -run=pythonscript -script="<abs path>/Scripts/build_ring.py" -unattended

Run from PowerShell (Git Bash rewrites "/Game/..." arguments). Needs, first:
  tools/duel_scene.py   -> Saved/PoBox/mjcf/ring_duel.xml (+ meshes), the staged MJCF (never imported from UNITE itself:
                           URLab writes converted files beside what it imports)
  Scripts/import_art.py -> the R1 proxy, the Mannequin retarget assets and the arena under /Game

What it places: AMjManager (URLab steps MuJoCo: the only physics), the imported ring Blueprint with a UBoxController
(both R1s), one ABoxCreatureVisual per fighter (the proxy is the visual), the arena art, broadcast lighting. Chaos is
off
on every primitive: nothing here collides or simulates in Unreal (R16, R33). Nothing is spawned at runtime but the
camera.
"""

import math
import os

import unreal

PROJ = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
ASSETS = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous(["/Game"], True)

MJCF = os.path.join(PROJ, "Saved", "PoBox", "mjcf", "ring_duel.xml")
LEVEL = "/Game/Project/Levels/L_Ring"
BP = "/Game/Project/Ring/ring_duel"  # URLab names the Blueprint after the XML
ARENA = "/Game/Project/Environments/Arena"
FIGHTERS = (("red_", unreal.LinearColor(0.85, 0.12, 0.10, 1.0)), ("blue_", unreal.LinearColor(0.10, 0.30, 0.90, 1.0)))


def log(msg):
    unreal.log(f"[build_ring] {msg}")


if not os.path.isfile(MJCF):
    raise FileNotFoundError(f"{MJCF}: run tools/duel_scene.py first")

les = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
eas = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
if ASSETS.does_asset_exist(LEVEL):
    les.load_level(LEVEL)
    for a in eas.get_all_level_actors():
        eas.destroy_actor(a)
    les.save_current_level()
else:
    les.new_level(LEVEL)

# the ring + both R1s, through URLab (it compiles the MJCF into an articulation Blueprint named after the XML). URLab
# cannot re-create an asset deleted earlier in the same editor session, so a reimport is two runs: POBOX_REIMPORT=1
# deletes the old Blueprint and exits; the next run imports. Without it an existing Blueprint is reused.
existing = ASSETS.load_asset(BP) if ASSETS.does_asset_exist(BP) else None
if existing is not None and (os.environ.get("POBOX_REIMPORT") == "1" or not isinstance(existing, unreal.Blueprint)):
    ASSETS.delete_asset(BP)
    unreal.get_editor_subsystem(unreal.EditorAssetSubsystem).save_directory(
        "/Game", only_if_is_dirty=True, recursive=True
    )
    log("deleted the old ring Blueprint: run again (without POBOX_REIMPORT) to import")
    raise SystemExit(0)
if existing is None:
    t = unreal.AssetImportTask()
    t.filename = MJCF
    t.destination_path = BP.rsplit("/", 1)[0]
    t.automated = True
    t.replace_existing = True
    t.save = True
    tools.import_asset_tasks([t])
    if not ASSETS.does_asset_exist(BP):
        raise RuntimeError(f"URLab imported no Blueprint at {BP} from {MJCF}: {list(t.imported_object_paths)}")
    log(f"imported {MJCF} -> {BP}")
else:
    log(f"reusing {BP} (POBOX_REIMPORT=1 to reimport)")
ring_bp = ASSETS.load_asset(BP)

sub = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
lib = unreal.SubobjectDataBlueprintFunctionLibrary
handles = sub.k2_gather_subobject_data_for_blueprint(ring_bp)
if not any(isinstance(lib.get_associated_object(lib.get_data(h)), unreal.BoxController) for h in handles):
    p = unreal.AddNewSubobjectParams(
        parent_handle=handles[0], new_class=unreal.BoxController, blueprint_context=ring_bp
    )
    _, fail = sub.add_new_subobject(p)
    log(f"added BoxController ({fail or 'ok'})")
unreal.BlueprintEditorLibrary.compile_blueprint(ring_bp)
ASSETS.save_loaded_asset(ring_bp)


def setp(obj, key, value):
    """Cosmetic settings: property names move between engine versions, so log and carry on, never fail the build."""
    try:
        obj.set_editor_property(key, value)
    except Exception as e:
        log(f"skipped {type(obj).__name__}.{key}: {e}")


def spawn(cls, label, loc=(0, 0, 0), rot=(0, 0, 0)):
    a = eas.spawn_actor_from_class(cls, unreal.Vector(*loc), unreal.Rotator(pitch=rot[0], yaw=rot[1], roll=rot[2]))
    a.set_actor_label(label)
    return a


mgr = spawn(unreal.AMjManager, "MjManager")
engine = mgr.get_component_by_class(unreal.MjPhysicsEngine)
engine.set_editor_property("is_paused", False)  # run on Play
mgr.set_editor_property("auto_create_simulate_widget", False)
spawn(ring_bp.generated_class(), "Ring")
for prefix, _color in FIGHTERS:
    v = spawn(unreal.BoxCreatureVisual, f"R1_{prefix.rstrip('_')}")
    v.set_editor_property("fighter_prefix", prefix)

# the arena art (Scripts/import_art.py): every static mesh under /Game/Project/Environments/Arena, at the origin
# (Blender built it with the canvas top at z = 0, the MuJoCo floor)
n_art = 0
for path in ASSETS.list_assets(ARENA, recursive=True, include_folder=False):
    asset = ASSETS.load_asset(path)
    if isinstance(asset, unreal.StaticMesh):
        a = spawn(unreal.StaticMeshActor, f"Arena_{asset.get_name()}")
        a.static_mesh_component.set_static_mesh(asset)
        if not any(k in asset.get_name() for k in ("Ring_", "Steps")):  # far venue pieces: no shadow passes
            setp(a.static_mesh_component, "cast_shadow", False)
        n_art += 1
log(f"placed {n_art} arena meshes" if n_art else "no arena meshes yet (run Scripts/import_art.py)")


# broadcast lighting: dark venue, hard key lights over the canvas, soft fill, haze
for i, (x, y) in enumerate(((350, 350), (-350, 350), (-350, -350), (350, -350))):
    s = spawn(unreal.SpotLight, f"RingSpot{i}", loc=(x, y, 900), rot=(-72, 225 - 90 * i, 0))
    c = s.get_component_by_class(unreal.SpotLightComponent)
    setp(c, "intensity", 40000.0)
    setp(c, "outer_cone_angle", 34.0)
    setp(c, "inner_cone_angle", 18.0)
    setp(c, "attenuation_radius", 2600.0)
    setp(c, "light_color", unreal.Color(255, 244, 228, 255))
    setp(c, "cast_shadows", i % 2 == 0)  # two diagonal keys cast the fighters' shadows; four would double the cost
top = spawn(unreal.RectLight, "RingTop", loc=(0, 0, 780), rot=(-90, 0, 0))
rc = top.get_component_by_class(unreal.RectLightComponent)
setp(rc, "cast_shadows", False)
setp(rc, "intensity", 20.0)
setp(rc, "source_width", 700.0)
setp(rc, "source_height", 700.0)
setp(rc, "attenuation_radius", 2000.0)
# the stands (Blender: rows from 9 m out, rising from the venue floor at -1.1 m): soft warm rect lights from the truss
# line, aimed down and out at each side's middle rows, much dimmer than the ring so the canvas stays the brightest
for i in range(4):
    yaw = 90.0 * i
    rad = math.radians(yaw)
    pos = (650.0 * math.cos(rad), 650.0 * math.sin(rad), 950.0)
    lamp = spawn(unreal.RectLight, f"StandsFill{i}", loc=pos, rot=(-38, yaw, 0))
    lc = lamp.get_component_by_class(unreal.RectLightComponent)
    setp(lc, "intensity", 14.0)
    setp(lc, "source_width", 2400.0)
    setp(lc, "source_height", 600.0)
    setp(lc, "attenuation_radius", 3200.0)
    setp(lc, "barn_door_angle", 60.0)
    setp(lc, "light_color", unreal.Color(255, 226, 196, 255))
    setp(lc, "cast_shadows", False)
sky = spawn(unreal.SkyLight, "VenueFill")
skc = sky.get_component_by_class(unreal.SkyLightComponent)
setp(skc, "intensity", 1.2)
hdr = (
    ASSETS.load_asset(f"{ARENA}/Textures/basement_boxing_ring_1k")
    if ASSETS.does_asset_exist(f"{ARENA}/Textures/basement_boxing_ring_1k")
    else None
)
if hdr:  # PolyHaven CC0 boxing-gym HDR (from PoBox): realistic ambient on the crowd and the ring
    setp(skc, "source_type", unreal.SkyLightSourceType.SLS_SPECIFIED_CUBEMAP)
    setp(skc, "cubemap", hdr)
fog = spawn(unreal.ExponentialHeightFog, "Haze", loc=(0, 0, -100))
fc = fog.get_component_by_class(unreal.ExponentialHeightFogComponent)
setp(fc, "fog_density", 0.012)
setp(fc, "volumetric_fog", True)
pp = spawn(unreal.PostProcessVolume, "Grade")
setp(pp, "unbound", True)
st = pp.get_editor_property("settings")
for k, v in (
    # auto exposure stays on (the venue lights are real-world bright); only the look is graded
    ("override_auto_exposure_bias", True),
    ("auto_exposure_bias", -0.5),
    ("override_bloom_intensity", True),
    ("bloom_intensity", 0.35),
    ("override_vignette_intensity", True),
    ("vignette_intensity", 0.45),
    ("override_film_grain_intensity", True),
    ("film_grain_intensity", 0.08),
):
    try:
        st.set_editor_property(k, v)
    except Exception as e:  # property names move between engine versions: log, never fail the build on a grade
        log(f"post process {k}: {e}")
setp(pp, "settings", st)

n = 0
for a in eas.get_all_level_actors():
    for c in a.get_components_by_class(unreal.PrimitiveComponent):
        c.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
        c.set_simulate_physics(False)
        n += 1
log(f"Chaos off on {n} primitive components")

ws = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world().get_world_settings()
ws.set_editor_property("default_game_mode", unreal.BoxGameMode)
les.save_current_level()
unreal.get_editor_subsystem(unreal.EditorAssetSubsystem).save_directory("/Game", only_if_is_dirty=True, recursive=True)
log("done")
