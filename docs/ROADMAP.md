# PoBoxUnreal roadmap

One milestone per future session. Each has an exit check, and nothing is done until its check passes with evidence.
The first attempt (2026-11-28) delivered the pipeline: two R1s in a ring, the contract, lock and loader, the 131
builders in Python and C++, a full-envelope two-robot trainer, the export guard, the Unreal runtime with R15 write-back,
R41 refusal and `/diag`, the proxy and Mannequin render path, tests and CI. It did not deliver a good brain.

## Status at a glance (2026-11-28)

| # | Milestone | Status |
|---|---|---|
| 0 | Robot mass | **Done (best guess).** Unitree's published 29 kg, not a weighing |
| 1 | Release training | **In progress.** `stand` first; best brain falls 12.7×/min at nominal (limit 1) |
| 2 | Cross-app check | **Gates verified**, waiting for a portable brain |
| 2b | PoRobotTrain runs it | **Done** except the final no-override run, which needs a portable brain |
| 3 | Game polish | **Mostly done.** Open: steady 60 fps, ONNX Runtime's 4 allocations per call |
| 4–6 | Boxing skills, PoBox boxers, physical robot | Later (owner, 2026-11-28) |

## 0. Robot mass: DONE as a best guess (owner decision, 2026-11-28)

The owner chose the manufacturer's figure over weighing:
- **The figure:** Unitree's "Weight (With Battery) About 29kg" for the 26-DoF R1 / R1 EDU (unitree.com/R1).
- **How it was applied:**
  - UNITE regenerated `unitree_r1_a5` at 29.000 kg through `build_creatures.py` `mass_target_kg`;
  - one uniform factor (0.961852) on every body's mass and inertia, so the centre of mass is unchanged;
  - `check_creatures.py` allows only that one declared factor.
- **New hash:** `morphology_sha256` `b49bb366…`. PoBoxUnreal and PoRobotTrain are re-pinned, and pre-29 kg brains are
  legacy.
- **Still open:** PoRobotTrain's own scene twin `UnrealProject/MJCF/r1_twin.xml` is 30.15 kg, and that's
  PoRobotTrain's call. Weighing the robot remains the proof; training randomises mass by ±10% and payload −1/+3 kg.
- **Exit (met):** `contract.py --check` is OK, `fingerprint.py --check` is OK, and `check_creatures.py` is OK.

## 1. Release training: IN PROGRESS (simplest skill first)

The owner asked for very simple training first, with more behaviours added later. So the first skill is **`stand`**:
- `POBOX_SKILL=stand` gives zero velocity commands;
- the full R37 envelope still applies: pushes, 8° slopes, 3 cm roughness, weak motors, latency, sensor noise, mass and
  payload;
- the game clamps commands to the loaded brain's card ranges, so a stand brain is never asked to walk.

**Trainer:** GPU (MuJoCo Warp 4.0.0, `gpu_ppo.py` in the PoBoxUnreal task trainer, retired 2026-12-02; new
brains are trained with `../PoPunkouterSoftware/docs/unite/tools/unite_train.py`), 25–33k steps/s on this laptop. That's 5–8× the CPU env
and the cloud 8-vCPU VM. Cloud GPUs are blocked: the free trial got 0 GPUs and needs Billing → Activate full account.

**10-minute runs so far** (owner limit; nominal falls/min, the limit is 1):

| run | skill | steps | nominal falls/min | worst corner | other metrics |
|---|---|---|---|---|---|
| footwork_r1_gpu10 | footwork | 25.4M | about 55 | about 59 | joint limits about 200/min |
| stand_r1_gpu10 | stand | 14.9M | 22.5 | slope 47.4 | peak torque 1.0 at payload_hi |
| **stand_r1_gpu10b** | stand, 1,024 worlds, lr 5e-4 | 10.7M | **12.7** | slope 46.2 | torque ≤ 0.69, 0 joint limits (except slope 6.9/min), vel err 0 |
| stand_r1_gpu10c (after the divergence guards, same settings as 10b) | stand | 12.8M | 38.9 | slope 45.9 | peak torque 1.0; the guards never tripped (peak joint speed 21 rad/s) and 10b re-scores identically, so this is run-to-run noise |

