"""Headless Blender: the PoBoxUnreal arena, built procedurally (no hand-placed vertices, rerunnable).

    "C:\\Program Files\\Blender Foundation\\Blender 5.3\\blender.exe" -b --factory-startup --python
    Scripts/blender/build_arena.py
    ... --python Scripts/blender/build_arena.py -- --no-render       # skip the preview render

Coordinates match MuJoCo and training/assets/ring.xml exactly: metres, Z-up, the canvas TOP is z = 0 (MuJoCo's floor
plane), the venue floor is 1.10 m below it (a real apron height), the rope lines are the physics ropes
(y or x = +-3.05 m, heights 0.40 / 0.80 / 1.30 m), the corner posts stand at (+-3.13, +-3.13). Everything here is visual
only: the physics of the ring lives in ring.xml (R16, no Chaos on anything).

Writes Art/Export/arena/SM_*.fbx (one per logical piece, textures embedded), Art/Blend/arena.blend and
Art/Export/arena_preview.png (an engine render, never a screen capture).
"""

import math
import random
import sys
from pathlib import Path

import bmesh
import bpy
from mathutils import Matrix, Vector

ROOT = Path(__file__).resolve().parents[2]
TEX = ROOT / "Art" / "Source" / "Textures"
OUT = ROOT / "Art" / "Export" / "arena"
BLEND = ROOT / "Art" / "Blend" / "arena.blend"
PREVIEW = ROOT / "Art" / "Export" / "arena_preview.png"
PROXY_BLEND = ROOT / "Art" / "Blend" / "r1_proxy.blend"

ROPE_HALF = 3.05
POST = 3.13
APRON = 3.75
FLOOR_Z = -1.10
ROPE_Z = (0.40, 0.80, 1.30)
CORNERS = {"red": (POST, POST), "blue": (-POST, -POST), "neutral_a": (-POST, POST), "neutral_b": (POST, -POST)}
rng = random.Random(7)


# ---------------------------------------------------------------- materials


def image(name):
    p = TEX / name
    return bpy.data.images.load(str(p), check_existing=True) if p.is_file() else None


def material(
    name,
    base=(0.5, 0.5, 0.5),
    metallic=0.0,
    roughness=0.5,
    color_tex=None,
    normal_tex=None,
    tint=None,
    emission=None,
    vertex_color=False,
    coat=0.0,
):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    p = nt.nodes["Principled BSDF"]
    p.inputs["Base Color"].default_value = (*base, 1.0)
    p.inputs["Metallic"].default_value = metallic
    p.inputs["Roughness"].default_value = roughness
    if "Coat Weight" in p.inputs:
        p.inputs["Coat Weight"].default_value = coat
    if color_tex and (img := image(color_tex)):
        t = nt.nodes.new("ShaderNodeTexImage")
        t.image = img
        if tint:
            mix = nt.nodes.new("ShaderNodeMix")
            mix.data_type = "RGBA"
            mix.blend_type = "MULTIPLY"
            mix.inputs["Factor"].default_value = 1.0
            nt.links.new(t.outputs["Color"], mix.inputs[6])
            mix.inputs[7].default_value = (*tint, 1.0)
            nt.links.new(mix.outputs[2], p.inputs["Base Color"])
        else:
            nt.links.new(t.outputs["Color"], p.inputs["Base Color"])
    if normal_tex and (img := image(normal_tex)):
        img.colorspace_settings.name = "Non-Color"
        t = nt.nodes.new("ShaderNodeTexImage")
        t.image = img
        nm = nt.nodes.new("ShaderNodeNormalMap")
        nt.links.new(t.outputs["Color"], nm.inputs["Color"])
        nt.links.new(nm.outputs["Normal"], p.inputs["Normal"])
    if vertex_color:
        vc = nt.nodes.new("ShaderNodeVertexColor")
        vc.layer_name = "Col"
        nt.links.new(vc.outputs["Color"], p.inputs["Base Color"])
    if emission:
        p.inputs["Emission Color"].default_value = (*emission[0], 1.0)
        p.inputs["Emission Strength"].default_value = emission[1]
    return m


