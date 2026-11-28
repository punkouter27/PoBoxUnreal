"""Shared fixtures. UNITE-dependent tests carry the `unite` marker and skip on a checkout without UNITE (CI)."""

import pytest

import contract


def pytest_collection_modifyitems(config, items):
    if contract.unite_available():
        return
    skip = pytest.mark.skip(reason="PoPunkouterSoftware/docs/unite is not present in this checkout (CI)")
    for item in items:
        if "unite" in item.keywords:
            item.add_marker(skip)


@pytest.fixture(scope="session")
def iface():
    return contract.interface()


@pytest.fixture(scope="session")
def envelope():
    return contract.load_envelope()
