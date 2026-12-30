# Antigravity Quick Switcher — IDE Status Bar Companion (v1.0.0)

A tiny, zero-dependency status bar companion for **Antigravity IDE** (and VS Code). It reads local state (`config.json`, `cli_bindings.json`, `pending_handoff.json`), writes VS Code `globalState` for handoff deduplication, and can query read-only `agy usage --json` / `agy login --status` when the desktop app is closed.

- **Shows active account + Weekly & 5-Hour quota** right in the bottom-right status bar (displays `W:0% (Starter)` cleanly for Free/Starter accounts without a 5-hour cap).
- **Standalone Live Quota Fallback**: If `AntigravityQuickSwitcher.exe` is closed (`config.json` older than 60s), the companion polls `agy usage --json` (and `agy login --status` when needed for `cli_bindings.json` matching) at most once every 60s with a short timeout and hidden window. If `agy` is unavailable or fails, it displays an `Offline` status indicator (`$(history)`) with the last saved quota and a helpful tooltip.
- **1-Click Safe Switch Handoff**: Click the status bar item to open a QuickPick of all saved accounts; selecting another account sends `--focus-account <id>` to `AntigravityQuickSwitcher.exe`, opening our Pre-Switch confirmation dialog for a strict 6-file local allowlist snapshot swap (with automatic rollback) and DPAPI-protected credential handling.

---

## Installation (Antigravity IDE)

### Method 1 — 1-Click VSIX Install (Recommended)
1. Open **Antigravity IDE**.
2. Open the **Extensions** panel (`Ctrl+Shift+X`).
3. Click the **`...`** menu at the top-right of the Extensions panel and choose **`Install from VSIX...`**.
4. Select `AntigravityQuickSwitcher-Companion-1.0.0.vsix`.
5. Reload the window (`Ctrl+Shift+P` → `Developer: Reload Window`).

### Method 2 — 1-Click PowerShell Script
Run `install-extension.ps1` in PowerShell:
```powershell
powershell -ExecutionPolicy Bypass -File .\install-extension.ps1
```
This installs `AntigravityQuickSwitcher-Companion-*.vsix` via Antigravity IDE's CLI at `%LOCALAPPDATA%\Programs\Antigravity IDE\bin\antigravity-ide.cmd` (or `antigravity.cmd`). If neither CLI is found, install manually via `Ctrl+Shift+P` → `Extensions: Install from VSIX...`.

---

## Portable EXE Note
If you installed via `Setup.exe`, the extension detects `AntigravityQuickSwitcher.exe` automatically.
If you run the **Portable `.exe`**, open Antigravity IDE Settings (`Ctrl+,`), search for `aqsCompanion.exePath`, and paste the full path to your `AntigravityQuickSwitcher.exe`.


## Privacy

- Offline and local-first: quota data is synced only with the local Antigravity Quick Switcher tray app on your own machine.
- No token reading: this extension never reads, parses, or forges authentication tokens.
- No API calls, no proxying, no automation, no telemetry.

## Main project

Antigravity Quick Switcher tray app and full documentation: https://github.com/itsatnorz/antigravity-quick-switcher

## License

MIT