def build_materials():
    return {
        "canvas": material(
            "M_Canvas",
            (0.86, 0.86, 0.84),
            roughness=0.85,
            color_tex="AmbientCG/T_CanvasFabric_Color.jpg",
            normal_tex="AmbientCG/Fabric030_Normal.jpg",
        ),
        "skirt": material(
            "M_Skirt",
            (0.05, 0.07, 0.16),
            roughness=0.7,
            color_tex="AmbientCG/T_CanvasFabric_Color.jpg",
            normal_tex="AmbientCG/Fabric030_Normal.jpg",
            tint=(0.06, 0.08, 0.2),
        ),
        "rope_red": material(
            "M_Rope_Red",
            (0.7, 0.05, 0.05),
            roughness=0.55,
            color_tex="AmbientCG/T_Rope_Color.jpg",
            normal_tex="AmbientCG/T_Rope_Normal.jpg",
            tint=(0.85, 0.08, 0.08),
        ),
        "rope_white": material(
            "M_Rope_White",
            (0.9, 0.9, 0.9),
            roughness=0.55,
            color_tex="AmbientCG/T_Rope_Color.jpg",
            normal_tex="AmbientCG/T_Rope_Normal.jpg",
            tint=(1.0, 1.0, 1.0),
        ),
        "rope_blue": material(
            "M_Rope_Blue",
            (0.05, 0.1, 0.7),
            roughness=0.55,
            color_tex="AmbientCG/T_Rope_Color.jpg",
            normal_tex="AmbientCG/T_Rope_Normal.jpg",
            tint=(0.08, 0.16, 0.85),
        ),
        "pad_red": material(
            "M_Pad_Red", (0.75, 0.04, 0.04), roughness=0.35, normal_tex="AmbientCG/T_Leather_Normal.jpg", coat=0.4
        ),
        "pad_blue": material(
            "M_Pad_Blue", (0.04, 0.12, 0.75), roughness=0.35, normal_tex="AmbientCG/T_Leather_Normal.jpg", coat=0.4
        ),
        "pad_white": material(
            "M_Pad_White", (0.9, 0.9, 0.88), roughness=0.35, normal_tex="AmbientCG/T_Leather_Normal.jpg", coat=0.4
        ),
        "steel": material("M_Steel_Black", (0.03, 0.03, 0.035), metallic=1.0, roughness=0.3),
        "alu": material("M_Truss_Alu", (0.75, 0.76, 0.78), metallic=1.0, roughness=0.25),
        "floor": material("M_Venue_Floor", (0.05, 0.05, 0.055), roughness=0.22, coat=0.3),
        "seat": material("M_Seat", (0.35, 0.03, 0.05), roughness=0.4),
        "stand": material("M_Stand_Concrete", (0.12, 0.12, 0.13), roughness=0.8),
        "crowd": material("M_Crowd", roughness=0.75, vertex_color=True),
        "table": material("M_Table_Cloth", (0.02, 0.02, 0.025), roughness=0.8),
        "screen": material("M_Screen", (0.02, 0.02, 0.03), roughness=0.2, emission=((0.25, 0.45, 1.0), 4.0)),
        "lamp": material("M_Lamp_Lens", (1.0, 0.96, 0.9), roughness=0.1, emission=((1.0, 0.95, 0.85), 30.0)),
    }


# ---------------------------------------------------------------- geometry helpers (bmesh, one object per piece)


