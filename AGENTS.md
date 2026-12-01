# AGENTS.md — PoBoxUnreal

For UNITE model and brain work, follow the shared guidance in `../PoPunkouterSoftware/docs/unite/docs/AGENTS-SECTION.md`.

PoBox rebuilt in Unreal Engine 5.8 as a physics boxing simulator on UNITE creatures. Two Unitree R1 A5s share one ring,
simulated by MuJoCo 4.0.0 (URLab) and driven by one shared ONNX brain (NNE, ONNX Runtime CPU). First attempt: footwork
(balance and move) only; see `docs/PRD.md` and `docs/ROADMAP.md`.

## House rules

- **master only**, one CI workflow (`.github/workflows/deploy.yml`) on GitHub-hosted runners. Do not commit, push, start
  training longer than 15 minutes, or use GCP without an explicit ask from the owner.
- **Repos share no code.** UNITE is read at `../PoPunkouterSoftware/docs/unite` (never copied, never imported; its tools
  are only shelled out to). Third-party plugins are vendored: URLab via `Scripts/setup_urlab.ps1` (upstream `efbc5e2` +
  `Plugins/urlab_pobox.patch`).
- **Evidence for every claim**: `file:line`, or a command and its output. PASS / FAIL / N/A / NOT VERIFIED. Flaky is FAIL.
- **Screenshots** come from the engine render or a window-only capture, never a desktop grab. They go in `SCREENSHOTS/`.
- **Home corners** (fleet rule): title upper-left, settings gear upper-right (no sign-in, so no email corner), version
  `YYMMDD` lower-right; `/diag` is the in-game status panel (Tab / F1).
- **The physical robot**: this app never sends a command to the robot and never copies an `.onnx` onto it. A brain
  reaches the R1 only through PoRobotTrain's deploy gate (R43). The virtual and the physical R1 must match; close gaps by
  measurement (weighing, `calibrate_sim.py`, `sim_real_diff`), never by copying another model's numbers.

## Commands

```powershell
$py = @('run','--no-project','--python','3.12','--with','mujoco==4.0.0','--with','numpy','python')
uv @py training/contract.py --check      # lock + generated header (exit 1 when stale)
uv @py tools/fingerprint.py --check      # the scene numbers Unreal writes back over URLab (R15)
uv @py tools/duel_scene.py               # stage the two-R1 MJCF for URLab under Saved/
powershell -File Scripts/verify_all.ps1             # every Python-side check
powershell -File Scripts/verify_all.ps1 -Unreal     # + editor build, automation tests, the in-game self-test
powershell -File Scripts/accept_brain.ps1 -Brain <x.onnx>  # does this app load that brain unchanged? one JSON verdict line
```

---

### Cross-app agent format (applies to every policy trained from now on)

This repo is one app in a family that shares agents. The rules live in `PoPunkouterSoftware/docs/unite/RULES.md`; the
authoritative numbers live in `PoPunkouterSoftware/docs/unite/creatures/unitree_r1_a5/contract.json`. Four things decide
whether a brain can be used anywhere else, and all four are enforced, not documented:

- **One interface for every creature.** Role-ordered, not joint-ordered: **131 observations**
  (`joint_pos_rel` 28, `joint_vel` 28, `prev_action` 28, `base_ang_vel` 3, `projected_gravity` 3,
  `velocity_commands` 3, `gait_phase` 2, `role_mask` 28, `morphology_onehot` 8) and **28 actions**
  (`clip(default + a*action_scale, soft_lo, hi)`). Roles this creature lacks are zero-filled and
  PD-held at nominal. Take the numbers from the repo's contract loader, never from a literal.
- **The observation is shared data, the builder is not.** `PoPunkouterSoftware/docs/unite/tools/role_obs.py` writes
  `golden_role_obs.npz` (100 states per creature). Any runtime that builds the 131 floats — C++ twin,
  web twin, a Unity plugin — must reproduce that golden to 1e-5. Two implementations agreeing is
  evidence; one library imported from two places is not.
- **No normalisation inside the exported graph** (R9). Normalisation belongs in the runtime and is
  declared in `contract.observation.normalizer`. Shipped policies that bake it in are legacy and cannot
  be ported — only retrained.
