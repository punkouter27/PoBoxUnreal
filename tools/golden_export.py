"""Convert UNITE's golden_role_obs.npz (unitree_r1_a5) into JSON for the C++ parity test.

    uv run --no-project --python 3.12 --with mujoco==4.0.0 --with numpy python training/golden_export.py

Writes Saved/PoBox/golden_unitree_r1_a5.json (Saved/ is untracked: this is derived data, not a copy in the repo).
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import contract  # noqa: E402

OUT = contract.ROOT / "Saved" / "PoBox" / f"golden_{contract.CREATURE}.json"


def golden_path() -> Path:
    return contract.unite_dir() / "creatures" / contract.CREATURE / "golden_role_obs.npz"


def samples() -> list[dict]:
    z = np.load(golden_path())
    out = []
    for i in range(z["obs"].shape[0]):
        out.append(
            {
                "joint_pos": json.loads(str(z["joint_pos_json"][i])),
                "joint_vel": json.loads(str(z["joint_vel_json"][i])),
                "pelvis_quat": [float(v) for v in z["pelvis_quat"][i]],
                "pelvis_angvel": [float(v) for v in z["pelvis_angvel"][i]],
                "prev_action": [float(v) for v in z["prev_action"][i]],
                "command": [float(v) for v in z["command"][i]],
                "gait_phase": float(z["gait_phase"][i]),
                "obs": [float(v) for v in z["obs"][i]],
            }
        )
    return out


def main() -> int:
    contract.load_contract()  # refuses a contract that does not match the lock
    data = {
        "creature": contract.CREATURE,
        "interface_sha256_16": str(np.load(golden_path())["interface_sha256_16"][0]),
        "tolerance": 1e-5,
        "samples": samples(),
    }
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(json.dumps(data), encoding="utf-8")
    print(OUT)
    return 0


if __name__ == "__main__":
    sys.exit(main())
