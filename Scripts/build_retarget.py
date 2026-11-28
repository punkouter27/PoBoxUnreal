"""Unreal Editor Python: the display retarget path for the R1 (UNREAL-HUMANOID.md §1, §3, §4, §8; R29-R31). Idempotent.

    UnrealEditor-Cmd.exe PoBoxUnreal.uproject -run=pythonscript -script="<abs path>/Scripts/build_retarget.py"
    -unattended

Creates under /Game/Creatures/unitree_r1_a5/:
  IKR_unitree_r1_a5_Sim             IK Rig on SK_unitree_r1_a5_Proxy, chains named after UNITE roles (§3)
  IKR_Mannequin                     IK Rig on the UE5 Mannequin (SKM_Manny_Simple), the same chain names
  RTG_unitree_r1_a5_to_Mannequin    one IK Retargeter, chains mapped by name (identical in every Po Unreal app)
The proxy's bind pose is the R1 at contract.action.default (UNITE's stand keyframe), so it is the sim retarget pose
(R31);
the Mannequin's retarget pose is auto-aligned to it. Toe chains are omitted: the R1's toe roles are masked in the
contract
(a masked role leaves its chain at the retarget pose).
"""

import unreal

FOLDER = "/Game/Creatures/unitree_r1_a5"
PROXY = f"{FOLDER}/SK_unitree_r1_a5_Proxy"
MANNY = "/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"
ASSETS = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous(["/Game"], True)

# chain -> (start, end, goal) on each side. Roles per chain from §3; MJCF bodies from
# creatures/unitree_r1_a5/role_map.json
SIM = {
    "Spine": ("waist_roll_link", "torso_link", None),
    "Head": ("head_pitch_link", "head_yaw_link", None),
    "LeftLeg": ("left_hip_pitch_link", "left_ankle_roll_link", "LeftFootGoal"),
    "RightLeg": ("right_hip_pitch_link", "right_ankle_roll_link", "RightFootGoal"),
    "LeftArm": ("left_shoulder_pitch_link", "left_elbow_link", None),
    "RightArm": ("right_shoulder_pitch_link", "right_elbow_link", None),
    "LeftHand": ("left_wrist_roll_link", "left_wrist_roll_link", None),
    "RightHand": ("right_wrist_roll_link", "right_wrist_roll_link", None),
}
MANNEQUIN = {
    "Spine": ("spine_01", "spine_05", None),
    "Head": ("neck_01", "head", None),
    "LeftLeg": ("thigh_l", "foot_l", "LeftFootGoal"),
    "RightLeg": ("thigh_r", "foot_r", "RightFootGoal"),
    "LeftArm": ("clavicle_l", "lowerarm_l", None),
    "RightArm": ("clavicle_r", "lowerarm_r", None),
    "LeftHand": ("hand_l", "hand_l", None),
    "RightHand": ("hand_r", "hand_r", None),
    "LeftToe": ("ball_l", "ball_l", None),
    "RightToe": ("ball_r", "ball_r", None),
}


def log(msg):
    unreal.log(f"[build_retarget] {msg}")


def fresh(name, cls, factory):
    # reuse the asset if it exists (create_asset over a just-deleted path returns None inside one editor session)
    path = f"{FOLDER}/{name}"
    asset = ASSETS.load_asset(path) if ASSETS.does_asset_exist(path) else tools.create_asset(name, FOLDER, cls, factory)
    if asset is None:
        raise RuntimeError(f"could not create or load {path}")
    return asset


def build_rig(name, mesh_path, chains):
    mesh = ASSETS.load_asset(mesh_path)
    if mesh is None:
        raise RuntimeError(f"{mesh_path} missing (run Scripts/import_art.py / vendor the Mannequin first)")
    rig = fresh(name, unreal.IKRigDefinition, unreal.IKRigDefinitionFactory())
    c = unreal.IKRigController.get_controller(rig)
    c.set_skeletal_mesh(mesh)
    for ch in list(c.get_retarget_chains()):  # start clean: the chain set is this script's, nothing else's
        c.remove_retarget_chain(ch.chain_name)
    for g in list(c.get_all_goals()):
        c.remove_goal(g.get_editor_property("goal_name"))
    c.set_retarget_root("pelvis")
    for chain, (start, end, goal) in chains.items():
        goal_name = ""
        if goal:
            goal_name = c.add_new_goal(goal, end)
        c.add_retarget_chain(chain, start, end, goal_name)
    ASSETS.save_loaded_asset(rig)
    log(f"{name}: {len(chains)} chains on {mesh.get_name()}")
    return rig


sim = build_rig("IKR_unitree_r1_a5_Sim", PROXY, SIM)
manny = build_rig("IKR_Mannequin", MANNY, MANNEQUIN)

rtg = fresh("RTG_unitree_r1_a5_to_Mannequin", unreal.IKRetargeter, unreal.IKRetargetFactory())
rc = unreal.IKRetargeterController.get_controller(rtg)
src, dst = unreal.RetargetSourceOrTarget.SOURCE, unreal.RetargetSourceOrTarget.TARGET
for step, fn in (
    ("default ops", lambda: rc.add_default_ops()),
    ("source rig", lambda: rc.set_ik_rig(src, sim)),
    ("target rig", lambda: rc.set_ik_rig(dst, manny)),
    ("source mesh", lambda: rc.set_preview_mesh(src, ASSETS.load_asset(PROXY))),
    ("target mesh", lambda: rc.set_preview_mesh(dst, ASSETS.load_asset(MANNY))),
    ("map chains", lambda: rc.auto_map_chains(unreal.AutoMapChainType.EXACT, True)),
    ("align target pose", lambda: rc.auto_align_all_bones(dst)),
):
    try:
        fn()
        log(f"retargeter: {step} ok")
    except (
        Exception
    ) as e:  # the 5.8 Python surface: report what did not apply, so /diag's "retargeting" flag is the truth
        log(f"retargeter: {step} FAILED: {e}")
ASSETS.save_loaded_asset(rtg)
log("done")
