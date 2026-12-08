# AGENTS_REFERENCE.md — PoBoxUnreal

Full operational and UNITE reference for `PoBoxUnreal` (linked from [AGENTS.md](../AGENTS.md)).
For shared UNITE guidance, see `../PoPunkouterSoftware/docs/unite/docs/AGENTS-SECTION.md` and `../PoPunkouterSoftware/docs/unite/RULES.md`.

PoBox rebuilt in Unreal Engine 5.8 as a physics boxing simulator on UNITE creatures. Two Unitree R1 A5s share one ring,
simulated by MuJoCo 4.1.0 (URLab) and driven by one shared ONNX brain (NNE, ONNX Runtime CPU). First attempt: footwork
(balance and move) only; see `docs/PRD.md` and `docs/ROADMAP.md`.

## All training starts and ends in PoPunkouterSoftware (owner rule 2026-12-03)

- Every training run, for every creature and app, starts and ends in PoPunkouterSoftware. Start it from the site's
  training wizard (`/global/training`, Step 3) or from PoPunkouterSoftware's own tools, which register the run with the
  site. A run the site does not list does not count.
- The PoPunkouterSoftware site is the owner's one place to review every model and trained behaviour: training status
  (Step 4), finished behaviours and their evaluation (Step 5), export (Step 6).
