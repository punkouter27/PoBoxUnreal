"""R1/R26 Part 1: the lock matches UNITE, the header is generated from the contract, and staleness is caught."""

import json

import pytest

import contract


def test_lock_shape():
    lock = contract.read_lock()
    e = contract.lock_entry()
    assert e["id"] == "unitree_r1_a5" and e["hardware"] is True
    assert e["interface_sha256"].startswith(e["interface_sha256_16"]) and e["interface_sha256_16"] == "baa53c0e2ab34bc8"
    assert e["mujoco"] == "4.1.0"
    assert lock["envelope"]["version"] == 3


def test_check_passes():
    assert contract.check() == []
    assert contract.main(["--check"]) == 0


def test_header_hashes_equal_lock():
    hh = contract.header_hashes(contract.HEADER_PATH.read_text(encoding="utf-8"))
    e = contract.lock_entry()
    assert hh == {k: e[k] for k in hh}


def test_tampered_lock_fails(tmp_path, monkeypatch):
    lock = json.loads(contract.LOCK_PATH.read_text(encoding="utf-8"))
    entry = lock["creatures"][0]
    (entry["hashes"] if isinstance(entry.get("hashes"), dict) else entry)["interface_sha256"] = "0" * 64
    p = tmp_path / "contracts.lock.json"
    p.write_text(json.dumps(lock), encoding="utf-8")
    monkeypatch.setattr(contract, "LOCK_PATH", p)
    assert contract.check()
    assert contract.main(["--check"]) == 1


def test_stale_header_fails(tmp_path, monkeypatch):
    h = tmp_path / "BoxContract.gen.h"
    text = contract.HEADER_PATH.read_text(encoding="utf-8")
    if contract.unite_available():
        h.write_text(text.replace("NObs = 131", "NObs = 130"), encoding="utf-8")
        monkeypatch.setattr(contract, "HEADER_PATH", h)
        assert any("stale" in e for e in contract.check())
    else:  # lock-only mode compares the header's pinned hashes
        h.write_text(text.replace(contract.lock_entry()["physics_sha256"], "0" * 64), encoding="utf-8")
        monkeypatch.setattr(contract, "HEADER_PATH", h)
        assert contract.check()


def test_lock_only_mode_without_unite(tmp_path, monkeypatch):
    monkeypatch.setenv("POBOX_UNITE", str(tmp_path / "nowhere"))
    assert not contract.unite_available()
    assert contract.check() == []


@pytest.mark.unite
def test_hand_edited_contract_is_caught():
    c = contract._raw_contract(contract.CREATURE)
    c["action"]["clip"] = [-4.0, 4.0]  # an edit that leaves the stated hashes alone
    errs = contract.contract_errors(c, contract.lock_entry())
    assert any("edited by hand" in e for e in errs)


@pytest.mark.unite
def test_interface_numbers(iface):
    assert (iface.n_obs, iface.n_action, iface.n_roles) == (131, 28, 28)
    assert iface.timestep * iface.decimation == pytest.approx(iface.control_dt) == pytest.approx(0.02)
    assert list(iface.option["gravity"]) == [0.0, 0.0, -9.81]
    masked = [r for r, m in zip(iface.roles, iface.mask) if m == 0]
    assert masked == ["toe_l", "toe_r"]
