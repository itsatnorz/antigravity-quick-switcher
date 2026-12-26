# Antigravity Quick Switcher — IDE Status Bar Companion (v2.2.3)

A tiny, zero-dependency, **strictly read-only** status bar companion for **Antigravity IDE** (and VS Code).

- **Shows active account + Weekly & 5-Hour quota** right in the bottom-right status bar (displays `W:0% (Starter)` cleanly for Free/Starter accounts without a 5-hour cap).
- **1-Click Safe Switch Handoff**: Click the status bar item to open a QuickPick of all saved accounts; selecting another account sends `--focus-account <id>` to `AntigravityQuickSwitcher.exe`, opening our modern Pre-Switch confirmation dialog safely without touching OAuth tokens.

---

## Installation (Antigravity IDE)

### Method 1 — 1-Click VSIX Install (Recommended)
1. Open **Antigravity IDE**.
2. Open the **Extensions** panel (`Ctrl+Shift+X`).
3. Click the **`...`** menu at the top-right of the Extensions panel and choose **`Install from VSIX...`**.
4. Select `AntigravityQuickSwitcher-Companion-2.2.3.vsix`.
5. Reload the window (`Ctrl+Shift+P` → `Developer: Reload Window`).

### Method 2 — 1-Click PowerShell Script
Run `install-extension.ps1` in PowerShell:
```powershell
powershell -ExecutionPolicy Bypass -File .\install-extension.ps1
```
This installs the extension directly into `%USERPROFILE%\.antigravity\extensions\` (and `.vscode\extensions\` if present), then reload Antigravity IDE.

---

## Portable EXE Note
If you installed via `Setup.exe`, the extension detects `AntigravityQuickSwitcher.exe` automatically.
If you run the **Portable `.exe`**, open Antigravity IDE Settings (`Ctrl+,`), search for `aqsCompanion.exePath`, and paste the full path to your `AntigravityQuickSwitcher.exe`.
