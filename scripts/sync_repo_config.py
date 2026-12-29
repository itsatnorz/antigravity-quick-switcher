#!/usr/bin/env python3
"""Syncs repo_slug and default_branch from REPO_CONFIG.json into install.ps1, README.md, and README.en.md."""
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
cfg = json.loads((ROOT / "REPO_CONFIG.json").read_text(encoding="utf-8"))
slug = cfg["repo_slug"].strip()
branch = cfg["default_branch"].strip()

if "/" not in slug:
    raise SystemExit(f"Invalid repo_slug in REPO_CONFIG.json: {slug}")

targets = [
    ROOT / "install.ps1",
    ROOT / "README.md",
    ROOT / "README.en.md",
]

slug_re = re.compile(r"(?:YOUR_GITHUB_USER|[A-Za-z0-9_.-]+)/antigravity-quick-switcher")
raw_re = re.compile(r"(https://raw\.githubusercontent\.com/[^/\s]+/antigravity-quick-switcher/)(?:main|master)(/)")

for path in targets:
    if not path.exists():
        continue
    text = path.read_text(encoding="utf-8")
    updated = slug_re.sub(slug, text)
    updated = raw_re.sub(rf"\g<1>{branch}\g<2>", updated)
    if updated != text:
        path.write_text(updated, encoding="utf-8")
        print(f"Updated {path.relative_to(ROOT)} -> {slug} ({branch})")
    else:
        print(f"Unchanged {path.relative_to(ROOT)}")
