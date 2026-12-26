# Antigravity Quick Switcher — v1.0.0 Build & Verification Report

## Release Metadata
- **Product**: Antigravity Quick Switcher
- **Version**: `1.0.0` (`1,0,0,0`)
- **Target Platform**: Windows 11 x64 (`x86_64-w64-mingw32`, native C++20, Win32 API + GDI+)
- **Compiler Warnings**: `0` (`-Wall -Wextra`)
- **Automated Test Suites (Linux Host)**: `71 / 71 PASS`

## Binary Artifacts & SHA-256 Checksums
| Artifact | Format | Size | SHA-256 |
| --- | --- | --- | --- |
| `AntigravityQuickSwitcher.exe` | Portable PE32+ x86-64 GUI | 4.2 MB | `d5116476270aa7e85949b84506e50256d649c04e94418c7c40612cff19afef09` |
| `AntigravityQuickSwitcher-1.0.0-Setup.exe` | NSIS Per-User Windows Installer | 1.4 MB | `815ed95ec3abc2c15ed53ad56b1ee15d96aa74ff2276a64ffa084d012677d14f` |

## Sensitive Core Integrity Check
- `src/core/profile_engine.hpp`: Untouched across Phases B–H.
- `src/core/profile_engine.cpp`: Only the user-approved atomic write fix (`MoveFileExW` with `MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH`) in Phase B; untouched across Phases C–H.
- `src/platform/win_platform.cpp`: Untouched across Phases B–H.
- Strictly offline desktop binary; copies/restores local session files and Windows Credential Manager entries without parsing tokens or patching IDE binaries.

## What Was Verified in Automated Tests (Linux Host)
- Core profile engine, atomic file persistence, rollback safety, and active vs. selected profile state (Tests 1–39).
- Quota history tracking, limit warnings (`<= 20%`), bucket trends, and account comparison (Tests 40–45).
- Task Recovery live search/filter, validated Export/Import, path-traversal blocking, and 6-class secret redaction (Tests 46–51).
- Bilingual EN/FA parity (199 keys) and Persian numeral/percentage formatting (Tests 52–54).
- Switch history audit log and unified metadata Backup/Restore with overwrite guard (Tests 55–59).
- Opt-in GitHub Release update checker (SemVer, HTTPS GitHub allowlist), corrupted JSON resilience, and read-only Git non-mutation (Tests 60–65).
- Official `agy usage --json` read-only CLI auto-quota reader, nested `modelGroups` JSON, text fallback, partial/Unknown preservation, missing CLI handling, and malformed output safety (Tests 66–71, including live agy command.data.groups[].buckets[] + ISO-8601 UTC reset_time).

## Items Requiring Manual Verification on Windows 11
- Live Win32 + GDI+ GUI rendering, RTL/LTR switching, and `Vazirmatn` font detection.
- Live `agy usage --json` execution against an installed Antigravity IDE CLI in `PATH`.
- Real Antigravity IDE account switching (`SnapshotSwap` / `IsolatedDataDir`) and rollback.
- NSIS Installer (`AntigravityQuickSwitcher-1.0.0-Setup.exe`) upgrade from `0.1.0` and clean uninstall preserving `%APPDATA%` user data.
