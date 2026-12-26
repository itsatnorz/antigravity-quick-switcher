# Changelog

## [1.0.0] — Initial Public Release

- **Native Windows 11 x64 Utility (C++20 / Win32 + GDI+)**: Strictly offline desktop binary with zero runtime dependencies (no Electron, no .NET, no Python required to run) and no `winhttp.dll` linked.
- **Profile Switching & Rollback**: Supports **SnapshotSwap** (strict 6-file session allowlist + Windows Credential Manager entry encrypted via DPAPI CurrentUser) and **IsolatedDataDir** (`--user-data-dir` per account), with two-phase `.prev` commits, transactional rollback, and automatic pre-switch backups (newest 10 retained).
- **Hardened Local Storage & Validation**: Strict profile ID allowlist (`[A-Za-z0-9_-]`, rejecting Windows reserved device names), canonical path containment, symlink/reparse-point checks, and owner-only NTFS ACLs (`D:P(A;OICI;FA;;;<USER_SID>)(A;OICI;FA;;;SY)`) on `profiles/` and `backups/`.
- **Quota Tracking & Analytics**: Separate **Weekly** and **5-Hour** quota buckets with reset countdowns, donut gauges, stepped history charts, manual copy/paste import, and optional local auto-sync via Google's official `agy` CLI.
- **Smart Handoff & Checkpoints**: Detects the active workspace, Git branch/changes (or 5 recently edited files without Git), copies a Resume Prompt to the clipboard (never injects into IDE chat), archives checkpoints locally, and offers confirmed 1-Click Local Git setup with `.gitignore` secret rules and staged-secret checks.
- **First-Class Persian RTL & English LTR**: Embedded Vazirmatn fonts, full RTL/LTR layout switching, Dark Slate & Light Orange themes, system tray menu, and `Ctrl+Alt+S` global hotkey.
- **IDE Status Bar Companion (`.vsix`)**: Shows active account and quota in Antigravity IDE's bottom bar (`machine`-scoped `aqsCompanion.exePath`, restricted in untrusted workspaces).
- **Installer, Verification & CI**: Per-user NSIS installer (`AntigravityQuickSwitcher-1.0.0-Setup.exe`), fail-closed SHA-256 PowerShell installer (`install.ps1`), `SHA256SUMS.txt`, GitHub Build Provenance Attestation, `scripts/verify_windows_ui.ps1`, and 106 automated C++ regression tests.
