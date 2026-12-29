# آنتی‌گراویتی کوییک سوئیچر — Antigravity Quick Switcher (v1.0.0)

[![CI](https://github.com/itsatnorz/antigravity-quick-switcher/actions/workflows/ci.yml/badge.svg)](https://github.com/itsatnorz/antigravity-quick-switcher/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![Platform: Windows 11 x64](https://img.shields.io/badge/Platform-Windows%2011%20x64-0078D4.svg)](#نصب)

🇮🇷 فارسی | [🇬🇧 English](README.en.md)

روی ویندوز ۱۱ بین اکانت‌های محلی **Antigravity IDE** جابه‌جا شوید، سهمیه هفتگی و ۵ ساعته هر اکانت را ببینید و موقع عوض کردن حساب، خلاصه پروژه فعلی را آماده در کلیپ‌بورد تحویل بگیرید.

با **C++20 / Win32 + GDI+** ساخته شده؛ بدون Electron، بدون تله‌متری و بدون ادعای اضافه. فقط به ۶ فایل نشست مشخص در allowlist و ورودی متناظر DPAPI دست می‌زند.

فارسی (راست‌چین با فونت Vazirmatn داخل باینری) و انگلیسی (چپ‌چین) از اول کنار هم درست کار می‌کنند.

---

## اسکرین‌شات‌های واقعی

| انتقال هوشمند و تم تیره | آمار زنده سهمیه و نمودار مصرف |
| :---: | :---: |
| ![پنجره انتقال هوشمند](docs/screenshots/smart-handoff.png) | ![پنجره آمار مصرف](docs/screenshots/analytics-dark.png) |

**اکستنشن نوار وضعیت Antigravity IDE** (نوار پایین ادیتور):

![نوار وضعیت اکستنشن IDE](docs/screenshots/ide-companion.png)

---

## دقیقاً چه کاری انجام می‌دهد

- **باینری کاملاً آفلاین Win32**: نوشته‌شده با C++20/Win32 و GDI+؛ بدون نیاز به Electron، .NET یا Python برای اجرا و **بدون لینک شدن `winhttp.dll`**. فایل اجرایی هیچ درخواست HTTP بیرونی یا تله‌متری ارسال نمی‌کند.
- **دو حالت جابه‌جایی حساب**:
  - **SnapshotSwap (پیش‌فرض)**: فقط فهرست مجاز ۶ فایل نشست محلی Antigravity IDE و ورودی متناظر در Windows Credential Manager (`credential.dpapi` رمزگذاری‌شده با DPAPI کاربر فعلی) را با کامیت دومرحله‌ای `.prev` و بازیابی تراکنشی (Rollback) جابه‌جا می‌کند.
  - **IsolatedDataDir**: اجرای Antigravity IDE با مسیر `--user-data-dir` مجزا برای هر حساب بدون کپی کردن فایل بین پروفایل‌ها.
- **پایش سهمیه هفتگی و ۵ ساعته**: نمودار و شمارش معکوس ریست جداگانه برای هر دو سهمیه با تاریخچه مصرف. هم با کپی/پیست دستی از بخش Usage کار می‌کند و هم با همگام‌سازی محلی خودکار از طریق `agy` CLI رسمی گوگل (حدود ۱۵ ثانیه پس از فعالیت).
- **انتقال هوشمند (Smart Handoff) و چک‌پوینت‌ها**: پروژه فعال، شاخه Git و فایل‌های تغییرکرده (یا ۵ فایل اخیر در صورت نبود Git) را می‌خواند، پرامپت ادامه کار را فقط در کلیپ‌بورد کپی می‌کند (**هیچ تزریقی به چت IDE انجام نمی‌شود**) و در بخش تسک‌ها ذخیره می‌کند. فعال‌سازی اختیاری Git محلی با ۱ کلیک ابتدا تأیید صریح می‌گیرد، الگوهای فایل‌های حساس (`.env`، `*.key`، `*.pem` و ...) را به `.gitignore` اضافه می‌کند و در صورت وجود فایل حساس در Stage متوقف می‌شود.
- **اکستنشن نوار وضعیت IDE (`.vsix`)**: نمایش حساب فعال و سهمیه در نوار پایین IDE و اجرای سریع سوئیچر (`aqsCompanion.exePath` محدود به `machine` است و در Workspaceهای نامطمئن غیرفعال می‌شود).
- **دوزبانه و سبک**: فارسی بومی (RTL با Vazirmatn داخلی) و انگلیسی (LTR)، تم تیره و روشن، System Tray و کلید میانبر سراسری `Ctrl+Alt+S`.

---

## پیش‌نیازها

1. **ویندوز ۱۰ یا ۱۱ (۶۴ بیتی x64)** و نصب بودن **Antigravity IDE**.
2. *(اختیاری — برای همگام‌سازی خودکار سهمیه)* **Google Antigravity CLI (`agy`)**:
   جابه‌جایی حساب و کپی/پیست دستی بخش Usage بدون `agy` هم کاملاً کار می‌کند. برای همگام‌سازی خودکار، در PowerShell اجرا کنید:
   ```powershell
   irm https://antigravity.google/cli/install.ps1 | iex
   ```
   یا در Command Prompt (CMD):
   ```cmd
   curl -fsSL https://antigravity.google/cli/install.cmd -o install.cmd && install.cmd && del install.cmd
   ```
3. *(اختیاری)* **Git for Windows** برای نمایش شاخه/تغییرات و فعال‌سازی Git محلی.

---

## نصب

### روش ۱: نصب یک‌خطی PowerShell (تأیید اجباری SHA-256)

```powershell
irm https://raw.githubusercontent.com/itsatnorz/antigravity-quick-switcher/main/install.ps1 | iex
```

اگر فایل `SHA256SUMS.txt` نباشد یا هش دانلودشده مطابقت نداشته باشد، `install.ps1` نصب را متوقف می‌کند (fail-closed). در اجرای فایل دانلودشده با پارامتر `-Portable` می‌توانید فقط نسخه قابل‌حمل `.exe` را دریافت کنید.

### روش ۲: دانلود مستقیم از GitHub Releases

1. فایل `AntigravityQuickSwitcher-1.0.0-Setup.exe` (یا نسخه قابل‌حمل `AntigravityQuickSwitcher.exe`) و فایل `SHA256SUMS.txt` را از صفحه [Releases (v1.0.0)](https://github.com/itsatnorz/antigravity-quick-switcher/releases/latest) دانلود کنید.
2. پیش از اجرا هش فایل را بررسی کنید:
   ```powershell
   Get-FileHash .\AntigravityQuickSwitcher-1.0.0-Setup.exe -Algorithm SHA256
   ```
3. **هشدار Windows SmartScreen**: چون این یک پروژه اوپن‌سورس مستقل بدون گواهی پولی Authenticode است، ممکن است ویندوز در اولین اجرا پیام *«Windows protected your PC»* نشان دهد. هش را با `SHA256SUMS.txt` تطبیق دهید (یا از سورس بیلد بگیرید) و سپس روی **More info -> Run anyway** کلیک کنید.

---

## امنیت، مسیر داده‌ها و Rollback

برای جزئیات دقیق فایل‌ها، محدودیت‌ها و عدم‌تضمین‌ها، [SECURITY.md](SECURITY.md) را بخوانید.

- **دسترسی NTFS محدود به مالک (Owner-Only ACL)**: پوشه‌های `profiles\` و `backups\` در `%LOCALAPPDATA%\AntigravityQuickSwitcher\` با DACL محافظت‌شده (`D:P`) فقط برای SID کاربر فعلی و `NT AUTHORITY\SYSTEM` محدود می‌شوند و دسترسی `BUILTIN\Administrators`، `Users`، `Everyone` و `Authenticated Users` حذف می‌شود.
- **بکاپ و Rollback**: پیش از هر جابه‌جایی، بکاپ خودکار گرفته می‌شود (۱۰ نسخه آخر نگه‌داری می‌شود) و در صورت بروز خطا در کپی یا اعتبارسنجی، وضعیت قبلی برگردانده می‌شود.
- **صفر `winhttp.dll`**: باینری دسکتاپ کاملاً آفلاین است؛ توکن‌ها پارس یا لاگ نمی‌شوند، باینری‌های IDE دستکاری نمی‌شوند و هیچ تضمینی درباره سیاست سرویس‌های ثالث داده نمی‌شود.
- **مسیر داده‌ها**:
  - فایل‌های برنامه (نصاب): `%LOCALAPPDATA%\Programs\Antigravity Quick Switcher\`
  - پروفایل‌ها، بکاپ‌ها، تنظیمات و چک‌پوینت‌ها: `%LOCALAPPDATA%\AntigravityQuickSwitcher\` (هنگام Uninstall حفظ می‌شوند مگر این‌که دستی حذفشان کنید)

---

## درباره ویندوز ۱۱ (C++20 / Win32)

این ابزار عمداً فقط برای **ویندوز ۱۰/۱۱ (۶۴ بیتی)** و با APIهای بومی Win32، GDI+، DWM و Windows Credential Manager/DPAPI ساخته شده است تا سبک و بدون وابستگی جانبی باشد. macOS و Linux پشتیبانی نمی‌شوند.

---

## ساخت از سورس

روی اوبونتو/دبیان (یا WSL2) با `g++`، `g++-mingw-w64-x86-64`، `nsis` و `python3`:

```bash
sudo apt-get update && sudo apt-get install -y g++ g++-mingw-w64-x86-64 nsis python3
bash build_windows.sh
```

این اسکریپت `scripts/check_release_integrity.py` را اجرا می‌کند، `build/AntigravityQuickSwitcher.exe` را کامپایل می‌کند، ۱۰۶ تست رگرسیون C++ را اجرا می‌کند، `.vsix` و نصاب NSIS را می‌سازد و `build/SHA256SUMS.txt` را تولید می‌کند.

برای اجرای تست خودکار روی ویندوز ۱۱:

```powershell
powershell -ExecutionPolicy Bypass -File scripts/verify_windows_ui.ps1 -BuildDir build -RequireAllArtifacts -TestSilentInstaller
```

---

## گزارش مشکل و پیشنهاد

این برنامه کاملاً آفلاین است و هیچ تله‌متری یا گزارشی به بیرون نمی‌فرستد. اگر به باگی برخوردید، آپدیت جدید IDE مشکلی ایجاد کرد یا ایده‌ای برای نسخه‌های بعدی دارید، یک [Issue](https://github.com/itsatnorz/antigravity-quick-switcher/issues/new/choose) باز کنید یا در بخش [Discussions](https://github.com/itsatnorz/antigravity-quick-switcher/discussions) بنویسید.

---

## مجوز

منتشرشده تحت مجوز MIT — فایل [LICENSE](LICENSE) را ببینید.

---

🦆 بررسی‌شده توسط اردک مریخی · ابزارهای کوچک و صادقانه ویندوز از مریخ — ساخته [عطا (itsatnorz)](https://github.com/itsatnorz)
