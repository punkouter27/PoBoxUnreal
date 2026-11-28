"""Unreal Editor Python: M_R1_Tint, the corner colour on each R1's accent parts (head, knees). Idempotent.

    UnrealEditor-Cmd.exe PoBoxUnreal.uproject -run=pythonscript -script="<abs path>/Scripts/build_materials.py"
    -unattended

A Vector parameter "Tint" drives the base colour (plus a faint emissive, so the corner reads under the ring lights).
ABoxCreatureVisual makes a dynamic instance per fighter: red for red_, blue for blue_.
"""

import unreal

FOLDER = "/Game/Creatures/unitree_r1_a5"
NAME = "M_R1_Tint"
ASSETS = unreal.EditorAssetLibrary
MEL = unreal.MaterialEditingLibrary

path = f"{FOLDER}/{NAME}"
m = ASSETS.load_asset(path) if ASSETS.does_asset_exist(path) else None
if m is None:
    m = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        NAME, FOLDER, unreal.Material, unreal.MaterialFactoryNew()
    )
MEL.delete_all_material_expressions(m)
tint = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -600, 0)
tint.set_editor_property("parameter_name", "Tint")
tint.set_editor_property("default_value", unreal.LinearColor(1.0, 0.06, 0.04, 1.0))
MEL.connect_material_property(tint, "", unreal.MaterialProperty.MP_BASE_COLOR)
glow = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -300, 200)
glow.set_editor_property("const_b", 0.6)
MEL.connect_material_expressions(tint, "", glow, "A")
MEL.connect_material_property(glow, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
metal = MEL.create_material_expression(m, unreal.MaterialExpressionConstant, -300, 400)
metal.set_editor_property("r", 0.3)
MEL.connect_material_property(metal, "", unreal.MaterialProperty.MP_METALLIC)
rough = MEL.create_material_expression(m, unreal.MaterialExpressionConstant, -300, 500)
rough.set_editor_property("r", 0.35)
MEL.connect_material_property(rough, "", unreal.MaterialProperty.MP_ROUGHNESS)
m.set_editor_property("used_with_skeletal_mesh", True)
MEL.recompile_material(m)
ASSETS.save_loaded_asset(m)
unreal.log_warning(f"[build_materials] {NAME}: Tint parameter, used with skeletal meshes")
