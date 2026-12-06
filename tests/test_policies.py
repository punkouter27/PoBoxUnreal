"""R23/R39/R22: no .onnx without sidecar (matching the lock), card, train_log.csv and a registry entry."""

import hashlib
import json

import pytest

import contract
import policy_guard


@pytest.mark.parametrize("onnx", policy_guard.all_onnx(), ids=lambda p: p.name)
def test_every_onnx_is_accounted_for(onnx):
    assert policy_guard.problems(onnx) == []


def test_a_bare_onnx_is_flagged(tmp_path):
    p = tmp_path / "rogue.onnx"
    p.write_bytes(b"not a real graph")
    E = policy_guard.problems(p, shas=set())
    assert any("sidecar" in e for e in E) and any("card" in e for e in E) and any("train_log" in e for e in E)


def test_a_foreign_sidecar_is_flagged(tmp_path):
    p = tmp_path / "foreign.onnx"
    p.write_bytes(b"graph")
    sha = hashlib.sha256(b"graph").hexdigest()
    sidecar = {"interface_sha256": "f" * 64, "policy_sha256": sha}
    p.with_suffix(".json").write_text(json.dumps(sidecar), encoding="utf-8")
    p.with_name("foreign.training.json").write_text("{}", encoding="utf-8")
    p.with_name("train_log.csv").write_text("iter\n", encoding="utf-8")
    E = policy_guard.problems(p, shas={sha}, legacy=set())
    assert len(E) == 1 and "matches no contract" in E[0]
    assert policy_guard.problems(p, shas={sha}, legacy={sha}) == []  # the same brain, fenced as legacy


def test_registry_entries():
    reg = json.loads(policy_guard.REGISTRY.read_text(encoding="utf-8"))
    assert reg["app"] == "PoBoxUnreal"
    for p in reg["policies"]:
        path = contract.ROOT / p["path"]
        assert path.is_file() and "\\" not in p["path"]
        lock = contract.lock_entry(p.get("creature", contract.CREATURE))  # its creature must be in the lock
        assert (p["n_obs"], p["n_action"]) == (lock["n_obs"], lock["n_action"])
        if p["app"] != "PoBoxUnreal":  # a brain trained elsewhere loads only when portable (R41)
            assert p["portable"] is True and p["status"] in ("release", "robot")
        if p["status"] != "legacy":  # legacy brains are fenced: an older contract's hash, refused at load (R14/R46)
            assert p["interface_sha256_16"] == lock["interface_sha256_16"]
        assert p["policy_sha256"] == hashlib.sha256(path.read_bytes()).hexdigest()
        if p["tier"] in ("smoke", "dev"):
            assert p["portable"] is False
