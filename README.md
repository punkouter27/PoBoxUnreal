# PoBoxUnreal

PoBox, the physics boxing simulator, rebuilt in Unreal Engine 5.8 on UNITE. Two Unitree R1 A5 robots share a
pro boxing ring. MuJoCo 4.1.0 (through the URLab plugin) simulates them. One ONNX brain, running on NNE's ONNX Runtime
CPU backend at 50 Hz, drives both. Every brain this app runs uses the universal 131-observation / 28-action UNITE
interface, so it can move to any Po Unreal app, to PoRobotTrain and, through PoRobotTrain's deploy gate, to the
physical R1.

![The opening bell](SCREENSHOTS/261128-first-attempt/opening_bell_two_r1.png)

**Status (2026-11-28): first attempt.** The pipeline is complete and checked end to end. The best brain is
`stand_r1_gpu10b_dev`, a 10-minute GPU `stand` run (tier `dev`, **not portable**; it falls 12.7 times a minute at
nominal, against a limit of 1). Every portability gate (other apps, PoRobotTrain R1Twin, physical R1) has been exercised
and refuses it correctly. The next step is a longer training run, which needs the owner's OK
([docs/ROADMAP.md](docs/ROADMAP.md), "Status at a glance").

## Play

Open `PoBoxUnreal.uproject` in UE 5.8 (map `L_Ring`) and press Play, or run it as a game:

```powershell
& "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" PoBoxUnreal.uproject /Game/Project/Levels/L_Ring -game -windowed
```

It is a pure simulation for now: both R1s drive themselves (autopilot commands inside the loaded brain's skill
ranges; a `stand` brain is always commanded zero) and there is no robot input yet. The home overlay steps aside after
5 s. The only keys are for viewing:

| Input | Does |
|---|---|
| C | camera: automatic broadcast cuts (wide, ringside, two-shot every 6-10 s) or manual orbit (right-drag, wheel; auto again after 15 s) |
| M / P | show the Mannequin display mesh (IK Retargeter) / the R1 sim proxy |
| Tab or F1 | `/diag`: contract, brain, tier, `portable` and reasons, sim and policy rate, bind report |

**The bout** (PoBox's format): a walk-on, 3 rounds of 45 s, a stool between rounds. A fall is a knockdown and the
referee counts to ten; the R1 has no get-up skill yet, so at ten it is reset in its corner (the HUD says so). Three
knockdowns in a round is a TKO, otherwise the fewest knockdowns wins the decision. Results feed an Elo ladder (K 32, start
1000) and an 8-slot cup (PoBox seeding, BYEs), saved in `Saved/PoBox/ladder.json` and shown on the home screen. Sounds
(bell, crowd, count, punches, footsteps from MuJoCo contacts) are CC0 from PoBox.

Run against another brain with `-BoxBrain=<path to .onnx>`. A brain from another app loads only if its sidecar says
`portable: true` (R41). Otherwise `/diag` says why it was refused and the R1s hold at their defaults.

## How it fits together

```
UNITE (../PoPunkouterSoftware/docs/unite, read only)      this repo
  creatures/unitree_r1_a5/contract.json  ──pin──►  contracts.lock.json ──► tools/contract.py ──► BoxContract.gen.h
  creature.xml ──R3 mount──► data/assets/ring.xml ──► tools/fingerprint.py ──► Content/Data/ring_fingerprint.json
                             tools/duel_scene.py (red_ + blue_) ──► Saved/PoBox/mjcf ──URLab import──► L_Ring
  training-envelope.json ──► tasks/poboxunreal/env.py (2 R1s/arena, all R37) ──► ppo.py ──► eval.py ──► export.py
                                 └─► data/models/<brain>/{.onnx, .json sidecar, .training.json card, train_log.csv}
Unreal: URLab steps MuJoCo ──► UBoxController (R15 write-back, 131 obs, NNE, 10 ms delay line) ──► d->ctrl
        snapshot xpos/xquat ──► BoxConvert (one conversion) ──► SK_unitree_r1_a5_Proxy ──► RTG ──► Mannequin
```

## Check it

```powershell
powershell -ExecutionPolicy Bypass -File Scripts\verify_all.ps1 -Unreal   # every check (14)
powershell -ExecutionPolicy Bypass -File Scripts\screenshots.ps1 -Feature <name>   # engine-render screenshots
```

Rebuilding the content from scratch (once per machine, then whenever its source changes):

```powershell
powershell -File Scripts\setup_urlab.ps1                      # vendor URLab (efbc5e2 + Plugins/urlab_pobox.patch)
# Blender 5.3, headless: Scripts/blender/build_r1_proxy.py, build_arena.py  -> Art/Export
# UnrealEditor-Cmd PoBoxUnreal.uproject -run=pythonscript -script=<abs>\Scripts\<x>.py -unattended, in order:
#   import_art.py, build_retarget.py, build_ring.py (after tools/duel_scene.py)
```

Training does not happen in this repo (owner decision, 2026-12-01). Every model and behaviour is trained centrally
with UNITE. The PoBoxUnreal task (env, CPU/GPU PPO, eval, export, cloud launcher and benchmark kit) lives in
`../PoPunkouterSoftware/docs/unite/tasks/poboxunreal/`; its README says how to run it. It reads this repo by path:
`contracts.lock.json`, `world.json`, the generated header and `data/assets/`. Exported brains come back to
`data/models/<brain>/` with an `agents/registry.json` entry, or arrive through the shared brain store (R44). This app
only loads them:

```powershell
powershell -File Scripts\accept_brain.ps1 -Brain <x.onnx>   # does this app load that brain unchanged?
```

Runtime data lives in `data/`: `data/assets/` holds the ring MJCF, and `data/models/` holds the brains the registry
lists. The Python helpers the runtime and CI need are in `tools/`.

See [AGENTS.md](AGENTS.md) (rules), [docs/PRD.md](docs/PRD.md) (requirements) and
[docs/ROADMAP.md](docs/ROADMAP.md) (what comes next). Third-party content: URLab (vendored), UE5 Mannequin (Epic, engine
template content), CC0 textures, HDR and sounds from AmbientCG, Poly Haven, Kenney and Freesound via PoBox (credits in
`Art/Source`).
