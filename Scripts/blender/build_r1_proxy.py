"""Headless Blender: build SK_unitree_r1_a5_Proxy (UNREAL-HUMANOID.md §1, R29/R31) from Art/Export/r1_proxy_rig.json.

    "C:\\Program Files\\Blender Foundation\\Blender 5.3\\blender.exe" -b --factory-startup --python
    Scripts/blender/build_r1_proxy.py

Rig: one bone per MJCF body of the creature (27), same names and parent chain, "pelvis" is the top bone. The armature
OBJECT is named "root": Blender's FBX exporter writes it as the parent node of the bones and Unreal imports that node as
the skeleton's root bone, so the Unreal skeleton is root (= MuJoCo world / actor origin) -> pelvis -> ... (28 bones).
Every bone's rest frame is its body frame at keyframe "home" (contract.action.default), so the sim retarget pose is the
bind pose (R31). Each visual STL is placed exactly as MuJoCo places it (geom frame * inverse mesh recentring) and
skinned
100 % to its body's bone: the proxy is an exact, rigid copy, with no IK and no blending.

Writes Art/Export/SK_unitree_r1_a5_Proxy.fbx and Art/Blend/r1_proxy.blend, and prints the verification:
max bone position/rotation error vs the dumped MuJoCo frames, and max mesh AABB error vs MuJoCo's compiled vertices.
"""

import json
import math
import sys
from pathlib import Path

import bpy
from mathutils import Matrix, Quaternion, Vector

ROOT = Path(__file__).resolve().parents[2]
RIG = ROOT / "Art" / "Export" / "r1_proxy_rig.json"
FBX = ROOT / "Art" / "Export" / "SK_unitree_r1_a5_Proxy.fbx"
BLEND = ROOT / "Art" / "Blend" / "r1_proxy.blend"
BONE_LEN = 0.05  # metres; cosmetic in Blender, the frame is what matters

# R1 look: brushed dark aluminium shells, matte black joints/actuators, a warm accent on knees and the head visor.
JOINT_PARTS = ("hip_roll", "hip_yaw", "ankle_pitch", "ankle_constraint", "shoulder_roll", "wrist", "waist_roll", "imu")
ACCENT_PARTS = ("knee", "head_yaw")