| stand_r1_cloud12h (cloud CPU, 112 robots, horizon 32) | stand | 38.5M in 2.6 h | did not learn (episodes about 1.5 s throughout) | n/a | **failed**: a diverged sim gave −10¹² rewards, then NaN. Guards added 2026-11-29 (divergence = fall, reward clip ±10, non-finite updates skipped) |

The likely reason it didn't learn: the CPU trainer's 3,584-step batches are too small; the GPU trainer's batches are about 49k steps.
More learning updates per minute helped most: 4,096 worlds gave 76 PPO updates in 10 minutes, 1,024 gave more.

**Next:**
- **A longer run (owner approval for > 15 min):** about 1–2 h on the GPU.
- **A curriculum:** start on nominal and widen to the full envelope. The card records the final ranges, which must still
  contain the envelope.
- **Exit:**
  - `check_training.py card` prints `CARD OK, PORTABLE`, all 10 corners passing: ≤ 1 fall per minute, ≤ 0.25 m/s
    velocity error, peak torque ≤ 90%, and zero joint-limit hits;
  - `benchmark.steps_per_s` is present (R42);
  - `--require-portable` prints OK;
  - the registry lists the brain as `release`, `portable: true`.

## 2. Cross-app check: GATES VERIFIED (2026-11-28), waiting for a portable brain

Every gate was exercised with the real `stand_r1_gpu10_dev` brain:

| Gate | Command / run | Result |
|---|---|---|
| Foreign load, any app | `verify_policy.py <onnx> --creature unitree_r1_a5 --verify-sidecar --require-portable` | `SIDECAR REFUSED - not portable (R41): tier dev …` (correct) |
| Cross-app | `check_cross_app.py --policy <onnx>` | exit 0: loads on 6/6 creatures within the contract's action clip, correctly typed only for the R1 |
| Cross-app consumers | same | 131 builders: PoRobotTrain (Python + R1Twin C++), PoBasketball, PoRaceUnreal, PoBoxUnreal. PoSlapUnreal has none yet |
| PoRobotTrain R1Twin, no override | `-R1UniteBrain=<onnx>` | `R1Unite: policy incompatible, refused … foreign brain is not portable (R41)` (correct) |
| PoRobotTrain R1Twin, sim-only override | `-R1UniteBrain=<onnx> -R1AllowNonPortable` | runs, commands 0, with the red SIM-ONLY banner (preview only) |
| Physical R1 | `verify_policy.py … --require-robot-ready` | `REFUSED - not robot-ready (R43): tier 'dev' is not 'robot'` (correct) |

UNITE's tool fixes, made on 2026-11-28:
- `check_cross_app.py` now lists PoBoxUnreal;
- it accepts policies outside UNITE's own `runs/`;
- it checks actions against the contract's action clip (±5), not a hard-coded ±1.

**Exit:** a portable brain passes the foreign-load gate and loads in R1Twin with no override.


## 2b. PoRobotTrain runs PoBoxUnreal's footwork (owner request, 2026-11-28; started the same day)

PoRobotTrain's Unreal client (`R1Twin`) knew the 131/28 shape but drove only the head with it
(`R1SkillLibrary.cpp:133-147`). It gets a full-body UNITE brain path, built in PoRobotTrain itself (no shared code):
- the sidecar and lock refusal (R14), and R41 for foreign brains;
- the role-ordered 131 builder and the 28-action mapping;
- a sim-only, loudly labelled developer override to preview a non-portable brain, which nothing that talks to hardware
  honours.
- **Exit:**
  - R1Twin's automation tests pass: golden parity 1e-5, corrupted sidecar refused, PoBoxUnreal's smoke brain refused
    without the override and running with it, a synthetic portable foreign brain accepted, head skills unchanged;
  - after milestone 1, PoBoxUnreal's release brain loads in R1Twin with no override and walks on its commands.

