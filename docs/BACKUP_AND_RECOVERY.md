# Backup & Recovery Guide / راهنمای پشتیبان‌گیری و بازیابی

## Storage Layout (Windows 11)

All Quick Switcher data is stored locally under your Windows user profile (no administrator permissions required):

```text
%LOCALAPPDATA%\AntigravityQuickSwitcher\
├── config.json                 # Language, paths, switch mode, profile list, last selected ID
├── switcher.log                # Redacted diagnostic log (never contains tokens or passwords)
├── profiles\
│   ├── acct_1\
│   │   ├── manifest.json       # Schema version, timestamp, file sizes, CRC32 checksums
│   │   ├── credential.dpapi    # Optional Windows DPAPI-encrypted Credential Manager snapshot
│   │   └── files\              # Session files (state.vscdb, storage.json, Local State, etc.)
│   └── acct_2\
├── backups\
│   ├── pre_switch_YYYYMMDD_HHMMSS_acct_1\
│   ├── pre_save_YYYYMMDD_HHMMSS_acct_1\
│   └── manual_backup\
└── isolated_userdata\          # Used only when "Isolated --user-data-dir" mode is enabled
```

## Automatic Safety Guarantees

1. **Process Lock Guard**: Quick Switcher refuses to capture or restore session files while `Antigravity IDE.exe` or `Antigravity.exe` is running. During a switch, it requests a graceful window close (`WM_CLOSE`) and waits for processes to exit before touching any files.
2. **Mandatory Pre-Switch Backup**: Every Snapshot Swap creates a unique timestamped backup (`pre_switch_YYYYMMDD_HHMMSS_<profile>`) in `backups\` before writing any file to `%APPDATA%\Antigravity IDE`.
3. **No Silent Overwrites**:
   - Automatic backups append collision counters (`_1`, `_2`, ...) so prior backups are never overwritten.
   - Manual backups (`manual_backup`) and overwriting an existing profile snapshot require explicit **Yes/No** user confirmation.
4. **Integrity Validation Before Restore**: Before restoring a profile or backup, Quick Switcher verifies:
   - `manifest.json` parses cleanly.
   - Every recorded file exists, matches its recorded byte size, and matches its CRC32 checksum.
   - `User/globalStorage/state.vscdb` starts with the valid 16-byte `"SQLite format 3\0"` header.
   - `credential.dpapi` (when present) matches its recorded size and CRC32 checksum.
5. **Automatic Rollback**: If any file copy or Credential Manager restore fails mid-switch, Quick Switcher automatically restores the `pre_switch_*` backup taken moments earlier and reports the rollback status.

## How to Recover a Previous Profile

### Method 1: One-Click Recovery via Settings (Recommended)
1. Close **Antigravity IDE** completely.
2. Open **Antigravity Quick Switcher 3.0** and click **Settings** (**تنظیمات**).
3. Under **Available Local Backups**, select the timestamped backup you want to restore (newest entries appear at the top).
4. Click **Restore Selected Backup** (**بازیابی پشتیبان انتخاب‌شده**).
5. Launch **Antigravity IDE** and verify your active account and workspace state.

### Method 2: Manual File Recovery
1. Close **Antigravity IDE** completely.
2. Open **Settings** -> **Open Backups Folder** (or open `%LOCALAPPDATA%\AntigravityQuickSwitcher\backups\`).
3. Open the desired backup folder -> `files\`.
4. Copy its contents back into `%APPDATA%\Antigravity IDE\`, removing any leftover `state.vscdb-wal` and `state.vscdb-shm` files if present.

---

## راهنمای سریع بازیابی (فارسی)

- پیش از هر بار تغییر حساب، یک نسخه پشتیبان زمان‌دار در مسیر `%LOCALAPPDATA%\AntigravityQuickSwitcher\backups\` ذخیره می‌شود و هیچ نسخه پشتیبانی بدون تأیید کاربر بازنویسی نمی‌شود.
- برای بازیابی، ابتدا **Antigravity IDE** را ببندید، وارد **تنظیمات** شوید، نسخه پشتیبان مورد نظر را از فهرست انتخاب کنید و دکمه **بازیابی پشتیبان انتخاب‌شده** را بزنید.
- در صورت بروز خطا در حین تغییر حساب، برنامه به‌صورت خودکار پروفایل قبلی را از آخرین پشتیبان بازیابی می‌کند.
