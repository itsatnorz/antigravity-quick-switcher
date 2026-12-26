#!/usr/bin/env python3
"""CI & pre-release integrity gate for Antigravity Quick Switcher.

Fails non-zero if:
1. Version strings diverge from the single-source VERSION file.
2. Forbidden absolute security claims appear anywhere in source, UI, scripts, or docs.
3. WinHttp networking is re-introduced into the offline desktop binary.
4. Unused legacy assets/guide/ files exist.
5. Scattered/inconsistent repo placeholders exist outside REPO_CONFIG.json's repo_slug.
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
errors = []

version = (ROOT / "VERSION").read_text(encoding="utf-8").strip()
major_minor = ".".join(version.split(".")[:2])
cfg = json.loads((ROOT / "REPO_CONFIG.json").read_text(encoding="utf-8"))
repo_slug = cfg["repo_slug"].strip()

def check_contains(rel_path: str, needle: str, label: str):
    p = ROOT / rel_path
    if not p.exists():
        errors.append(f"Missing required file: {rel_path}")
        return
    txt = p.read_text(encoding="utf-8")
    if needle not in txt:
        errors.append(f"Version/config mismatch in {rel_path} ({label}): expected '{needle}'")

# 1. Single-source version checks
check_contains("REPO_CONFIG.json", f'"version": "{version}"', "REPO_CONFIG.json")
check_contains("src/core/version.hpp", f'#define AQS_VERSION_STR "{version}"', "version.hpp")
check_contains("src/app.manifest", f'version="{version}.0"', "app.manifest")
check_contains("ide-extension/package.json", f'"version": "{version}"', "ide-extension/package.json")
check_contains("installer/installer.nsi", f'!define APP_VERSION "{version}"', "installer.nsi default")
check_contains("SECURITY.md", f"{major_minor}.x", "SECURITY.md supported version")

# 2. Forbidden absolute security / false-claim phrases
forbidden_patterns = [
    re.compile(r"Zero-Token-Touch", re.IGNORECASE),
    re.compile(r"Zero OAuth Token", re.IGNORECASE),
    re.compile(r"0%\s*ban\s*risk", re.IGNORECASE),
    re.compile(r"100%\s*Ban-Safe", re.IGNORECASE),
    re.compile(r"صفر بودن ریسک بن"),
    re.compile(r"امنیت ۱۰۰٪ و صفر بودن"),
    re.compile(r"هرگز به توکن‌های OAuth، کوکی یا رمزها دست نمی‌زند"),
    re.compile(r"Never touches OAuth tokens, cookies, or passwords", re.IGNORECASE),
]

scan_targets = [
    ROOT / "README.md",
    ROOT / "README.fa.md",
    ROOT / "SECURITY.md",
    ROOT / "install.ps1",
    ROOT / "ide-extension" / "package.json",
    ROOT / "ide-extension" / "extension.js",
    ROOT / "ide-extension" / "README.md",
]
for ext in ("*.cpp", "*.hpp", "*.h"):
    scan_targets.extend((ROOT / "src").rglob(ext))
scan_targets.extend((ROOT / "docs").rglob("*.md"))

for path in scan_targets:
    if not path.exists():
        continue
    text = path.read_text(encoding="utf-8", errors="replace")
    for pat in forbidden_patterns:
        m = pat.search(text)
        if m:
            errors.append(f"Forbidden claim '{m.group(0)}' found in {path.relative_to(ROOT)}")

# 3. Ensure desktop binary stays strictly offline (no winhttp)
build_sh = (ROOT / "build_windows.sh").read_text(encoding="utf-8")
if "-lwinhttp" in build_sh:
    errors.append("build_windows.sh must not link -lwinhttp (offline desktop binary policy)")
for path in (ROOT / "src").rglob("*"):
    if path.is_file() and path.suffix in (".cpp", ".hpp", ".h"):
        txt = path.read_text(encoding="utf-8", errors="replace")
        if "winhttp.h" in txt.lower() or "WinHttpOpen" in txt:
            errors.append(f"WinHttp reference found in {path.relative_to(ROOT)}")

# 4. Ensure unused assets/guide/ is removed
if (ROOT / "assets" / "guide").exists():
    errors.append("Unused assets/guide/ directory still exists")


# 4b. Ensure duplicate repo script & stale committed checksum file do not exist
for obsolete in ("scripts/set_github_repo.ps1", "docs/SHA256SUMS.txt"):
    if (ROOT / obsolete).exists():
        errors.append(f"Obsolete file should not exist: {obsolete}")

# 4c. Ensure NTFS ACL SDDL never uses bare OW (which locks out the current user)
pe_src = (ROOT / "src" / "core" / "profile_engine.cpp").read_text(encoding="utf-8")
if "FA;;;OW)" in pe_src:
    errors.append("profile_engine.cpp uses bare OW in SDDL; must use current user SID")


# 4d. Ensure win_platform.cpp never has unescaped \a (BEL) in process path literals
wp_src = (ROOT / "src" / "platform" / "win_platform.cpp").read_text(encoding="utf-8")
if r'L"\\antigravity ide\\antigravity' not in wp_src:
    errors.append("win_platform.cpp missing properly escaped \\\\antigravity ide\\\\antigravity process path check")

# 5. Ensure repo_slug consistency (no stray YOUR_GITHUB_USER if repo_slug is already set, and all consumers match repo_slug)
for rel in ("install.ps1", "README.md", "README.fa.md"):
    p = ROOT / rel
    if not p.exists():
        continue
    txt = p.read_text(encoding="utf-8")
    if "YOUR_GITHUB_USER" in txt and not repo_slug.startswith("YOUR_GITHUB_USER/"):
        errors.append(f"Stray YOUR_GITHUB_USER placeholder in {rel} (expected {repo_slug})")
    if repo_slug not in txt:
        errors.append(f"{rel} does not reference configured repo_slug '{repo_slug}' from REPO_CONFIG.json")

if errors:
    print("RELEASE INTEGRITY CHECK FAILED:", file=sys.stderr)
    for e in errors:
        print(f"  - {e}", file=sys.stderr)
    sys.exit(1)

print(f"[PASS] Release integrity check passed (version={version}, repo_slug={repo_slug})")