## 3. Game polish (the PoBox experience)

- **Broadcast:** cameras that cut on the action, crowd lighting on the stands (the bowl is under-lit today), and the
  render passes.
- **Bout rules:** rounds of 45 s, knockdowns with a ten count, judges, a decision, the cup and the Elo ladder, ported
  from PoBox's design (not its C# code).
- **Sound:** the copied CC0 sounds (bell, crowd bed, punches) wired to events.
- **Profiling:** a frame budget of 60 fps with zero per-tick allocations, measured with Unreal Insights (R34). Today the
  proxy FBX is 29 MB of dense R1 STLs, so Nanite or decimation may be needed. The proxy's triangle count has not been
  measured.
- **Exit:** an Insights trace shows ≤ 16.6 ms frames and 0 allocations in the policy and observation path;
  engine-render screenshots before and after (`Scripts/screenshots.ps1`).

## 4. Boxing skills (app-specific, never portable)

A `boxing` skill must observe the opponent, which the 131 interface cannot carry, so it stays app-specific forever and
can never reach the robot through R43 (PRD §4). Decide the design first: a second policy layered over portable
footwork, or a task head. Get-up (R36 treats a fall as a termination) needs its own environment.
- **Exit:** a card with tier and skill kind recorded, registered as app-specific, and footwork brains unchanged.

## 5. PoBox's eight boxers (owner decision)

Matt, Zombie, Nick and the rest use 21-joint rigs with no UNITE contract (R28: reported, not invented). Each one needs
a creature, a `role_map.json` and a golden built through `tools/build_creatures.py`, then retraining.
- **Exit:** `build_creatures.py --check` and `check_creatures.py` print OK for each new creature, and each one has a
  lock entry here.

## 6. Physical robot (R43), run by the owner on PoRobotTrain with an e-stop in reach

This app never sends commands to the robot and never copies an `.onnx` onto it. Stages, in order:
1. **Close the twin gaps:**
   - mass (milestone 0);
   - contacts: the twin is `condim 6` and the real floor's friction is unmeasured;
   - no randomisation in the twin.
2. **Calibrate the twin:** run `calibrate_sim.py` until parity RMS is ≤ 2° and max ≤ 5°. `sim_calibration.yaml` gets
   `last_calibrated_at`.
3. **Train and evaluate at tier `robot`,** with the randomisation centred on the calibrated values. Use the full
   envelope around them, because the real robot drifts.
4. **Pass PoRobotTrain's deploy gate** (`deploy.json`): `policy_sha256`, `validation.passed`, `joint_map_sha256`.
5. **Staged bring-up:** `gantry`, then `low_gain`, then `supported_floor`, then `free`. `sim_real_diff` must stay
   < 5° per joint at every 20 ms tick, over at least 500 ticks, at every stage.
6. **Before `free`:** `verify_policy.py … --require-robot-ready` prints OK.

- **Exit:** the card is tier `robot` and reads `ROBOT-READY`, the gate passed, and the bring-up log shows every stage
  in order with its `sim_real_diff`.

## Known gaps carried forward

- `PHYS_unitree_r1_a5_Query` was not created: UE 5.8's Python exposes no Physics Asset factory. The proxy has collision
  off and simulates nothing, so the substance of R33 holds, but the asset itself (and its automation check) is missing.
  It needs a small editor-module C++ call (`FPhysicsAssetUtils::CreateFromSkeletalMesh`).
- Foot IK on the display mesh (cosmetic, ≤ 2 cm) is not implemented.
- The proxy FBX carries a ×100 scale on its `root` bone, from the Blender export's `FBX_SCALE_NONE`. The pose copy
  handles it, so R34 is 0.0000 mm, but re-exporting with `FBX_SCALE_ALL` would remove the special case.
- Nothing is deployed: the first attempt has no web surface, and CI runs checks only.
