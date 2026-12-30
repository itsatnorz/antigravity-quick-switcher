# آنتی‌گراویتی کوییک سوئیچر — Antigravity Quick Switcher (v1.0.0)

[![CI](https://github.com/itsatnorz/antigravity-quick-switcher/actions/workflows/ci.yml/badge.svg)](https://github.com/itsatnorz/antigravity-quick-switcher/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/itsatnorz/antigravity-quick-switcher)](https://github.com/itsatnorz/antigravity-quick-switcher/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/itsatnorz/antigravity-quick-switcher/total)](https://github.com/itsatnorz/antigravity-quick-switcher/releases)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![Platform: Windows 10/11 x64](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-0078D4.svg)](#-نصب)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C.svg)](#️-ساخت-از-سورس)
[![Mentioned in Awesome Antigravity Plugins](https://img.shields.io/badge/Awesome-Antigravity%20Plugins-6366f1?logo=google&logoColor=white)](https://github.com/biTQ-m/awesome-antigravity-plugins)


🇮🇷 فارسی | [🇬🇧 English](README.en.md)

⬇️ [دانلود نصاب ویندوز](https://github.com/itsatnorz/antigravity-quick-switcher/releases/download/v1.0.0/AntigravityQuickSwitcher-1.0.0-Setup.exe) · [نسخه‌ی قابل‌حمل](https://github.com/itsatnorz/antigravity-quick-switcher/releases/download/v1.0.0/AntigravityQuickSwitcher.exe) · [همه‌ی فایل‌های ریلیز](https://github.com/itsatnorz/antigravity-quick-switcher/releases/tag/v1.0.0)

وسط کار بودم که سهمیه‌ی آنتی‌گراویتی تموم شد. اکانت دوم داشتم، ولی لاگ‌اوت و لاگین و پیدا کردن دوباره‌ی رشته‌ی کار، خودش یه پروژه‌ی جدا بود. این ابزار رو برای همین ساختم: سهمیه‌ی همه‌ی اکانت‌ها رو یه جا می‌بینی، بهترینش رو خودش پیشنهاد می‌ده و با یه کلیک سوییچ می‌کنی؛ پرامپت ادامه‌ی کارت هم آماده توی کلیپ‌بورده تا توی چت جدید پیست کنی و ادامه بدی.

با C++20 و Win32 خالص نوشته شده، نصابش فقط ۱٫۹۸ مگابایته و کاملاً آفلاین کار می‌کنه؛ نه Electron داره، نه تله‌متری. فقط ۶ فایل نشست مشخص و ورودی متناظرشون در Windows Credential Manager جابه‌جا می‌شن و جزئیات دقیقش توی SECURITY.md هست. رابطش فارسی راست‌چین و انگلیسیه و هر لحظه می‌تونی بینشون سوییچ کنی.

---

## 📸 اسکرین‌شات‌ها

| نمای سهمیه‌ها و بهترین اکانت | انتقال هوشمند و سوییچ یک‌کلیکه |
| :---: | :---: |
| ![نمای اصلی سهمیه‌ها و زمان ریست حساب‌ها](docs/screenshots/fa/main-quota.png) | ![پنجره انتقال هوشمند و سوییچ اکانت](docs/screenshots/fa/smart-handoff.png) |

**پرامپت آماده برای ادامه‌ی کار (Smart Handoff و چک‌پوینت‌ها):**

![پنجره بازیابی تسک و پرامپت آماده انتقال هوشمند](docs/screenshots/fa/handoff-prompt.png)

**اکستنشن نوار وضعیت Antigravity IDE** (نوار پایین ادیتور):

![پنل اکستنشن Companion و نمایش سهمیه در ادیتور](docs/screenshots/fa/ide-companion.png)

---

## ✨ چه کار می‌کند

- 🔄 **سوییچ اکانت**: دو حالت دارد. در **SnapshotSwap** (پیش‌فرض)، فقط ۶ فایل مجاز نشست محلی Antigravity IDE و ورودی متناظر در Windows Credential Manager (`credential.dpapi` رمزگذاری‌شده با DPAPI کاربر فعلی) با کامیت دومرحله‌ای `.prev` جابه‌جا می‌شوند. در **IsolatedDataDir**، هر حساب با پوشه‌ی `--user-data-dir` جدا اجرا می‌شود و فایلی بین پروفایل‌ها کپی نمی‌شود.
- 📊 **سهمیه و نمودار مصرف**: سهمیه‌ی هفتگی و ۵ ساعته هر دو جدا نمایش داده می‌شوند، با شمارش معکوس ریست و تاریخچه مصرف. کپی/پیست دستی از بخش Usage کار می‌کند؛ اگر `agy` CLI رسمی گوگل نصب باشد، همگام‌سازی محلی خودکار هم فعال می‌شود (حدود ۱۵ ثانیه پس از فعالیت).
- 🤝 **Smart Handoff و چک‌پوینت**: پوشه‌ی فعال، شاخه Git و فایل‌های تغییرکرده (یا در نبود Git، ۵ فایل اخیر) را می‌خواند. پرامپت ادامه کار را فقط در کلیپ‌بورد کپی می‌کند (**تزریقی به چت IDE انجام نمی‌شود**) و در بخش تسک‌ها نگه می‌دارد. راه‌اندازی اختیاری Git محلی با ۱ کلیک، اول تأیید می‌گیرد، الگوهای حساس (`.env`، `*.key`، `*.pem` و ...) را به `.gitignore` اضافه می‌کند و اگر فایل حساسی در Stage باشد متوقف می‌شود.
- 🧩 **افزونه‌ی Companion**: اکستنشن `.vsix` نوار وضعیت، حساب فعال و سهمیه‌ی باقی‌مانده را داخل Antigravity IDE نشان می‌دهد و سوئیچر را اجرا می‌کند. تنظیم `aqsCompanion.exePath` محدود به `machine` است و در Workspaceهای نامطمئن غیرفعال می‌شود.
- 🌐 **فارسی/انگلیسی**: رابط فارسی راست‌چین با فونت داخلی Vazirmatn و انگلیسی چپ‌چین، همراه با تم تیره و روشن.
- ⌨️ **میانبر و آیکون کنار ساعت**: با C++20/Win32 و GDI+ کامپایل شده، بنابراین نیازی به Electron، .NET یا Python نیست و **`winhttp.dll` لینک نشده** (هیچ درخواست HTTP بیرونی یا تله‌متری نمی‌فرستد). از System Tray و کلید میانبر سراسری `Ctrl+Alt+S` در دسترس است.
- 🛟 **بکاپ و Rollback**: پیش از هر سوییچ بکاپ خودکار می‌گیرد و ۱۰ نسخه آخر را نگه می‌دارد. اگر کپی یا اعتبارسنجی به خطا بخورد، وضعیت قبلی برمی‌گردد.

---

## 🧰 پیش‌نیازها

1. **ویندوز ۱۰ یا ۱۱ (۶۴ بیتی x64)** و نصب بودن **Antigravity IDE**.
2. *(اختیاری — برای همگام‌سازی خودکار سهمیه)* **Google Antigravity CLI (`agy`)**:
   جابه‌جایی حساب و کپی/پیست دستی بخش Usage نیازی به `agy` ندارد. برای همگام‌سازی خودکار، در PowerShell اجرا کنید:
   ```powershell
   irm https://antigravity.google/cli/install.ps1 | iex
   ```
   یا در Command Prompt (CMD):
   ```cmd
   curl -fsSL https://antigravity.google/cli/install.cmd -o install.cmd && install.cmd && del install.cmd
   ```
3. *(اختیاری)* **Git for Windows** برای نمایش شاخه/تغییرات و فعال‌سازی Git محلی.

---

## 📥 نصب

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
3. **هشدار Windows SmartScreen**: چون این پروژه گواهی پولی Authenticode ندارد، ممکن است ویندوز در اولین اجرا پیام *«Windows protected your PC»* نشان دهد. هش را با `SHA256SUMS.txt` تطبیق دهید (یا از سورس بیلد بگیرید) و سپس روی **More info -> Run anyway** کلیک کنید.

---

## 🔐 امنیت و Rollback

جزئیات دقیق فایل‌ها، محدودیت‌ها و عدم‌تضمین‌ها در [SECURITY.md](SECURITY.md) آمده است.

- **دسترسی NTFS محدود به مالک (Owner-Only ACL)**: پوشه‌های `profiles\` و `backups\` در `%LOCALAPPDATA%\AntigravityQuickSwitcher\` با DACL محافظت‌شده (`D:P`) فقط برای SID کاربر فعلی و `NT AUTHORITY\SYSTEM` محدود می‌شوند و دسترسی `BUILTIN\Administrators`، `Users`، `Everyone` و `Authenticated Users` حذف می‌شود.
- **بکاپ و Rollback**: پیش از هر جابه‌جایی، بکاپ خودکار گرفته می‌شود (۱۰ نسخه آخر نگه‌داری می‌شود) و اگر در کپی یا اعتبارسنجی خطایی رخ دهد، وضعیت قبلی برمی‌گردد.
- **آفلاین و بدون `winhttp.dll`**: باینری دسکتاپ توکن‌ها را پارس یا لاگ نمی‌کند، باینری‌های IDE را دستکاری نمی‌کند و هیچ تضمینی درباره سیاست سرویس‌های ثالث نمی‌دهد.
- **مسیر داده‌ها**:
  - فایل‌های برنامه (نصاب): `%LOCALAPPDATA%\Programs\Antigravity Quick Switcher\`
  - پروفایل‌ها، بکاپ‌ها، تنظیمات و چک‌پوینت‌ها: `%LOCALAPPDATA%\AntigravityQuickSwitcher\` (هنگام Uninstall حفظ می‌شوند مگر این‌که دستی حذفشان کنید)

---

## 🛠️ ساخت از سورس

این ابزار عمداً فقط برای **ویندوز ۱۰/۱۱ (۶۴ بیتی)** با APIهای بومی C++20، Win32، GDI+، DWM و Windows Credential Manager/DPAPI ساخته شده؛ macOS و Linux پشتیبانی نمی‌شوند.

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

## 🐛 گزارش مشکل

برنامه کاملاً آفلاین است و هیچ تله‌متری یا گزارشی به بیرون نمی‌فرستد. اگر به باگی برخوردید، آپدیت جدید IDE مشکلی ایجاد کرد یا ایده‌ای برای نسخه‌های بعدی داشتید، یک [Issue](https://github.com/itsatnorz/antigravity-quick-switcher/issues/new/choose) باز کنید یا در بخش [Discussions](https://github.com/itsatnorz/antigravity-quick-switcher/discussions) بنویسید.

---

## 📄 مجوز

منتشرشده تحت مجوز MIT — فایل [LICENSE](LICENSE) را ببینید.

---

🦆 بررسی‌شده توسط اردک مریخی · ابزارهای کوچک و صادقانه ویندوز از مریخ — ساخته‌ی [عطا (itsatnorz)](https://github.com/itsatnorz)