def mat(name, base, metallic, roughness, coat=0.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    p = m.node_tree.nodes["Principled BSDF"]
    p.inputs["Base Color"].default_value = (*base, 1.0)
    p.inputs["Metallic"].default_value = metallic
    p.inputs["Roughness"].default_value = roughness
    if "Coat Weight" in p.inputs:
        p.inputs["Coat Weight"].default_value = coat
    if "Anisotropic" in p.inputs:
        p.inputs["Anisotropic"].default_value = 0.5 if metallic > 0.5 else 0.0
    return m


def mj_frame(pos, quat):
    return Matrix.Translation(Vector(pos)) @ Quaternion(quat).to_matrix().to_4x4()


def main():
    rig = json.loads(RIG.read_text())
    bpy.ops.wm.read_factory_settings(use_empty=True)
    sc = bpy.context.scene
    sc.unit_settings.system = "METRIC"
    sc.unit_settings.scale_length = 1.0

    mats = {
        "body": mat("M_R1_Body", (0.16, 0.17, 0.19), 1.0, 0.32, coat=0.2),
        "joint": mat("M_R1_Joint", (0.025, 0.025, 0.028), 0.0, 0.62),
        "accent": mat("M_R1_Accent", (0.95, 0.42, 0.06), 0.1, 0.38, coat=0.6),
    }

    # --- armature
    arm_data = bpy.data.armatures.new("R1_Proxy_Skeleton")
    arm = bpy.data.objects.new("root", arm_data)
    sc.collection.objects.link(arm)
    bpy.context.view_layer.objects.active = arm
    bpy.ops.object.mode_set(mode="EDIT")
    frames = {}
    for b in rig["bodies"]:
        eb = arm_data.edit_bones.new(b["name"])
        eb.head, eb.tail = (0, 0, 0), (0, BONE_LEN, 0)
        M = mj_frame(b["xpos"], b["xquat"])
        eb.matrix = M  # bone axes = body axes (Blender's bone Y = body Y), head = body origin
        eb.length = BONE_LEN
        frames[b["name"]] = M
        if b["parent"]:
            eb.parent = arm_data.edit_bones[b["parent"]]
        eb.use_connect = False
        eb.use_deform = True
    bpy.ops.object.mode_set(mode="OBJECT")

    # --- meshes, placed as MuJoCo places them, rigidly skinned
    parts = []
    aabb_err = 0.0
    for g in rig["geoms"]:
        before = set(bpy.data.objects)
        bpy.ops.wm.stl_import(filepath=g["file"])
        ob = next(o for o in bpy.data.objects if o not in before)
        ob.name = g["mesh"]
        # compiled vertex v' = R(mesh_quat)^T (s*v - mesh_pos); world = G * v'
        G = mj_frame(g["xpos"], g["xquat"])
        Tm = mj_frame(g["mesh_pos"], g["mesh_quat"])
        S = Matrix.Diagonal((*g["scale"], 1.0))
        ob.data.transform(G @ Tm.inverted() @ S)
        ob.matrix_world = Matrix.Identity(4)
        lo = [min(v.co[i] for v in ob.data.vertices) for i in range(3)]
        hi = [max(v.co[i] for v in ob.data.vertices) for i in range(3)]
        aabb_err = max(aabb_err, *(abs(a - b) for a, b in zip(lo + hi, g["world_aabb"][0] + g["world_aabb"][1])))
        kind = (
            "accent"
            if any(k in g["mesh"] for k in ACCENT_PARTS)
            else "joint"
            if any(k in g["mesh"] for k in JOINT_PARTS)
            or g["rgba"][:3] != [0.7921599745750427, 0.8196099996566772, 0.9333299994468689]
            else "body"
        )
        ob.data.materials.clear()
        ob.data.materials.append(mats[kind])
        for p in ob.data.polygons:
            p.use_smooth = True
        vg = ob.vertex_groups.new(name=g["body"])
        vg.add(range(len(ob.data.vertices)), 1.0, "REPLACE")
        parts.append(ob)

    # one skinned mesh object, auto-smooth-ish via sharp edges kept by STL normals
    bpy.ops.object.select_all(action="DESELECT")
    for ob in parts:
        ob.select_set(True)
    bpy.context.view_layer.objects.active = parts[0]
    bpy.ops.object.join()
    body = bpy.context.view_layer.objects.active
    body.name = "SK_unitree_r1_a5_Proxy"
    body.data.name = "SK_unitree_r1_a5_Proxy"
    bpy.ops.object.shade_smooth_by_angle(angle=math.radians(35))
    # UVs: a box projection is enough for tiling brushed-metal detail in Unreal
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.uv.cube_project(cube_size=0.25)
    bpy.ops.object.mode_set(mode="OBJECT")
    body.parent = arm
    mod = body.modifiers.new("Armature", "ARMATURE")
    mod.object = arm

    # --- verification: bone rest frames vs MuJoCo
    pos_err = rot_err = 0.0
    for b in rig["bodies"]:
        M = arm.matrix_world @ arm_data.bones[b["name"]].matrix_local
        pos_err = max(pos_err, (M.to_translation() - Vector(b["xpos"])).length)
        q = M.to_quaternion()
        rot_err = max(rot_err, math.degrees(q.rotation_difference(Quaternion(b["xquat"])).angle))
    tris = sum(len(p.vertices) - 2 for p in body.data.polygons)
    print(f"[r1_proxy] bones {len(arm_data.bones)} (+ armature node 'root' -> Unreal root bone)")
    print(f"[r1_proxy] max bone error vs MuJoCo: position {pos_err * 1000:.6f} mm, rotation {rot_err:.6f} deg")
    print(f"[r1_proxy] max mesh AABB error vs MuJoCo compiled vertices: {aabb_err * 1000:.6f} mm")
    print(f"[r1_proxy] triangles {tris}, materials {[m.name for m in body.data.materials]}")

    # --- export
    BLEND.parent.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=str(BLEND))
    bpy.ops.object.select_all(action="DESELECT")
    arm.select_set(True)
    body.select_set(True)
    bpy.ops.export_scene.fbx(
        filepath=str(FBX),
        use_selection=True,
        object_types={"ARMATURE", "MESH"},
        apply_unit_scale=True,
        apply_scale_options="FBX_SCALE_NONE",
        global_scale=1.0,
        axis_forward="-Y",  # with axis_up Z: no axis conversion at all; the FBX declares Blender's own Z-up system
        axis_up="Z",
        bake_space_transform=False,
        use_mesh_modifiers=False,  # the armature modifier stays a skin, not a baked pose
        mesh_smooth_type="FACE",
        use_tspace=True,
        add_leaf_bones=False,
        primary_bone_axis="Y",  # Blender's own bone axes: bone frames are written as the body frames, uncorrected
        secondary_bone_axis="X",
        use_armature_deform_only=True,
        armature_nodetype="NULL",
        bake_anim=False,
        path_mode="STRIP",
    )
    print(f"[r1_proxy] wrote {FBX} and {BLEND}")
    if pos_err > 1e-6 or rot_err > 1e-4 or aabb_err > 1e-5:
        print("[r1_proxy] FAIL: proxy does not match MuJoCo")
        sys.exit(1)


main()
