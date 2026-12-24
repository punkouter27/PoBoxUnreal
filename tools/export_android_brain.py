"""Export a verified UNITE feed-forward MLP ONNX brain to a compact binary for Android ARM64.

UE 5.8 excludes NNERuntimeORT on Android, so PoBoxUnreal loads the exact float32 weights
from Content/Data/<brain>.bin (staged as NonUFS) into a zero-allocation C++ ELU MLP runner.

Usage:
    python tools/export_android_brain.py
"""

from __future__ import annotations

import json
import struct
import sys
from pathlib import Path

import numpy as np
import onnx
from onnx import numpy_helper

ROOT = Path(__file__).resolve().parent.parent
LOCK = ROOT / "contracts.lock.json"
DEFAULT_BRAIN = ROOT / "unite" / "brains" / "unitree_r1_a5_footwork_v1" / "policy.onnx"
DEFAULT_OUT = ROOT / "Content" / "Data" / "unitree_r1_a5_footwork_v1.bin"
MAGIC = 0x504D4C50  # "PLMP"


def export_mlp(onnx_path: Path, out_path: Path) -> None:
    sidecar_path = onnx_path.with_suffix(".json")
    sidecar = json.loads(sidecar_path.read_text(encoding="utf-8"))
    lock = json.loads(LOCK.read_text(encoding="utf-8"))
    r1 = next(c for c in lock["creatures"] if c["id"] == "unitree_r1_a5")
    for key in ("interface_sha256", "morphology_sha256", "physics_sha256"):
        if sidecar[key] != r1["hashes"][key]:
            raise SystemExit(f"Contract mismatch on {key}: {sidecar[key]} != {r1['hashes'][key]}")

    model = onnx.load(str(onnx_path))
    inits = {t.name: numpy_helper.to_array(t).astype(np.float32) for t in model.graph.initializer}
    nodes = list(model.graph.node)

    layers: list[tuple[np.ndarray, np.ndarray, int, float]] = []
    i = 0
    while i < len(nodes):
        n = nodes[i]
        if n.op_type != "Gemm":
            raise SystemExit(f"Unsupported op {n.op_type!r} at node {i} (expected Gemm)")
        attrs = {a.name: (a.f if a.type == 1 else a.i) for a in n.attribute}
        if (
            int(attrs.get("transB", 0)) != 1
            or float(attrs.get("alpha", 1.0)) != 1.0
            or float(attrs.get("beta", 1.0)) != 1.0
        ):
            raise SystemExit(f"Unsupported Gemm attrs at node {i}: {attrs}")
        w = inits[n.input[1]]
        b = inits[n.input[2]]
        act = 0
        alpha = 1.0
        if i + 1 < len(nodes) and nodes[i + 1].op_type == "Elu":
            ea = {a.name: (a.f if a.type == 1 else a.i) for a in nodes[i + 1].attribute}
            act = 1
            alpha = float(ea.get("alpha", 1.0))
            i += 1
        layers.append((w, b, act, alpha))
        i += 1

    # Verify numerical parity using NumPy forward pass on a random input
    rng = np.random.default_rng(42)
    x = rng.standard_normal(layers[0][0].shape[1]).astype(np.float32)
    y = x.copy()
    for w, b, act, alpha in layers:
        y = w @ y + b
        if act == 1:
            y = np.where(y >= 0.0, y, alpha * (np.exp(y) - 1.0)).astype(np.float32)
    assert np.all(np.isfinite(y)), "Non-finite output during parity check"

    # Also verify against onnxruntime if available
    try:
        import onnxruntime as ort

        sess = ort.InferenceSession(str(onnx_path), providers=["CPUExecutionProvider"])
        in_name = sess.get_inputs()[0].name
        ort_y = sess.run(None, {in_name: x[None, :]})[0][0]
        err = float(np.max(np.abs(ort_y - y)))
        if err > 1e-5:
            raise SystemExit(f"ORT parity failed: max_abs_err={err}")
        print(f"ORT parity OK (max_abs_err={err:.2e})")
    except ImportError:
        print("onnxruntime not installed; NumPy forward pass finite check OK")

    out_path.parent.mkdir(parents=True, exist_ok=True)
    with out_path.open("wb") as f:
        f.write(struct.pack("<Ii", MAGIC, len(layers)))
        for w, b, act, alpha in layers:
            out_dim, in_dim = w.shape
            f.write(struct.pack("<iiif", in_dim, out_dim, act, alpha))
            f.write(np.ascontiguousarray(w, dtype="<f4").tobytes())
            f.write(np.ascontiguousarray(b, dtype="<f4").tobytes())

    dims = " -> ".join([str(layers[0][0].shape[1])] + [str(w.shape[0]) for w, _, _, _ in layers])
    print(f"Wrote {out_path} ({out_path.stat().st_size} bytes, MLP {dims})")


if __name__ == "__main__":
    onnx_p = Path(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_BRAIN
    out_p = Path(sys.argv[2]) if len(sys.argv) > 2 else DEFAULT_OUT
    export_mlp(onnx_p, out_p)
