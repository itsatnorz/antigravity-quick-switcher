# Antigravity Quick Switcher (v1.0.0)

[![CI](https://github.com/itsatnorz/antigravity-quick-switcher/actions/workflows/ci.yml/badge.svg)](https://github.com/itsatnorz/antigravity-quick-switcher/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![Platform: Windows 11 x64](https://img.shields.io/badge/Platform-Windows%2011%20x64-0078D4.svg)](#installation)

[🇮🇷 فارسی](README.md) | 🇬🇧 English

Switches between your local **Antigravity IDE** accounts on Windows 11, keeps track of weekly and 5-hour quotas, and copies your active project context when you jump to another account.

Built with **C++20 / Win32 + GDI+** (no Electron, no runtime, no telemetry). It only touches a documented allowlist of 6 local session files plus the matching DPAPI credential.

Persian (RTL, with Vazirmatn built in) and English (LTR) both work properly from the start, not bolted on later.

---

## Screenshots

| Dark Mode & Smart Handoff | Live Quota Analytics |
| :---: | :---: |
| ![Smart Handoff Dialog](docs/screenshots/smart-handoff.png) | ![Quota Analytics](docs/screenshots/analytics-dark.png) |

**IDE Status Bar Companion** (bottom bar of Antigravity IDE):

![IDE Companion Status Bar](docs/screenshots/ide-companion.png)

---

## What It Actually Does

- **Offline Win32 Binary**: Compiled in C++20/Win32 + GDI+. No Electron, no .NET, no Python needed to run, and **zero `winhttp.dll` linked** — `AntigravityQuickSwitcher.exe` makes no outbound HTTP requests and sends no telemetry.
- **Two Switch Modes**:
  - **SnapshotSwap (default)**: Copies and restores a strict allowlist of 6 local Antigravity IDE session files plus the matching local Windows Credential Manager entry (`credential.dpapi`, encrypted with Windows DPAPI CurrentUser) with two-phase `.prev` commits and transactional rollback on failure.
  - **IsolatedDataDir**: Launches Antigravity IDE with a separate `--user-data-dir` per account without moving files across profiles.
- **Weekly & 5-Hour Quota Tracking**: Separate gauges, reset countdowns, and stepped history charts. Works with manual copy/paste from Antigravity IDE or optional local auto-sync via Google's official `agy` CLI (~15s activity-aware refresh).
- **Smart Handoff & Checkpoints**: Reads the active workspace folder, Git branch and modified files (or the 5 most recently modified files when Git is absent), copies a Resume Prompt to the clipboard (**never injects into IDE chat**), and saves checkpoints locally. Optional 1-Click Local Git setup asks for confirmation first, adds secret patterns (`.env`, `*.key`, `*.pem`, etc.) to `.gitignore`, and aborts if sensitive filenames are staged.
- **Companion Status Bar Extension (`.vsix`)**: Shows the active account and remaining quota inside Antigravity IDE and launches the desktop switcher (`aqsCompanion.exePath` is `machine`-scoped and disabled in untrusted workspaces).
- **Bilingual & Lightweight**: Native Persian (RTL, embedded Vazirmatn) and English (LTR), Dark Slate & Light Orange themes, system tray menu, and global hotkey `Ctrl+Alt+S`.

---

## Prerequisites

1. **Windows 10/11 (64-bit x64)** and **Antigravity IDE**.
2. *(Optional — for live quota auto-sync)* **Google Antigravity CLI (`agy`)**:
   Account switching and manual Usage copy/paste work immediately without `agy`. To enable automatic quota sync, install `agy` in PowerShell:
   ```powershell
   irm https://antigravity.google/cli/install.ps1 | iex
   ```
   Or in Command Prompt (CMD):
   ```cmd
   curl -fsSL https://antigravity.google/cli/install.cmd -o install.cmd && install.cmd && del install.cmd
   ```
3. *(Optional)* **Git for Windows** for branch/diff detection and 1-Click Local Git setup.

---

## Installation

### Option 1: One-Line PowerShell Installer (SHA-256 Verified, Fail-Closed)

```powershell
irm https://raw.githubusercontent.com/itsatnorz/antigravity-quick-switcher/main/install.ps1 | iex
```

`install.ps1` refuses to run if `SHA256SUMS.txt` is missing or if the downloaded binary hash does not match. Pass `-Portable` when running a downloaded copy to grab the standalone portable `.exe` without Setup.

### Option 2: Direct Download from GitHub Releases

1. Download `AntigravityQuickSwitcher-1.0.0-Setup.exe` (or portable `AntigravityQuickSwitcher.exe`) and `SHA256SUMS.txt` from [Releases (v1.0.0)](https://github.com/itsatnorz/antigravity-quick-switcher/releases/latest).
2. Verify the checksum before launching:
   ```powershell
   Get-FileHash .\AntigravityQuickSwitcher-1.0.0-Setup.exe -Algorithm SHA256
   ```
3. **Windows SmartScreen**: This is an independent open-source project without a paid Authenticode certificate, so Defender SmartScreen may show *"Windows protected your PC"* on first run. Compare the hash against `SHA256SUMS.txt` (or build from source below), then click **More info -> Run anyway**.

---

## Security, Storage & Rollback

Read [SECURITY.md](SECURITY.md) for exact file paths, limitations, and non-guarantees.

- **Owner-Only NTFS ACLs**: `profiles\` and `backups\` under `%LOCALAPPDATA%\AntigravityQuickSwitcher\` are locked to your current Windows user SID and `NT AUTHORITY\SYSTEM` (`D:P` protected DACL — `BUILTIN\Administrators`, `Users`, `Everyone`, and `Authenticated Users` removed).
- **Backup & Rollback**: Automatic pre-switch backups (newest 10 retained) and live rollback staging restore the previous state if a copy or validation step fails.
- **No `winhttp.dll`**: The desktop binary is strictly offline. We do not parse or log tokens, do not patch IDE binaries, and make no guarantees about third-party account policies.
- **Data Locations**:
  - Binaries (installer): `%LOCALAPPDATA%\Programs\Antigravity Quick Switcher\`
  - Profiles, backups, config & checkpoints: `%LOCALAPPDATA%\AntigravityQuickSwitcher\` (kept on uninstall unless you delete the folder manually)

---

## Platform Note

Built specifically for **Windows 10/11 (x64)** using native C++20, Win32, GDI+, DWM, and Windows Credential Manager/DPAPI. macOS and Linux are not supported.

---

## Build from Source

On Ubuntu/Debian (or WSL2) with `g++`, `g++-mingw-w64-x86-64`, `nsis`, and `python3`:

```bash
sudo apt-get update && sudo apt-get install -y g++ g++-mingw-w64-x86-64 nsis python3
bash build_windows.sh
```

This runs `scripts/check_release_integrity.py`, cross-compiles `build/AntigravityQuickSwitcher.exe`, executes the 106 C++ regression tests, packages the `.vsix`, builds the NSIS installer, and writes `build/SHA256SUMS.txt`.

To run the automated Windows verification suite locally on Windows 11:

```powershell
powershell -ExecutionPolicy Bypass -File scripts/verify_windows_ui.ps1 -BuildDir build -RequireAllArtifacts -TestSilentInstaller
```

---

## Feedback & Issues

This app is strictly offline and collects zero telemetry. If you hit a bug, an IDE update breaks switching, or you have an idea for the next release, open an [Issue](https://github.com/itsatnorz/antigravity-quick-switcher/issues/new/choose) or start a [Discussion](https://github.com/itsatnorz/antigravity-quick-switcher/discussions).

---

## License

MIT License — see [LICENSE](LICENSE).

---

🦆 Reviewed by a Mars duck · Shipping honest Windows tools from Mars — by [Ata (itsatnorz)](https://github.com/itsatnorz)
