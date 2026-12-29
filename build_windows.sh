#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT_DIR"

VERSION="$(tr -d '[:space:]' < VERSION)"
mkdir -p build

echo "=== 0. Release Integrity & Single-Source-of-Truth Check (v${VERSION}) ==="
python3 scripts/check_release_integrity.py

echo "=== 1. Compiling Windows Resources (.res) ==="
x86_64-w64-mingw32-windres src/app.rc -O coff -o build/app.res

echo "=== 2. Cross-Compiling AntigravityQuickSwitcher.exe (Windows 11 x64, v${VERSION}) ==="
x86_64-w64-mingw32-g++ -std=c++20 -O2 -Wall -Wextra \
    -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 \
    src/main.cpp \
    src/core/profile_engine.cpp \
    src/core/quota_snapshot.cpp \
    src/core/account_advisor.cpp \
    src/core/quota_analytics.cpp \
    src/core/switch_history.cpp \
    src/core/update_checker.cpp \
    src/core/account_plan.cpp \
    src/core/agy_cli_quota.cpp \
    src/core/profile_search.cpp \
    src/core/cli_mode.cpp \
    src/core/task_checkpoint.cpp \
    src/platform/win_platform.cpp \
    src/ui/main_window.cpp \
    src/ui/dialogs.cpp \
    src/ui/settings_dialog.cpp \
    src/ui/checkpoint_dialogs.cpp \
    src/ui/pre_switch_dialog.cpp \
    src/ui/usage_dialog.cpp \
    src/ui/analytics_dialog.cpp \
    src/ui/history_dialog.cpp \
    build/app.res \
    -o build/AntigravityQuickSwitcher.exe \
    -mwindows -municode \
    -static -static-libgcc -static-libstdc++ \
    -lgdiplus -ldwmapi -lcomdlg32 -lshell32 -lole32 -luuid -ladvapi32 -lcrypt32 -lgdi32 -luser32

echo "Built: build/AntigravityQuickSwitcher.exe ($(du -h build/AntigravityQuickSwitcher.exe | cut -f1))"
file build/AntigravityQuickSwitcher.exe

echo "=== 3. Running Automated Core Engine & Security Regression Tests ==="
g++ -std=c++20 -O2 -Wall -Wextra \
    tests/test_engine.cpp \
    src/core/profile_engine.cpp \
    src/core/quota_snapshot.cpp \
    src/core/account_advisor.cpp \
    src/core/quota_analytics.cpp \
    src/core/switch_history.cpp \
    src/core/update_checker.cpp \
    src/core/account_plan.cpp \
    src/core/agy_cli_quota.cpp \
    src/core/profile_search.cpp \
    src/core/cli_mode.cpp \
    src/core/task_checkpoint.cpp \
    -o build/test_engine
./build/test_engine

echo "=== 4. Packaging IDE Status Bar Companion (.vsix) ==="
python3 - "$VERSION" << 'PYEOF'
import sys, zipfile
from pathlib import Path

ver = sys.argv[1]
out_vsix = Path(f"build/AntigravityQuickSwitcher-Companion-{ver}.vsix")
ext_dir = Path("ide-extension")

content_types = """<?xml version="1.0" encoding="utf-8"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
  <Default Extension=".json" ContentType="application/json"/>
  <Default Extension=".js" ContentType="application/javascript"/>
  <Default Extension=".md" ContentType="text/markdown"/>
  <Default Extension=".vsixmanifest" ContentType="text/xml"/>
</Types>
"""

manifest = f"""<?xml version="1.0" encoding="utf-8"?>
<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011">
  <Metadata>
    <Identity Language="en-US" Id="antigravity-quick-switcher-companion" Version="{ver}" Publisher="antigravity-quick-switcher"/>
    <DisplayName>Antigravity Quick Switcher Companion</DisplayName>
    <Description xml:space="preserve">Status bar quota monitor and local switcher launcher companion for Antigravity Quick Switcher.</Description>
    <Categories>Other</Categories>
    <Properties>
      <Property Id="Microsoft.VisualStudio.Code.Engine" Value="^1.80.0"/>
    </Properties>
  </Metadata>
  <Installation>
    <InstallationTarget Id="Microsoft.VisualStudio.Code"/>
  </Installation>
  <Dependencies/>
  <Assets>
    <Asset Type="Microsoft.VisualStudio.Code.Manifest" Path="extension/package.json" Addressable="true"/>
    <Asset Type="Microsoft.VisualStudio.Services.Content.Details" Path="extension/README.md" Addressable="true"/>
  </Assets>
</PackageManifest>
"""

with zipfile.ZipFile(out_vsix, "w", zipfile.ZIP_DEFLATED) as zf:
    zf.writestr("[Content_Types].xml", content_types)
    zf.writestr("extension.vsixmanifest", manifest)
    for fname in ["package.json", "extension.js", "README.md"]:
        p = ext_dir / fname
        if p.exists():
            zf.write(p, f"extension/{fname}")

print(f"Built: {out_vsix} ({out_vsix.stat().st_size} bytes)")
PYEOF

if command -v makensis >/dev/null 2>&1 && [ -f README.md ] && [ -f README.en.md ] && [ -f LICENSE ] && [ -f SECURITY.md ] && [ -f docs/BACKUP_AND_RECOVERY.md ]; then
    echo "=== 5. Building Windows 11 Installer (NSIS) ==="
    makensis -V2 "-DAPP_VERSION=${VERSION}" installer/installer.nsi
    echo "Built: build/AntigravityQuickSwitcher-${VERSION}-Setup.exe ($(du -h build/AntigravityQuickSwitcher-${VERSION}-Setup.exe | cut -f1))"
    file "build/AntigravityQuickSwitcher-${VERSION}-Setup.exe"
else
    echo "Skipping NSIS installer (makensis not installed or required docs missing)."
fi

echo "=== 6. Generating SHA-256 Checksums (build/SHA256SUMS.txt only — keeps git tree clean) ==="
(
    cd build
    ARTIFACTS=(AntigravityQuickSwitcher.exe "AntigravityQuickSwitcher-Companion-${VERSION}.vsix")
    if [ -f "AntigravityQuickSwitcher-${VERSION}-Setup.exe" ]; then
        ARTIFACTS=("AntigravityQuickSwitcher.exe" "AntigravityQuickSwitcher-${VERSION}-Setup.exe" "AntigravityQuickSwitcher-Companion-${VERSION}.vsix")
    fi
    sha256sum "${ARTIFACTS[@]}" > SHA256SUMS.txt
)
cat build/SHA256SUMS.txt
