# Security Policy

## Supported Versions

| Version | Supported |
| ------- | --------- |
| 1.0.x   | Yes       |
| < 1.0.0 | No        |

## Security Model & Honest Disclosure

Antigravity Quick Switcher is a **local-first, offline** Windows desktop utility for managing multiple local Antigravity IDE profiles.

### What the application DOES touch
- **SnapshotSwap mode** copies and restores a strict allowlist of 6 local Antigravity IDE session files (`User/globalStorage/state.vscdb`, `User/globalStorage/state.vscdb-wal`, `User/globalStorage/state.vscdb-shm`, `User/globalStorage/storage.json`, `Local State`, `Network/Cookies`) plus matching local Windows Credential Manager entries for Antigravity IDE (`credential.dpapi`, protected with Windows DPAPI `CryptProtectData` for the current user).
- **IsolatedDataDir mode** launches Antigravity IDE with a separate `--user-data-dir` per profile without copying files across profiles.
- **Profile & backup directories** under `%LOCALAPPDATA%\AntigravityQuickSwitcher\` are created with owner-only NTFS ACLs (`apply_owner_only_acl`), and automatic pre-switch backups are pruned to the newest 10 entries.
- **Note on at-rest protection**: `credential.dpapi` is encrypted with Windows DPAPI (CurrentUser scope). Copied session files (`state.vscdb`, `Cookies`) are protected by the user's owner-only NTFS directory ACL, not full-file DPAPI re-encryption.

### What the application DOES NOT do
- Does **not** parse, decode, log, or extract OAuth tokens or cookies.
- Does **not** patch or modify Antigravity IDE binaries.
- Does **not** inject text into Antigravity IDE chat (Smart Handoff copies the Resume Prompt to the clipboard only).
- Does **not** send telemetry or make outbound HTTP requests from the desktop binary (`WinHttp` is not linked; `AntigravityQuickSwitcher.exe` is strictly offline).
- **No policy guarantee**: We make no guarantee regarding third-party service terms or account policies. Use responsibly with your own accounts.

### Integrity & Safety Controls
- **Path & ID containment**: Profile IDs are strictly validated (`[A-Za-z0-9_-]`, length 1–64, rejecting Windows reserved device names). Symlinks and NTFS reparse points are rejected before snapshot reads, restores, or deletions.
- **Transactional restore with rollback**: Restoring a snapshot verifies the manifest allowlist, SQLite header magic, and CRC32 corruption checksums (note: CRC32 detects accidental file corruption, not cryptographic tampering), re-checks that Antigravity IDE is not running right before mutating live files, stages a live rollback folder, cleans absent tracked files/credentials, and rolls back automatically on write failure.
- **Safe local Git setup**: 1-Click Local Git asks for explicit confirmation, verifies `git` is installed before modifying `.gitignore`, adds secret ignore patterns (`.env`, `*.pem`, `*.key`, `credentials.json`, etc.), runs Git with `-c core.hooksPath=NUL -c core.fsmonitor=false --no-optional-locks`, and aborts the baseline commit if sensitive filenames are staged.
- **IDE Companion Extension**: `aqsCompanion.exePath` is restricted to `machine` scope (untrusted workspaces cannot override it), only allows `AntigravityQuickSwitcher.exe`, and validates `profileId` before forwarding `--focus-account`.
- **Release verification**: Official releases publish `SHA256SUMS.txt` and GitHub Build Provenance Attestations. `install.ps1` enforces fail-closed SHA-256 verification.

## Reporting a Vulnerability

Please report security issues privately via GitHub Security Advisories or by opening a private issue/contact with the repository maintainer. Include reproduction steps, affected version, and impact. We will acknowledge reports within 72 hours.
