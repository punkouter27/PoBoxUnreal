# AGENTS.md — PoBoxUnreal

Physics boxing simulator in Unreal Engine 5.8 using UNITE creatures (MuJoCo 4.1.0 via URLab, NNE ONNX Runtime CPU).
See [docs/AGENTS_REFERENCE.md](docs/AGENTS_REFERENCE.md) for full commands, contract tables, and decisions; see
[docs/PRD.md](docs/PRD.md), [docs/ROADMAP.md](docs/ROADMAP.md), and
`../PoPunkouterSoftware/docs/unite/docs/AGENTS-SECTION.md` for shared UNITE rules.

## Non-negotiable rules

- **No local training.** Every model and brain is trained in `PoPunkouterSoftware` (`/global/training` or
  `docs/unite/tools/unite_train.py`) and delivered to `unite/brains/<brain>/` (listed in `agents/registry.json`).
  Never retrain, re-export, or hand-patch a brain here.
- **No shared code across repos.** Read UNITE data at `../PoPunkouterSoftware/docs/unite` by path (never copy or import).
  Pin hashes in `contracts.lock.json`; generate headers via `tools/contract.py` or `adopt_creature.py`.
- **Strict UNITE compliance.** Plain-MLP ONNX (no graph normalization), role-ordered contract interface (131/28 humanoid,
  67/12 worm), valid sidecar + training card + `train_log.csv`. Runtime refuses mismatched hashes or non-portable foreign
  brains (R14/R41). Grandfathered `legacy` brains stay fenced, never migrated. If a creature has no contract (e.g. PoBox's
  eight 21-joint boxers), stop and report it (R28).
- **Git & safety.** `master` only, single CI workflow (`.github/workflows/deploy.yml`). Never commit, push, use GCP, or
  touch the physical R1 without explicit owner approval. Screenshots use engine renders in `SCREENSHOTS/`.

## Quick verification

```powershell
powershell -ExecutionPolicy Bypass -File Scripts\verify_all.ps1          # Python, lint, lock, card, sidecar, pytest
powershell -ExecutionPolicy Bypass -File Scripts\verify_all.ps1 -Unreal  # + UE 5.8 build, automation tests, self-test
powershell -File Scripts\accept_brain.ps1 -Brain <x.onnx>                # acceptance verdict JSON
```
