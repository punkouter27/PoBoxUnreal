"""Build the static PoBoxUnreal showcase into web/dist/ for Azure Static Web Apps.

Copies the pages, the engine-render screenshots from SCREENSHOTS/ (Git LFS), the contract lock and the brain registry,
then writes version.json and staticwebapp.config.json with an X-Commit header so the deploy workflow and /diag can
confirm which commit is live.
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
from datetime import UTC, datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
WEB = ROOT / "web"
DIST = WEB / "dist"
PAGES = ("index.html", "diag.html", "style.css", "site.js")
SCREENSHOTS = (
    "SCREENSHOTS/261128-polish/opening_bell_two_r1.png",
    "SCREENSHOTS/261128-polish/referee_count.png",
    "SCREENSHOTS/261128-polish/home_ladder.png",
)


def _commit() -> str:
    sha = os.environ.get("GITHUB_SHA", "").strip()
    if sha:
        return sha
    try:
        return subprocess.check_output(
            ["git", "rev-parse", "HEAD"], cwd=ROOT, text=True, stderr=subprocess.DEVNULL
        ).strip()
    except (OSError, subprocess.SubprocessError):
        return "uncommitted"


def build() -> Path:
    if DIST.exists():
        shutil.rmtree(DIST)
    (DIST / "assets").mkdir(parents=True)
    (DIST / "data").mkdir()

    for name in PAGES:
        shutil.copy2(WEB / name, DIST / name)

    for rel in SCREENSHOTS:
        src = ROOT / rel
        if src.read_bytes()[:8] != b"\x89PNG\r\n\x1a\n":
            raise SystemExit(f"{rel} is not a PNG (Git LFS pointer? run git lfs pull)")
        shutil.copy2(src, DIST / "assets" / src.name)

    shutil.copy2(ROOT / "contracts.lock.json", DIST / "data" / "contracts.lock.json")
    shutil.copy2(ROOT / "agents" / "registry.json", DIST / "data" / "registry.json")

    commit = _commit()
    version = {"app": "PoBoxUnreal", "version": datetime.now(UTC).strftime("%y%m%d"), "commit": commit}
    (DIST / "version.json").write_text(json.dumps(version, indent=2) + "\n", encoding="utf-8")

    swa = json.loads((WEB / "staticwebapp.config.json").read_text(encoding="utf-8"))
    swa.setdefault("globalHeaders", {})["X-Commit"] = commit
    (DIST / "staticwebapp.config.json").write_text(json.dumps(swa, indent=2) + "\n", encoding="utf-8")

    print(f"WEB_BUILD_OK: {DIST} (version={version['version']}, commit={commit[:7]})")
    return DIST


if __name__ == "__main__":
    build()