- This repo never trains. It only receives finished brains (the brain store, or Step 6 export) and loads them; it
  never retrains, edits or promotes one. Need a new or better behaviour? Train it in PoPunkouterSoftware.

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
$py = @('run','--no-project','--python','3.12','--with','mujoco==4.1.0','--with','numpy','python')
uv @py tools/contract.py --check         # lock + generated header (exit 1 when stale)
uv @py tools/golden_export.py            # UNITE's golden_role_obs.npz -> Saved/PoBox JSON for the C++ parity test
uv @py tools/policy_guard.py             # every .onnx has sidecar, card, log and a registry entry
uv @py tools/fingerprint.py --check      # the scene numbers Unreal writes back over URLab (R15)
uv @py tools/duel_scene.py               # stage the two-R1 MJCF for URLab under Saved/
powershell -File Scripts/verify_all.ps1             # every Python-side check
powershell -File Scripts/verify_all.ps1 -Unreal     # + editor build, automation tests, the in-game self-test
powershell -File Scripts/accept_brain.ps1 -Brain <x.onnx>  # does this app load that brain unchanged? one JSON verdict line
```

## Cross-app agent format (applies to every policy trained from now on)

This repo is one app in a family that shares agents. The rules live in `PoPunkouterSoftware/docs/unite/RULES.md`; the
authoritative numbers live in `PoPunkouterSoftware/docs/unite/creatures/<id>/contract.json`. Four things decide
whether a brain can be used anywhere else, and all four are enforced, not documented:

- **One interface per creature archetype.** Role-ordered, not joint-ordered: humanoids use **131 observations / 28 actions**
  (`joint_pos_rel` 28, `joint_vel` 28, `prev_action` 28, `base_ang_vel` 3, `projected_gravity` 3,
  `velocity_commands` 3, `gait_phase` 2, `role_mask` 28, `morphology_desc` 8; `clip(default + a*action_scale, soft_lo, hi)`);
  worms/quadrupeds use **67 observations / 12 actions**. Roles a creature lacks are zero-filled and PD-held at nominal.
  Take the numbers from the repo's contract loader, never from a literal.
- **The observation is shared data, the builder is not.** `PoPunkouterSoftware/docs/unite/tools/role_obs.py` writes
  `golden_role_obs.npz` (100 states per creature). Any runtime that builds observations must reproduce that golden to
  1e-5. Two implementations agreeing is evidence; one library imported from two places is not.
- **No normalisation inside the exported graph** (R9). Normalisation belongs in the runtime and is declared in
  `contract.observation.normalizer`. Shipped policies that bake it in are legacy and cannot be ported — only retrained.
- **Portable is earned, not assumed** (R35–R43, `docs/TRAINING-ENV.md`):
  - Train across the **real-Earth** envelope in `training-envelope.json` (v3): real floors, motors, sensors and latency.
  - Use the standard termination and core reward terms.
  - Write `<policy>.training.json` and `train_log.csv` beside every `.onnx`, and export with `--require-card`.
  - Only `release` or `robot` brains that pass every eval corner can get `portable: true`.
  - A brain from another app loads only with `--require-portable`.
  - This app's `world.json` must pass `check_training.py world`.
  - Nothing reaches a physical robot unless its card is tier `robot` and `--require-robot-ready` passes
    (calibration, `sim_real_diff` < 5°, deploy gate, staged bring-up). It always goes through PoRobotTrain's deploy path.
- **Unreal apps render through one pipeline** (R29–R34, `docs/UNREAL-HUMANOID.md`). MuJoCo body transforms go onto the
  sim proxy, and the IK Retargeter takes them to the UE5 Mannequin. There is no Chaos on the creature, the Physics Asset
  is query-only, and foot IK is cosmetic and capped at 2 cm.
- **Legacy is fenced, not migrated.** Existing interfaces stay runnable and are listed as `legacy` in the repo's
  registry; they are never promoted.

| Thing | Path |
|---|---|
| the pinned shape + hashes | `contracts.lock.json` (re-pin with a deliberate script run, never by hand) |
| the one source of interface numbers | `tools/contract.py` (Python), `Source/PoBoxUnreal/BoxContract.gen.h`, `Source/PoBoxUnreal/Unite/worm3.gen.h` (C++) |
| the export gate | `PoPunkouterSoftware/docs/unite/tools/unite_train.py` export → `verify_policy.py <onnx> --creature <id> --check --write --require-card` |
| the runtime data | `data/assets/` (`ring.xml`, `ring_worm.xml`) and `unite/brains/<brain>/` (UNITE brain packages, listed in `agents/registry.json`) |
| the runtime refusal | `Source/PoBoxUnreal/BoxPolicy.cpp`, `Source/PoBoxUnreal/BoxWormActor.cpp` (sidecar + lock, R14; foreign brains must be `portable`, R41) |
| the policy inventory | `agents/registry.json` |
| the reference builder + goldens | `PoPunkouterSoftware/docs/unite/tools/role_obs.py`, `PoPunkouterSoftware/docs/unite/creatures/*/golden_role_obs.npz` |
| one env for every creature | `PoPunkouterSoftware/docs/unite/tools/role_env.py` |
| a reference trainer | `PoPunkouterSoftware/docs/unite/tools/role_ppo.py` |

Training a new policy happens in PoPunkouterSoftware with `docs/unite/tools/unite_train.py`, never here (the PoBoxUnreal
task trainer was retired on 2026-12-02). Never hand-write an interface constant, reorder an observation to make an old
brain load, or invent a creature contract — stop and report instead.

## Deliberate decisions (and why)

- **Two R1s in one scene use `MjSpec.attach` with prefixes** (`tools/duel_scene.py`), the spec-level form of the R3
  mount: an MJCF `<include>` cannot mount the same creature twice. `data/assets/ring.xml` is the literal R3 mount
  (one R1) and the source of the R15 fingerprint.
- **The opponent is not observed.** Both R1s run the same 131-only footwork brain; to each, the other is part of the
  physical world (contacts, like the envelope's pushes). That keeps every brain portable-eligible. A boxing brain that
  sees its opponent would be app-specific forever (PRD §4).
- **Host contacts win**: every ring geom is `priority 2, condim 3`, which beats the creature's `priority 1, condim 6`,
  so world contacts are inside the envelope's `condim [3]` (`world.json`). Robot-robot contacts stay the creature's own.
- **PoBox's eight boxers have no UNITE contract** (21-joint rigs). They are reported (R28), not invented.

## Models and behaviours come from UNITE in PoPunkouterSoftware

Owner rule (2026-12-01). This is an Unreal app, so its models and behaviours use the UNITE framework. UNITE is used
only by the Unreal apps and by PoRobotTrain, which runs the same brains on the virtual and the real Unitree R1. Every
other Po app does not use it.

- **Training happens in PoPunkouterSoftware, not here.** The models (`docs/unite/creatures/<creature>/`) and behaviours
  (plain-MLP ONNX + sidecar + training card) are trained centrally with UNITE in `../PoPunkouterSoftware/docs/unite`
  (`tools/unite_train.py`, `tools/unite_eval.py`; tracked on `/global/training`).
- **This app loads finished brains.** Take them from the shared brain store (`tools/brains.py`, R44) or Step 6 export
  into `unite/brains/<brain>/` (R52), with `--verify-sidecar --require-portable`, refusing any mismatched contract,
  interface or physics hash. Never retrain or re-export a brain here.
- **No `training/` folder here.** Runtime assets live in `data/assets/`, UNITE brains in `unite/brains/<brain>/`
  (listed in `agents/registry.json`), and runtime helpers/checks in `tools/`.
- **Run UNITE from the deployed copy (owner, 2026-12-08).** A Complete model and brain are physically deployed into
  this repo by PoPunkouterSoftware Step 6 (`unite/models/<id>/`, `unite/brains/<brain>/`) and run from there, never from
  `../PoPunkouterSoftware`; never hand-edit the copies (UNITE R26/R27). Repos share no code.
- **No contract, no training.** If a creature has no contract in `docs/unite/creatures/`, stop and report it (R28).
  Known gap: PoBox's eight boxers (21-joint rigs) have no UNITE contract.
- **Legacy brains** already shipped stay runnable and fenced as `legacy`; never migrate or promote them.
