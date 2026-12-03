# PoBoxUnreal — Product Requirements (first attempt)

Status: **approved 2026-11-28**, amended the same day (below) · UNITE `RULES.md` R1–R43 govern; where this file
and UNITE disagree, UNITE wins.

> **Amendment (owner, 2026-11-28, during the build):** "this is a pure boxing simulation. so for now have the two
> unitree r1 robots train against each other and learn basic behaviours like how to balance and move."
> - The ring holds **two R1s** (`red_`, `blue_`), in training and in Unreal. One shared `footwork` brain drives both.
> - Each robot observes only its own 131 floats: the opponent is part of the physical world (contacts, like the
>   envelope's pushes), not an input. So the brain stays 131-only and can still earn `portable` and, later, `robot`.
> - The two-creature scene is built with `MjSpec.attach` (prefixes), the spec-level form of the R3 mount, because an
>   MJCF `<include>` cannot mount the same creature twice. `data/assets/ring.xml` stays the literal R3 mount.
> - Robot-robot contacts keep the creature's own `condim 6`; `world_limits` govern world contacts, which are `condim 3`.
> - In Unreal the player steers red; blue's autopilot closes in and circles (B: both on autopilot).

## 1. Problem, users, experience

**PoBox** (Unity 6000.6.9f1, MuJoCo Unity plugin 3.15.0) is a physics boxing broadcast: eight boxers on
their own 21-joint rigs, three trained brains each (footwork, get-up, boxing), bouts with judges, a crew,
cameras, commentary, a cup and an Elo ladder. Its brains are app-specific. None of them uses the UNITE
131/28 interface, so none can leave PoBox.

**PoBoxUnreal** is that boxing simulator rebuilt in Unreal Engine 5.8, with better graphics than the
original. It is built on UNITE from the first line, so every brain it trains can be carried to every Po
Unreal app, into PoRobotTrain, and, through PoRobotTrain's deploy gate, onto the owner's physical Unitree
R1 A5.

- **Users:** the owner, as player, viewer and robot operator. Later, anyone who plays the published build.
- **Experience (first attempt):** a lit 3D boxing arena with a 6.1 m ring (PoBox's `ringHalf = 3.05`),
  posts, ropes, canvas, apron, crowd bowl and broadcast lighting. The Unitree R1 stands in the ring,
  simulated by MuJoCo and driven by an ONNX brain. The player steers its footwork with WASD or a gamepad
  and shoves it with a click. A broadcast camera follows it, and the corners show the home buttons and
  `/diag`.
- **Experience (later sessions):** two R1s, then other creatures, boxing a full PoBox bout: rounds,
  knockdowns, judges, crowd, commentary, replays, cup and ladder (§9).

## 2. Creature and contract

| Field | Value |
|---|---|
| creature id | `unitree_r1_a5` (humanoid, 26 joints, 26/28 roles; `toe_l`/`toe_r` masked) |
| contract | `PoPunkouterSoftware/docs/unite/creatures/unitree_r1_a5/contract.json` |
| `interface_sha256` | `94377ebae772ff6ce29d36bfbd90a71c86ffaba5cbc88a2639ac0bf3332650e9` (16: `94377ebae772ff6c`) |
| `morphology_sha256` | `011b3ffb8e776ff96716dac2080c6a1b7201e90cccff411d3ade03810d23992c` |
| `physics_sha256` | `7072afd507e5c21da2ac81a72a2bf7fba5bd8f3b9130ae23f14c0c9b58df9c4a` |
| physics | MuJoCo 4.1.0, `0.005 s × 4 = 0.02 s` (50 Hz), implicitfast, gravity `[0,0,-9.81]` |
| hardware | yes, the only creature that may carry `hardware`/`motor_slot` (R21). Owner app: **PoRobotTrain** |

The PoBox boxers (Matt, Zombie, Nick, …) have **no UNITE contract**: they use their own 21-joint rigs.
Under R28 they are reported here, not invented. They enter only through `tools/build_creatures.py` (one
contract, `role_map.json` and golden per body), which is an owner decision for a later session. Their GLB
meshes may later serve as display skins once rigged to the Mannequin hierarchy.

## 3. Envelope

`training-envelope.json` **v2**, hash `613d2fecdf1ddd592d493148d63ef94950a3db1e894a05d032e671e5300692ce`
(`check_training.py --envelope-hash`). Every card pins it.

## 4. Skills

| Skill | Kind | Commands (`velocity_commands`) | Target tier | Portable? | Why |
|---|---|---|---|---|---|
| `footwork` (stand, walk, turn, step back, absorb shoves) | locomotion, 131-only | vx −0.5…1.0 m/s, vy ±0.3 m/s, ωz ±1.0 rad/s; `gait_phase` drives the stride; zero command = stand | `release`, then `robot` | **yes, once earned** | uses only the 131 interface |
| `boxing` (guard, jab, hook, close distance) | combat | needs the opponent's position and pose | app-specific tier | **never** | needs senses outside the 131 (the opponent), so it cannot be portable and cannot reach the robot through R43 |
| `get_up` | recovery | — | later | open | a fall is a termination under R36, so get-up needs its own env. Decided in a later session |

The robot path (R43) is open only to `footwork`. A punching brain can never be robot-ready under v2.

## 5. World

The app `world.json` is the boxing ring, a piece of real Earth:

| Parameter | Value | Envelope `world_limits` | Result |
|---|---|---|---|
| canvas friction | 0.8 (sliding/torsional/rolling recorded as a 3-vector) | 0.4–1.2 | inside |
| `condim` | 3: the host floor and ropes carry `priority="2" condim="3"`, which beats the creature's `priority="1" condim="6"` (`creature.xml:18`) on every creature–world contact | [3] | inside |
| roughness / slope | 0 m / 0° (a flat canvas; the ring is level) | ≤ 0.03 m / ≤ 8° | inside |
| latency | 10 ms (the R1's measured DDS + Jetson figure) | ≤ 20 ms | inside |
| gravity, `control_dt` | `[0,0,-9.81]`, 0.02 s | fixed | inside |

The contact block actually used (`friction`, `solref`, `solimp`, `priority`, `condim`, `cone`) is recorded
in `world.json` (R18). Acceptance: `check_training.py world world.json` → `WORLD INSIDE ENVELOPE`.
Nothing in this app is outside the envelope.

Training still randomises across the *whole* envelope: friction 0.3–1.5, heightfield terrain to 3 cm and
8°, and everything else in R37, not just the ring.

## 6. Physical robot: open gaps and owners

**Requirement (owner, 2026-11-28): the virtual R1 and the physical R1 must match, so that a brain is
interchangeable between them.** Two consequences follow:

- **Match by measurement, not by editing the model.**
  - The virtual robot is corrected only from measurements of the robot the owner has: weighing it,
    `calibrate_sim.py` (RMS ≤ 2°, max ≤ 5°) and `sim_real_diff` (< 5° per joint at every tick, ≥ 500 ticks).
  - Corrections go into the creature's source, and UNITE regenerates the contract (new hashes, every policy
    re-gated).
  - A number copied from another model (e.g. mjlab's 28.93 kg) is never a measurement.
- **Training stays wider than the robot.**
  - Even a perfectly calibrated twin is centred on the measured values, with the full R37 randomisation
    around them, because a real robot drifts: battery sag, wear, temperature, floors.
  - "Matches" means `sim_real_diff` passes, not that the two are identical.

Until those measurements exist, no brain from this app is called robot-ready, and this app's world and
trainer use exactly the contract's body (no app-side mass or gain tweaks).

**MuJoCo pin.** MuJoCo **4.1.0** everywhere since 2026-12-02 (owner decision; UNITE contract v3). This app pins
`mujoco==4.1.0` in its own environment, and the lock check fails on any other version (R17): regenerating with
another version silently re-stamps every contract. Brains trained on older versions are legacy and must be re-gated
on 4.1.0 before they count.

| Gap | Evidence | Who closes it |
|---|---|---|
| Robot mass **unmeasured**. The twin is 30.15 kg; mjlab's `r1.xml` is 28.932 kg. The whole difference is the twin's two head links (`head_pitch_link` 0.504 + `head_yaw_link` 0.714 = 1.218 kg, from Unitree's `R1.urdf`), which mjlab's model lacks. Pelvis, waist and torso masses are identical. The real A5 has head motors (`r1_joint_map.yaml:51-52`, slots 29/30), so the twin may be the closer model. UNITE's "real A5 = 28.93 kg" is the mjlab figure, not a weighing. | Owner weighs the robot. If it differs from 30.15 kg, the creature is regenerated through `build_creatures.py` (new `morphology_sha256`). Keep the head: dropping it would remove the mapped `head_*` roles. **Training covers ±1.2 kg either way through `base_payload_kg` −1…+3 and `body_mass_scale` 0.9–1.1.** |
| `sim_calibration.yaml` never calibrated | `last_calibrated_at: null` | Owner, on PoRobotTrain with the real robot (`calibrate_sim.py`, RMS ≤ 2°, max ≤ 5°) |
| Twin contacts `condim 6` | `creature.xml:18` | For **this app**: neutralised by host-floor priority (§5). For **the twin/robot**: a UNITE regen owned by PoRobotTrain; the real floor's friction is still unmeasured (owner) |
| No randomisation in the twin | R1 README #4 | PoRobotTrain |

"PoRobotLearn" in the request is taken to mean **PoRobotTrain**, the R1's owner app and deploy gate. This
app never sends a command to the robot and never copies an ONNX onto it.

## 7. Targets

- **Play:** this PC (RTX 5070 Ti Laptop, 24 threads) at 60 fps (16.6 ms frame), with sim + policy + 131
  builder ≤ 1 ms per 50 Hz tick on the CPU (NNE ORT CPU) and zero per-tick allocations.
- **Training:** smoke/dev on this PC's CPU, ≤ 15 min, in this session. Release (≥ 10⁷ steps) later on GCP
  Spot L4 (`po-rl-training-7106`), **only after explicit approval**.

## 8. First-attempt scope (this session)

The PoRaceUnreal layout, this repo's own code, URLab vendored with its patch.

- **A. Repo:** `PoBoxUnreal.uproject` (UE 5.8; URLab, NNERuntimeORT, NNERuntimeBasicCpu, Python), a C++
  module, `contracts.lock.json` + `--check`, one contract loader each for Python and C++, and a generated
  constants header + `--check`.
- **B. Sim/obs:** an MJCF ring scene mounting the R1 with exactly the R3 snippet + host `floor`, plus
  `world.json`. A Python and a native C++ 131 builder, both reproducing `golden_role_obs.npz` to 1e-5.
- **C. Training** (not in this repo; the PoBoxUnreal task trainer was retired on 2026-12-02 and new brains are
  trained with `PoPunkouterSoftware/docs/unite/tools/unite_train.py`; the Python 131 builder went with the retired
  trainer, the C++ one stays): a vectorised env (R36), all R37 randomisation + obs noise with ranges read from the
  envelope, the ten core reward terms logged as `r_*`, PPO, `train_log.csv` + card, an eval at 10 corners,
  the benchmark kit, a ≤ 15 min smoke run, and an export with
  `verify_policy.py … --check --write --require-card`.
- **D. Unreal:** URLab loads the scene and reapplies `physics.option` + free-joint defaults (R15).
  `SK_unitree_r1_a5_Proxy` (one bone per body, carrying the R1's own meshes) gets the pose copy. A
  Mannequin display mesh is added through `IKR_unitree_r1_a5_Sim` → `RTG_unitree_r1_a5_to_Mannequin`.
  Also: one MuJoCo↔UE conversion function + round-trip test, an NNE loader with sidecar/lock refusal and
  R41 foreign refusal, 50 Hz policy, `/diag`, the home corners, and a ring/arena built in headless Blender
  (5.3) with PoBox's CC0 textures and audio brought over.
- **E.** Python + C++ tests, one `.github/workflows/deploy.yml` (GitHub-hosted), `AGENTS.md` with the
  UNITE section, `CLAUDE.md`, `README.md`, `agents/registry.json`, and engine-render screenshots in
  `SCREENSHOTS/`.

**Acceptance criteria** (each reported PASS / FAIL / NOT VERIFIED with evidence):

1. lock check and header check pass;
2. Python and C++ builders match the golden ≤ 1e-5;
3. `check_training.py world world.json` → `WORLD INSIDE ENVELOPE`;
4. a smoke run completes; `check_training.py card` → `CARD OK`; export guard passes with `--require-card`;
   the sidecar is written and reads `NOT PORTABLE` (tier `smoke`), with reasons;
5. the project builds, and the smoke brain runs on the R1 in the ring;
6. a corrupted sidecar is refused, and a foreign non-portable brain is refused;
7. the proxy matches MuJoCo ≤ 1 mm / ≤ 0.5° over 5 s;
8. conversion round trip ≤ 1e-6;
9. an engine-render screenshot is in `SCREENSHOTS/`;
10. a test fails on any `.onnx` without sidecar + card + log.

## 9. Non-goals (this session; each one is on the roadmap)

- A good brain: the smoke brain is expected to fall. A correct pipeline is the goal.
- The PoBox game loop: bouts, rounds, judges, knockdowns, referee and card walker, commentary, voices,
  replays, cup, Elo, free-for-all, menus, Android/WebGL.
- Second fighter, `boxing` and `get_up` skills.
- PoBox boxer creatures (they need UNITE contracts first, R28).
- GPU/cloud training, runs > 15 min, the GitHub repo, commits or pushes (each needs an explicit ask).
- Anything touching the physical robot.
- Porting PoBox's Unity C# code. It is read for behaviour only and nothing is translated line for line.

## 10. Risks

- **Mannequin source:** UE 5.8 ships the Mannequin in its templates. If it is not on disk, the display
  mesh step is NOT VERIFIED and reported, with the proxy (the R1's own look) shown instead.
- **IK Rig / Retargeter authoring headless:** done through the UE 5.8 Python editor API. If an asset cannot
  be produced that way, it is reported rather than faked.
- **URLab on MuJoCo 4.1.0:** the same version as PoRaceUnreal and the contract. A mismatch with the
  contract's 4.1.0 is a blocker.