class Piece:
    def __init__(self, name):
        self.name = name
        self.bm = bmesh.new()
        self.mats = []
        self.col = None

    def mat_index(self, m):
        if m not in self.mats:
            self.mats.append(m)
        return self.mats.index(m)

    def _finish(self, geom, m, color):
        faces = [g for g in geom if isinstance(g, bmesh.types.BMFace)]
        mi = self.mat_index(m)
        for f in faces:
            f.material_index = mi
            f.smooth = True
        if color is not None:
            if self.col is None:
                self.col = self.bm.loops.layers.float_color.new("Col")
            for f in faces:
                for loop in f.loops:
                    loop[self.col] = (*color, 1.0)
        return faces

    def box(self, lo, hi, m, color=None):
        c = [(lo[i] + hi[i]) / 2 for i in range(3)]
        s = [hi[i] - lo[i] for i in range(3)]
        r = bmesh.ops.create_cube(self.bm, size=1.0, matrix=Matrix.Translation(c) @ Matrix.Diagonal((*s, 1.0)))
        faces = self._finish(
            r["verts"][0].link_faces[:] and list({f for v in r["verts"] for f in v.link_faces}), m, color
        )
        for f in faces:
            f.smooth = False
        return faces

    def cyl(self, a, b, r, m, segs=16, color=None, cap=True):
        a, b = Vector(a), Vector(b)
        d = b - a
        rot = d.to_track_quat("Z", "Y").to_matrix().to_4x4()
        M = Matrix.Translation((a + b) / 2) @ rot
        res = bmesh.ops.create_cone(
            self.bm, cap_ends=cap, segments=segs, radius1=r, radius2=r, depth=d.length, matrix=M
        )
        return self._finish(list({f for v in res["verts"] for f in v.link_faces}), m, color)

    def sphere(self, c, r, m, segs=8, color=None):
        res = bmesh.ops.create_uvsphere(
            self.bm, u_segments=segs, v_segments=max(4, segs // 2), radius=r, matrix=Matrix.Translation(c)
        )
        return self._finish(list({f for v in res["verts"] for f in v.link_faces}), m, color)

    def object(self, uv_size=1.0):
        me = bpy.data.meshes.new(self.name)
        self.bm.to_mesh(me)
        self.bm.free()
        for m in self.mats:
            me.materials.append(m)
        ob = bpy.data.objects.new(self.name, me)
        bpy.context.scene.collection.objects.link(ob)
        bpy.context.view_layer.objects.active = ob
        bpy.ops.object.select_all(action="DESELECT")
        ob.select_set(True)
        bpy.ops.object.mode_set(mode="EDIT")
        bpy.ops.mesh.select_all(action="SELECT")
        bpy.ops.uv.cube_project(cube_size=uv_size, scale_to_bounds=False)
        bpy.ops.object.mode_set(mode="OBJECT")
        return ob


# ---------------------------------------------------------------- the pieces


def ring_platform(M):
    p = Piece("SM_Ring_Platform")
    p.box((-APRON, -APRON, -0.06), (APRON, APRON, 0.0), M["canvas"])  # canvas slab: top face is exactly z = 0
    p.box((-APRON + 0.02, -APRON + 0.02, FLOOR_Z), (APRON - 0.02, APRON - 0.02, -0.06), M["skirt"])  # skirt
    # apron edge pad (the padded lip around the canvas)
    for s in (-1, 1):
        p.cyl((-APRON, s * APRON, -0.03), (APRON, s * APRON, -0.03), 0.05, M["pad_white"], segs=12)
        p.cyl((s * APRON, -APRON, -0.03), (s * APRON, APRON, -0.03), 0.05, M["pad_white"], segs=12)
    return p.object(uv_size=0.6)


def ring_posts(M):
    p = Piece("SM_Ring_Posts")
    pad = {"red": M["pad_red"], "blue": M["pad_blue"], "neutral_a": M["pad_white"], "neutral_b": M["pad_white"]}
    for corner, (x, y) in CORNERS.items():
        p.cyl((x, y, -0.06), (x, y, 1.50), 0.08, M["steel"], segs=20)  # the post (physics: cylinder r 0.08, ring.xml)
        p.cyl((x, y, 1.50), (x, y, 1.56), 0.06, M["steel"], segs=20)
        # the corner pad: a tall leather cushion on the inside of the post, covering the turnbuckles
        ix, iy = -math.copysign(0.10, x), -math.copysign(0.10, y)
        p.cyl((x + ix, y + iy, 0.25), (x + ix, y + iy, 1.42), 0.12, pad[corner], segs=20)
        p.sphere((x + ix, y + iy, 1.42), 0.12, pad[corner], segs=16)
        p.sphere((x + ix, y + iy, 0.25), 0.12, pad[corner], segs=16)
    return p.object(uv_size=0.3)


def ring_ropes(M):
    p = Piece("SM_Ring_Ropes")
    rope_m = (M["rope_red"], M["rope_white"], M["rope_blue"])
    for k, z in enumerate(ROPE_Z):
        for s in (-1, 1):
            # exactly on the physics capsules (fromto +-3.05 at y or x = +-3.05), carried to the posts
            p.cyl((-POST, s * ROPE_HALF, z), (POST, s * ROPE_HALF, z), 0.02, rope_m[k], segs=10, cap=False)
            p.cyl((s * ROPE_HALF, -POST, z), (s * ROPE_HALF, POST, z), 0.02, rope_m[k], segs=10, cap=False)
    # rope spacer straps, two per side
    for s in (-1, 1):
        for t in (-1.0, 1.0):
            p.box((t - 0.025, s * ROPE_HALF - 0.025, 0.36), (t + 0.025, s * ROPE_HALF + 0.025, 1.34), M["pad_white"])
            p.box((s * ROPE_HALF - 0.025, t - 0.025, 0.36), (s * ROPE_HALF + 0.025, t + 0.025, 1.34), M["pad_white"])
    return p.object(uv_size=0.25)


def ring_steps(M):
    p = Piece("SM_Ring_Steps")
    for sx, sy in ((1, 1), (-1, -1)):
        for i in range(4):
            h = FLOOR_Z + (i + 1) * (-FLOOR_Z - 0.06) / 4
            d = (4 - i) * 0.32
            x0 = sx * (APRON + 0.02)
            p.box(
                (min(x0, x0 + sx * d), sy * 2.2 - 0.5, FLOOR_Z), (max(x0, x0 + sx * d), sy * 2.2 + 0.5, h), M["steel"]
            )
    return p.object()


def venue_floor(M):
    p = Piece("SM_Venue_Floor")
    p.box((-22, -22, FLOOR_Z - 0.1), (22, 22, FLOOR_Z), M["floor"])
    return p.object(uv_size=4.0)


def chair(p, x, y, yaw, m_seat, m_frame):
    c, s = math.cos(yaw), math.sin(yaw)

    def T(lx, ly):
        return (x + c * lx - s * ly, y + s * lx + c * ly)

    for lx, ly in ((-0.2, -0.2), (0.2, -0.2), (-0.2, 0.2), (0.2, 0.2)):
        a = T(lx, ly)
        p.cyl((a[0], a[1], FLOOR_Z), (a[0], a[1], FLOOR_Z + 0.45), 0.015, m_frame, segs=6, cap=False)
    a, b = T(0, 0), T(-0.22, 0)
    p.cyl((a[0], a[1], FLOOR_Z + 0.45), (a[0], a[1], FLOOR_Z + 0.49), 0.24, m_seat, segs=8)
    p.cyl((b[0], b[1], FLOOR_Z + 0.5), (b[0], b[1], FLOOR_Z + 0.9), 0.03, m_seat, segs=6)


def ringside(M):
    p = Piece("SM_Ringside")
    # judges' and press tables on three sides, chairs facing the ring
    for side in range(4):
        ang = side * math.pi / 2
        c, s = math.cos(ang), math.sin(ang)
        if side != 3:
            lo = (-2.5, APRON + 1.2, FLOOR_Z)
            hi = (2.5, APRON + 1.9, FLOOR_Z + 0.76)
            corners = [(c * x - s * y, s * x + c * y) for x, y in ((lo[0], lo[1]), (hi[0], hi[1]))]
            p.box(
                (min(corners[0][0], corners[1][0]), min(corners[0][1], corners[1][1]), FLOOR_Z),
                (max(corners[0][0], corners[1][0]), max(corners[0][1], corners[1][1]), FLOOR_Z + 0.76),
                M["table"],
            )
        for i in range(-5, 6):
            lx, ly = i * 0.55, APRON + 2.4
            chair(p, c * lx - s * ly, s * lx + c * ly, ang - math.pi / 2, M["seat"], M["steel"])
    return p.object()


SHIRTS = [
    (0.8, 0.1, 0.1),
    (0.1, 0.2, 0.7),
    (0.9, 0.9, 0.9),
    (0.05, 0.05, 0.05),
    (0.85, 0.6, 0.1),
    (0.2, 0.5, 0.25),
    (0.5, 0.15, 0.5),
    (0.3, 0.3, 0.32),
    (0.95, 0.4, 0.5),
    (0.15, 0.4, 0.6),
]
SKIN = [(0.95, 0.76, 0.62), (0.78, 0.56, 0.4), (0.55, 0.36, 0.24), (0.36, 0.23, 0.15)]


def crowd_stands(M):
    stands = Piece("SM_Crowd_Stands")
    crowd = Piece("SM_Crowd")
    rows, depth, rise, start = 14, 0.9, 0.42, 9.0
    for side in range(4):
        ang = side * math.pi / 2
        c, s = math.cos(ang), math.sin(ang)
        half = start + rows * depth  # the stands run corner to corner

        def W(lx, ly, c=c, s=s):  # bind this side's rotation
            return (c * lx - s * ly, s * lx + c * ly)

        for r in range(rows):
            y0, z0 = start + r * depth, FLOOR_Z + r * rise
            a, b = W(-half + 1.0 + r * 0.0, y0), W(half - 1.0, y0 + depth)
            stands.box(
                (min(a[0], b[0]), min(a[1], b[1]), FLOOR_Z), (max(a[0], b[0]), max(a[1], b[1]), z0 + rise), M["stand"]
            )
            n = int((2 * half - 2.0) / 0.6)
            for i in range(n):
                lx = -half + 1.3 + i * 0.6
                px, py = W(lx, y0 + 0.45)
                stands.box((px - 0.22, py - 0.2, z0 + rise), (px + 0.22, py + 0.2, z0 + rise + 0.42), M["seat"])
                if rng.random() < 0.82:  # a full house, mostly
                    shirt, skin = rng.choice(SHIRTS), rng.choice(SKIN)
                    zb = z0 + rise + 0.42
                    h = rng.uniform(0.95, 1.08)
                    crowd.cyl((px, py, zb), (px, py, zb + 0.55 * h), 0.17, M["crowd"], segs=6, color=shirt)
                    crowd.sphere((px, py, zb + 0.55 * h + 0.13), 0.11, M["crowd"], segs=6, color=skin)
    return stands.object(uv_size=2.0), crowd.object()


def truss_and_lights(M):
    p = Piece("SM_Lighting_Truss")
    z, h = 6.5, 0.4
    pts = [(-3.6, -3.6), (3.6, -3.6), (3.6, 3.6), (-3.6, 3.6)]
    for i in range(4):
        (x0, y0), (x1, y1) = pts[i], pts[(i + 1) % 4]
        for dz in (0.0, h):
            p.cyl((x0, y0, z + dz), (x1, y1, z + dz), 0.03, M["alu"], segs=8, cap=False)
        n = 12
        for k in range(n):
            t0, t1 = k / n, (k + 1) / n
            a = (x0 + (x1 - x0) * t0, y0 + (y1 - y0) * t0, z + (h if k % 2 else 0))
            b = (x0 + (x1 - x0) * t1, y0 + (y1 - y0) * t1, z + (0 if k % 2 else h))
            p.cyl(a, b, 0.012, M["alu"], segs=6, cap=False)
        # spot cans along each side, aimed at the canvas
        for t in (0.2, 0.4, 0.6, 0.8):
            x, y = x0 + (x1 - x0) * t, y0 + (y1 - y0) * t
            tgt = Vector((0, 0, 0)) - Vector((x, y, z))
            d = tgt.normalized() * 0.35
            p.cyl((x, y, z - 0.05), (x + d.x, y + d.y, z - 0.05 + d.z), 0.11, M["steel"], segs=12)
            p.cyl(
                (x + d.x, y + d.y, z - 0.05 + d.z),
                (x + d.x * 1.02, y + d.y * 1.02, z - 0.05 + d.z * 1.02),
                0.1,
                M["lamp"],
                segs=12,
            )
        # hanging cables
        p.cyl((x0, y0, z + h), (x0 * 0.6, y0 * 0.6, 14.0), 0.01, M["steel"], segs=4, cap=False)
    return p.object()


def scoreboard(M):
    p = Piece("SM_Scoreboard")
    z0, z1, w = 8.2, 10.0, 1.6
    p.box((-w, -w, z0), (w, w, z1), M["steel"])
    for s in (-1, 1):  # four screens, inset, emissive
        p.box((-w + 0.1, s * w - 0.02 * s - 0.01, z0 + 0.1), (w - 0.1, s * w + 0.01 * s, z1 - 0.1), M["screen"])
        p.box((s * w - 0.02 * s - 0.01, -w + 0.1, z0 + 0.1), (s * w + 0.01 * s, w - 0.1, z1 - 0.1), M["screen"])
    p.cyl((0, 0, z1), (0, 0, 14.0), 0.05, M["steel"], segs=8)
    return p.object()


# ---------------------------------------------------------------- export, preview


def export(ob):
    OUT.mkdir(parents=True, exist_ok=True)
    bpy.ops.object.select_all(action="DESELECT")
    ob.select_set(True)
    bpy.context.view_layer.objects.active = ob
    bpy.ops.export_scene.fbx(
        filepath=str(OUT / f"{ob.name}.fbx"),
        use_selection=True,
        object_types={"MESH"},
        apply_unit_scale=True,
        apply_scale_options="FBX_SCALE_NONE",
        global_scale=1.0,
        axis_forward="-Y",
        axis_up="Z",
        mesh_smooth_type="FACE",
        use_tspace=True,
        colors_type="SRGB",
        path_mode="COPY",
        embed_textures=True,
        bake_anim=False,
    )


def preview(parts):
    sc = bpy.context.scene
    # an R1 in the ring, from the proxy build, so the scale reads at a glance
    if PROXY_BLEND.is_file():
        with bpy.data.libraries.load(str(PROXY_BLEND)) as (src, dst):
            dst.objects = [n for n in src.objects if n in ("SK_unitree_r1_a5_Proxy", "root")]
        for o in dst.objects:
            if o is not None:
                sc.collection.objects.link(o)
    world = bpy.data.worlds.new("Venue")
    sc.world = world
    world.use_nodes = True
    hdr = image("PolyHaven/basement_boxing_ring_1k.hdr")
    if hdr:
        env = world.node_tree.nodes.new("ShaderNodeTexEnvironment")
        env.image = hdr
        bg = world.node_tree.nodes["Background"]
        world.node_tree.links.new(env.outputs["Color"], bg.inputs["Color"])
        bg.inputs["Strength"].default_value = 0.25
    # ring lights: a key area over the canvas, rim spots from the truss corners
    key = bpy.data.lights.new("Key", "AREA")
    key.energy, key.size = 6000, 5.0
    ko = bpy.data.objects.new("Key", key)
    ko.location = (0, 0, 6.2)
    sc.collection.objects.link(ko)
    for x, y in ((-3.6, -3.6), (3.6, -3.6), (3.6, 3.6), (-3.6, 3.6)):
        sp = bpy.data.lights.new("Spot", "SPOT")
        sp.energy, sp.spot_size = 2500, math.radians(45)
        so = bpy.data.objects.new("Spot", sp)
        so.location = (x, y, 6.4)
        so.rotation_euler = (Vector((0, 0, 0.5)) - Vector(so.location)).to_track_quat("-Z", "Y").to_euler()
        sc.collection.objects.link(so)
    cam = bpy.data.cameras.new("Broadcast")
    cam.lens = 28
    co = bpy.data.objects.new("Broadcast", cam)
    co.location = (9.5, -7.5, 3.4)
    co.rotation_euler = (Vector((0, 0, 0.6)) - Vector(co.location)).to_track_quat("-Z", "Y").to_euler()
    sc.collection.objects.link(co)
    sc.camera = co
    r = sc.render
    r.resolution_x, r.resolution_y, r.resolution_percentage = 1600, 900, 100
    engines = [e.identifier for e in bpy.types.RenderSettings.bl_rna.properties["engine"].enum_items]
    r.engine = (
        "BLENDER_EEVEE"
        if "BLENDER_EEVEE" in engines
        else ("BLENDER_EEVEE_NEXT" if "BLENDER_EEVEE_NEXT" in engines else "CYCLES")
    )
    if r.engine == "CYCLES":
        sc.cycles.samples = 64
    sc.view_settings.view_transform = (
        "AgX"
        if "AgX" in [v.identifier for v in sc.view_settings.bl_rna.properties["view_transform"].enum_items]
        else "Filmic"
    )
    r.filepath = str(PREVIEW)
    r.image_settings.file_format = "PNG"
    bpy.ops.render.render(write_still=True)
    print(f"[arena] preview rendered with {r.engine}: {PREVIEW}")


def main():
    argv = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.scene.unit_settings.system = "METRIC"
    M = build_materials()
    parts = [
        ring_platform(M),
        ring_posts(M),
        ring_ropes(M),
        ring_steps(M),
        venue_floor(M),
        ringside(M),
        *crowd_stands(M),
        truss_and_lights(M),
        scoreboard(M),
    ]
    total = 0
    for ob in parts:
        tris = sum(len(p.vertices) - 2 for p in ob.data.polygons)
        total += tris
        print(f"[arena] {ob.name}: {tris} triangles, materials {[m.name for m in ob.data.materials]}")
        export(ob)
    print(f"[arena] total {total} triangles, {len(parts)} FBX files in {OUT}")
    BLEND.parent.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=str(BLEND))
    if "--no-render" not in argv:
        preview(parts)


main()
