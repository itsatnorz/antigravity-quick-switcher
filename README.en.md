# Antigravity Quick Switcher (v1.0.0)

> **Minimal and native to Windows — no heavy dashboard, no token handling:** it only swaps Antigravity's own session files between accounts you already signed into. No token is read, parsed, or stored, and nothing switches automatically.

[![CI](https://github.com/itsatnorz/antigravity-quick-switcher/actions/workflows/ci.yml/badge.svg)](https://github.com/itsatnorz/antigravity-quick-switcher/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/itsatnorz/antigravity-quick-switcher)](https://github.com/itsatnorz/antigravity-quick-switcher/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/itsatnorz/antigravity-quick-switcher/total)](https://github.com/itsatnorz/antigravity-quick-switcher/releases)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![Platform: Windows 10/11 x64](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-0078D4.svg)](#-install)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C.svg)](#️-build-from-source)
[![Mentioned in Awesome Antigravity Plugins](https://img.shields.io/badge/Awesome-Antigravity%20Plugins-6366f1?logo=google&logoColor=white)](https://github.com/biTQ-m/awesome-antigravity-plugins)
<p align="center"><img src="docs/demo-en.gif" alt="Antigravity Quick Switcher demo" width="360"></p>

[🇮🇷 فارسی](README.md) | 🇬🇧 English

⬇️ [Download Windows Installer](https://github.com/itsatnorz/antigravity-quick-switcher/releases/download/v1.0.0/AntigravityQuickSwitcher-1.0.0-Setup.exe) · [Portable](https://github.com/itsatnorz/antigravity-quick-switcher/releases/download/v1.0.0/AntigravityQuickSwitcher.exe) · [All release files](https://github.com/itsatnorz/antigravity-quick-switcher/releases/tag/v1.0.0)

I kept running out of Antigravity quota right in the middle of something. Having a second account helped, except signing out, signing back in, and retracing what I was doing felt like its own side project. So I built this: every account's quota in one place, a pick for whichever one makes the most sense right now, and a single click to switch — with a resume prompt already on your clipboard for the next chat.

It's plain C++20 and Win32, the installer is 1.98 MB, and it runs completely offline with no Electron and no telemetry. It swaps an explicit allowlist of 6 local session files plus the matching Windows Credential Manager entry, all documented in SECURITY.md. Both Persian (RTL) and English (LTR) are built in, and you can switch between them anytime.

---

## 📸 Screenshots

| Main Quota View & Best Account | One-Click Switch & Smart Handoff |
| :---: | :---: |
| ![Main quota view showing weekly and 5-hour quotas](docs/screenshots/en/main-quota.png) | ![Smart Handoff and switch dialog](docs/screenshots/en/smart-handoff.png) |
🧩 Companion extension: [Install from the VS Code Marketplace](https://marketplace.visualstudio.com/items?itemName=antigravity-quick-switcher.antigravity-quick-switcher-companion)

**Ready-to-paste Smart Handoff prompt (Tasks & Checkpoints):**

![Task recovery modal with ready-to-paste Resume Prompt](docs/screenshots/en/handoff-prompt.png)

**IDE Status Bar Companion** (bottom bar of Antigravity IDE):

![VS Code Companion extension panel showing account quotas](docs/screenshots/en/ide-companion.png)

---

## ✨ What it does

- 🔄 **Account switching**: Two modes. **SnapshotSwap** (default) copies an allowlist of 6 local Antigravity IDE session files plus the matching Windows Credential Manager entry (`credential.dpapi`, encrypted with Windows DPAPI CurrentUser) using two-phase `.prev` commits. **IsolatedDataDir** launches Antigravity IDE with a separate `--user-data-dir` per account and never copies files between profiles.
- 📊 **Quotas & usage charts**: Weekly and 5-hour quotas each get their own gauge, reset countdown, and stepped history chart. Manual copy/paste from Usage works right away; if Google's official `agy` CLI is installed, optional local auto-sync keeps them updated (~15s activity-aware refresh).
- 🤝 **Smart Handoff & checkpoints**: Reads the active workspace folder, Git branch, and modified files (or the 5 most recently modified files when Git isn't available). It copies a Resume Prompt to your clipboard only (**never injects into IDE chat**) and stores checkpoints locally. Optional 1-Click Local Git asks first, adds secret patterns (`.env`, `*.key`, `*.pem`, etc.) to `.gitignore`, and stops if sensitive filenames are staged.
- 🧩 **Companion extension**: A `.vsix` status bar extension shows the active account and remaining quota inside Antigravity IDE and launches the switcher. `aqsCompanion.exePath` is `machine`-scoped and disabled in untrusted workspaces.
- 🌐 **Persian & English**: Native Persian (RTL with embedded Vazirmatn) and English (LTR), paired with Dark Slate and Light Orange themes.
- ⌨️ **Hotkey & tray icon**: Compiled as native C++20/Win32 + GDI+ with no Electron, .NET, or Python runtime needed and **no `winhttp.dll` linked** (no outbound HTTP requests, no telemetry). Lives in the system tray and responds to `Ctrl+Alt+S`.
- 🛟 **Backups & Rollback**: Saves an automatic backup before every switch (keeps the newest 10). If a copy or validation step fails, it rolls back to the previous state.

---

## 🧰 Prerequisites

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

## 📥 Install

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
3. **Windows SmartScreen**: Since this project doesn't ship with a paid Authenticode certificate, Defender SmartScreen may show *"Windows protected your PC"* on first launch. Compare the hash against `SHA256SUMS.txt` (or build from source below), then click **More info -> Run anyway**.

---

## 🔐 Security & Rollback

> **A plain note on account switching:** this app only swaps Antigravity's own local session files between your own accounts, fully offline. It never reads, parses, modifies or forges tokens, and nothing is automated. That said, it is not ban-proof: Google decides how its terms apply, and nobody can promise an account will never be restricted. Nobody using it has reported a ban so far — use it with your own accounts, at your own responsibility.

Read [SECURITY.md](SECURITY.md) for exact file paths, limitations, and non-guarantees.

- **Owner-Only NTFS ACLs**: `profiles\` and `backups\` under `%LOCALAPPDATA%\AntigravityQuickSwitcher\` are locked to your current Windows user SID and `NT AUTHORITY\SYSTEM` (`D:P` protected DACL — `BUILTIN\Administrators`, `Users`, `Everyone`, and `Authenticated Users` removed).
- **Backup & Rollback**: Automatic pre-switch backups (newest 10 retained) and live rollback staging restore the previous state if a copy or validation step fails.
- **Offline, no `winhttp.dll`**: The desktop binary doesn't parse or log tokens, doesn't patch IDE binaries, and makes no guarantees about third-party account policies.
- **Data Locations**:
  - Binaries (installer): `%LOCALAPPDATA%\Programs\Antigravity Quick Switcher\`
  - Profiles, backups, config & checkpoints: `%LOCALAPPDATA%\AntigravityQuickSwitcher\` (kept on uninstall unless you delete the folder manually)

---

## 🛠️ Build from source

Built specifically for **Windows 10/11 (x64)** using native C++20, Win32, GDI+, DWM, and Windows Credential Manager/DPAPI. macOS and Linux are not supported.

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

## 🐛 Issues & feedback

This app is offline and collects zero telemetry. If you hit a bug, an IDE update breaks switching, or you have an idea for the next release, open an [Issue](https://github.com/itsatnorz/antigravity-quick-switcher/issues/new/choose) or start a [Discussion](https://github.com/itsatnorz/antigravity-quick-switcher/discussions).

---

## 📄 License

MIT License — see [LICENSE](LICENSE).

---

🦆 Reviewed by a Mars duck · Shipping honest Windows tools from Mars — by [Ata (itsatnorz)](https://github.com/itsatnorz)