- **Portable is earned, not assumed** (R35–R43, `docs/TRAINING-ENV.md`):
  - Train across the **real-Earth** envelope in `training-envelope.json` (v2): real floors, motors,
    sensors and latency.
  - Use the standard termination and core reward terms.
  - Write `<policy>.training.json` and `train_log.csv` beside every `.onnx`, and export with
    `--require-card`.
  - Only `release` or `robot` brains that pass every eval corner can get `portable: true`.
  - A brain from another app loads only with `--require-portable`.
  - This app's `world.json` must pass `check_training.py world`.
  - Nothing reaches a physical robot unless its card is tier `robot` and `--require-robot-ready` passes
    (calibration, `sim_real_diff` < 5°, deploy gate, staged bring-up). It always goes through
    PoRobotTrain's deploy path.
- **Unreal apps render through one pipeline** (R29–R34, `docs/UNREAL-HUMANOID.md`). MuJoCo body
  transforms go onto the sim proxy, and the IK Retargeter takes them to the UE5 Mannequin. There is no
  Chaos on the creature, the Physics Asset is query-only, and foot IK is cosmetic and capped at 2 cm.
- **Legacy is fenced, not migrated.** Existing interfaces stay runnable and are listed as `legacy` in the
  repo's registry; they are never promoted. New work targets 131/28 only.

| Thing | Path |
|---|---|
| the pinned shape + hashes | `contracts.lock.json` (re-pin with a deliberate script run, never by hand) |
| the one source of interface numbers | `training/contract.py` (Python) and the header it generates, `Source/PoBoxUnreal/BoxContract.gen.h` (C++) |
| the export gate | `training/export.py` → `verify_policy.py <onnx> --creature unitree_r1_a5 --check --write --require-card` |
| the runtime refusal | `Source/PoBoxUnreal/BoxPolicy.cpp` (sidecar + lock, R14; foreign brains must be `portable`, R41) |
| the policy inventory | `agents/registry.json` |
| the reference builder + goldens | `PoPunkouterSoftware/docs/unite/tools/role_obs.py`, `PoPunkouterSoftware/docs/unite/creatures/*/golden_role_obs.npz` |
| one env for every creature | `PoPunkouterSoftware/docs/unite/tools/role_env.py` |
| a reference trainer | `PoPunkouterSoftware/docs/unite/tools/role_ppo.py` |

Training a new policy: build observations through the contract, export a plain MLP, and let the guard run
at the end of the export. Set the strict flag only once the runtime can feed 131 observations, not before.
Never hand-write an interface constant, reorder an observation to make an old brain load, or invent a
creature contract — stop and report instead.

---

## Deliberate decisions (and why)

- **Two R1s in one scene use `MjSpec.attach` with prefixes** (`tools/duel_scene.py`), the spec-level form of the R3
  mount: an MJCF `<include>` cannot mount the same creature twice. `training/assets/ring.xml` is the literal R3 mount
  (one R1) and the source of the R15 fingerprint.
- **The opponent is not observed.** Both R1s run the same 131-only footwork brain; to each, the other is part of the
  physical world (contacts, like the envelope's pushes). That keeps every brain portable-eligible. A boxing brain that
  sees its opponent would be app-specific forever (PRD §4).
- **Host contacts win**: every ring geom is `priority 2, condim 3`, which beats the creature's `priority 1, condim 6`,
  so world contacts are inside the envelope's `condim [3]` (`world.json`). Robot-robot contacts stay the creature's own.
- **PoBox's eight boxers have no UNITE contract** (21-joint rigs). They are reported (R28), not invented.

## Reinforcement-learning training uses UNITE

Owner direction (2026-11-30): every Po RL repo ends up fully on UNITE, the framework at
`../PoPunkouterSoftware/docs/unite` (`RULES.md`). This repo is built on it already and is the reference the others
move toward, so it keeps no legacy training path: every run trains a UNITE creature against the shared interface and
real-Earth envelope, `training/contract.py --check` passes before training, and a brain is called portable only after
export, the 10-corner envelope eval and the shared brain store (`RULES.md` R40, R41, R44).
