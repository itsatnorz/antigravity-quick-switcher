<div dir="rtl">

# آنتی‌گراویتی کوییک سوئیچر — Antigravity Quick Switcher (v1.0.0)

> **سبک و بومی ویندوز، بدون داشبورد سنگین و بدون دست‌کاری توکن:** فقط فایل‌های نشست خود Antigravity را میان حساب‌هایی که خودتان واردشان شده‌اید جابه‌جا می‌کند؛ توکنی خوانده، تجزیه یا ذخیره نمی‌شود و تعویض خودکاری در کار نیست.

<div dir="rtl" align="right">

[![CI](https://github.com/itsatnorz/antigravity-quick-switcher/actions/workflows/ci.yml/badge.svg)](https://github.com/itsatnorz/antigravity-quick-switcher/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/itsatnorz/antigravity-quick-switcher)](https://github.com/itsatnorz/antigravity-quick-switcher/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/itsatnorz/antigravity-quick-switcher/total)](https://github.com/itsatnorz/antigravity-quick-switcher/releases)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![Platform: Windows 10/11 x64](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-0078D4.svg)](#-نصب)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C.svg)](#️-ساخت-از-سورس)
<p align="center"><img src="docs/demo-fa.gif" alt="نمایش" width="360"></p>[![Mentioned in Awesome Antigravity Plugins](https://img.shields.io/badge/Awesome-Antigravity%20Plugins-6366f1?logo=google&logoColor=white)](https://github.com/biTQ-m/awesome-antigravity-plugins)

🇮🇷 فارسی | [🇬🇧 English](README.en.md)

⬇️ [دانلود نصاب ویندوز](https://github.com/itsatnorz/antigravity-quick-switcher/releases/download/v1.0.0/AntigravityQuickSwitcher-1.0.0-Setup.exe) · [نسخه‌ی قابل‌حمل](https://github.com/itsatnorz/antigravity-quick-switcher/releases/download/v1.0.0/AntigravityQuickSwitcher.exe) · [همه‌ی فایل‌های ریلیز](https://github.com/itsatnorz/antigravity-quick-switcher/releases/tag/v1.0.0)

</div>

وسط کار بودم که سهمیه‌ی آنتی‌گراویتی تموم شد. اکانت دوم داشتم، ولی لاگ‌اوت و لاگین و پیدا کردن دوباره‌ی رشته‌ی کار، خودش یه پروژه‌ی جدا بود. این ابزار رو برای همین ساختم: سهمیه‌ی همه‌ی اکانت‌ها رو یه جا می‌بینی، بهترینش رو خودش پیشنهاد می‌ده و با یه کلیک سوییچ می‌کنی؛ پرامپت ادامه‌ی کارت هم آماده توی کلیپ‌بورده تا توی چت جدید پیست کنی و ادامه بدی.

با C++20 و Win32 خالص نوشته شده، نصابش فقط ۱٫۹۸ مگابایته و کاملاً آفلاین کار می‌کنه؛ نه Electron داره، نه تله‌متری. فقط ۶ فایل نشست مشخص و ورودی متناظرشون در Windows Credential Manager جابه‌جا می‌شن و جزئیات دقیقش توی <bdi dir="ltr">SECURITY.md</bdi> هست. رابطش فارسی راست‌چین و انگلیسیه و هر لحظه می‌تونی بینشون سوییچ کنی.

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

- 🔄 **سوییچ اکانت**: دو حالت دارد. در **SnapshotSwap** (پیش‌فرض)، فقط ۶ فایل مجاز نشست محلی Antigravity IDE و ورودی متناظر در Windows Credential Manager (<bdi dir="ltr"><code dir="ltr">credential.dpapi</code></bdi> رمزگذاری‌شده با DPAPI کاربر فعلی) با کامیت دومرحله‌ای <bdi dir="ltr"><code dir="ltr">.prev</code></bdi> جابه‌جا می‌شوند. در **IsolatedDataDir**، هر حساب با پوشه‌ی <bdi dir="ltr"><code dir="ltr">--user-data-dir</code></bdi> جدا اجرا می‌شود و فایلی بین پروفایل‌ها کپی نمی‌شود.
- 📊 **سهمیه و نمودار مصرف**: سهمیه‌ی هفتگی و ۵ ساعته هر دو جدا نمایش داده می‌شوند، با شمارش معکوس ریست و تاریخچه مصرف. کپی/پیست دستی از بخش Usage کار می‌کند؛ اگر <bdi dir="ltr"><code dir="ltr">agy</code></bdi> CLI رسمی گوگل نصب باشد، همگام‌سازی محلی خودکار هم فعال می‌شود (حدود ۱۵ ثانیه پس از فعالیت).
- 🤝 **Smart Handoff و چک‌پوینت**: پوشه‌ی فعال، شاخه Git و فایل‌های تغییرکرده (یا در نبود Git، ۵ فایل اخیر) را می‌خواند. پرامپت ادامه کار را فقط در کلیپ‌بورد کپی می‌کند (**تزریقی به چت IDE انجام نمی‌شود**) و در بخش تسک‌ها نگه می‌دارد. راه‌اندازی اختیاری Git محلی با ۱ کلیک، اول تأیید می‌گیرد، الگوهای حساس (<bdi dir="ltr"><code dir="ltr">.env</code></bdi>، <bdi dir="ltr"><code dir="ltr">&#42;.key</code></bdi>، <bdi dir="ltr"><code dir="ltr">&#42;.pem</code></bdi> و ...) را به <bdi dir="ltr"><code dir="ltr">.gitignore</code></bdi> اضافه می‌کند و اگر فایل حساسی در Stage باشد متوقف می‌شود.
🧩 اکستنشن Companion: [نصب از VS Code Marketplace](https://marketplace.visualstudio.com/items?itemName=antigravity-quick-switcher.antigravity-quick-switcher-companion)
- 🧩 **افزونه‌ی Companion**: اکستنشن <bdi dir="ltr"><code dir="ltr">.vsix</code></bdi> نوار وضعیت، حساب فعال و سهمیه‌ی باقی‌مانده را داخل Antigravity IDE نشان می‌دهد و سوئیچر را اجرا می‌کند. تنظیم <bdi dir="ltr"><code dir="ltr">aqsCompanion.exePath</code></bdi> محدود به <bdi dir="ltr"><code dir="ltr">machine</code></bdi> است و در Workspaceهای نامطمئن غیرفعال می‌شود.
- 🌐 **فارسی/انگلیسی**: رابط فارسی راست‌چین با فونت داخلی Vazirmatn و انگلیسی چپ‌چین، همراه با تم تیره و روشن.
- ⌨️ **میانبر و آیکون کنار ساعت**: با C++20/Win32 و GDI+ کامپایل شده، بنابراین نیازی به Electron، <bdi dir="ltr">.NET</bdi> یا Python نیست و **<bdi dir="ltr"><code dir="ltr">winhttp.dll</code></bdi> لینک نشده** (هیچ درخواست HTTP بیرونی یا تله‌متری نمی‌فرستد). از System Tray و کلید میانبر سراسری <bdi dir="ltr"><code dir="ltr">Ctrl+Alt+S</code></bdi> در دسترس است.
- 🛟 **بکاپ و Rollback**: پیش از هر سوییچ بکاپ خودکار می‌گیرد و ۱۰ نسخه آخر را نگه می‌دارد. اگر کپی یا اعتبارسنجی به خطا بخورد، وضعیت قبلی برمی‌گردد.

---

## 🧰 پیش‌نیازها

۱. **ویندوز ۱۰ یا ۱۱ (۶۴ بیتی x64)** و نصب بودن **Antigravity IDE**.

۲. *(اختیاری — برای همگام‌سازی خودکار سهمیه)* **Google Antigravity CLI (<bdi dir="ltr"><code dir="ltr">agy</code></bdi>)**: جابه‌جایی حساب و کپی/پیست دستی بخش Usage نیازی به <bdi dir="ltr"><code dir="ltr">agy</code></bdi> ندارد. برای همگام‌سازی خودکار، در PowerShell اجرا کنید:

<div dir="ltr">

```powershell
irm https://antigravity.google/cli/install.ps1 | iex
```

</div>

یا در Command Prompt (CMD):

<div dir="ltr">

```cmd
curl -fsSL https://antigravity.google/cli/install.cmd -o install.cmd && install.cmd && del install.cmd
```

</div>

۳. *(اختیاری)* **Git for Windows** برای نمایش شاخه/تغییرات و فعال‌سازی Git محلی.

---

## 📥 نصب

### روش ۱: نصب یک‌خطی PowerShell (تأیید اجباری SHA-256)

<div dir="ltr">

```powershell
irm https://raw.githubusercontent.com/itsatnorz/antigravity-quick-switcher/main/install.ps1 | iex
```

</div>

اگر فایل <bdi dir="ltr"><code dir="ltr">SHA256SUMS.txt</code></bdi> نباشد یا هش دانلودشده مطابقت نداشته باشد، <bdi dir="ltr"><code dir="ltr">install.ps1</code></bdi> نصب را متوقف می‌کند (fail-closed). در اجرای فایل دانلودشده با پارامتر <bdi dir="ltr"><code dir="ltr">-Portable</code></bdi> می‌توانید فقط نسخه قابل‌حمل <bdi dir="ltr"><code dir="ltr">.exe</code></bdi> را دریافت کنید.

### روش ۲: دانلود مستقیم از GitHub Releases

۱. فایل <bdi dir="ltr"><code dir="ltr">AntigravityQuickSwitcher-1.0.0-Setup.exe</code></bdi> (یا نسخه قابل‌حمل <bdi dir="ltr"><code dir="ltr">AntigravityQuickSwitcher.exe</code></bdi>) و فایل <bdi dir="ltr"><code dir="ltr">SHA256SUMS.txt</code></bdi> را از صفحه [Releases (v1.0.0)](https://github.com/itsatnorz/antigravity-quick-switcher/releases/latest) دانلود کنید.

۲. پیش از اجرا هش فایل را بررسی کنید:

<div dir="ltr">

```powershell
Get-FileHash .\AntigravityQuickSwitcher-1.0.0-Setup.exe -Algorithm SHA256
```

</div>

۳. **هشدار Windows SmartScreen**: چون این پروژه گواهی پولی Authenticode ندارد، ممکن است ویندوز در اولین اجرا پیام *«Windows protected your PC»* نشان دهد. هش را با <bdi dir="ltr"><code dir="ltr">SHA256SUMS.txt</code></bdi> تطبیق دهید (یا از سورس بیلد بگیرید) و سپس روی **More info -> Run anyway** کلیک کنید.

---

## 🔐 امنیت و Rollback

> **یک نکته‌ی شفاف درباره‌ی جابه‌جایی حساب:** این برنامه فقط فایل‌های سشن محلی خود Antigravity را بین حساب‌های خودتان جابه‌جا می‌کند، کاملاً آفلاین و بدون دستکاری توکن؛ هیچ‌چیز خودکار نیست. با این حال ضدبن نیست: تصمیم درباره‌ی اجرای قوانین با گوگل است و هیچ‌کس نمی‌تواند تضمین کند حسابی هیچ‌وقت محدود نمی‌شود. تا امروز کسی گزارش بن شدن با استفاده از آن نداده است؛ با حساب‌های خودتان و با مسئولیت خودتان استفاده کنید.

جزئیات دقیق فایل‌ها، محدودیت‌ها و عدم‌تضمین‌ها در [SECURITY.md](SECURITY.md) آمده است.

- **دسترسی NTFS محدود به مالک (Owner-Only ACL)**: پوشه‌های <bdi dir="ltr"><code dir="ltr">profiles&#92;</code></bdi> و <bdi dir="ltr"><code dir="ltr">backups&#92;</code></bdi> در <bdi dir="ltr"><code dir="ltr">%LOCALAPPDATA%&#92;AntigravityQuickSwitcher&#92;</code></bdi> با DACL محافظت‌شده (<bdi dir="ltr"><code dir="ltr">D:P</code></bdi>) فقط برای SID کاربر فعلی و <bdi dir="ltr"><code dir="ltr">NT AUTHORITY&#92;SYSTEM</code></bdi> محدود می‌شوند و دسترسی <bdi dir="ltr"><code dir="ltr">BUILTIN&#92;Administrators</code></bdi>، <bdi dir="ltr"><code dir="ltr">Users</code></bdi>، <bdi dir="ltr"><code dir="ltr">Everyone</code></bdi> و <bdi dir="ltr"><code dir="ltr">Authenticated Users</code></bdi> حذف می‌شود.
- **بکاپ و Rollback**: پیش از هر جابه‌جایی، بکاپ خودکار گرفته می‌شود (۱۰ نسخه آخر نگه‌داری می‌شود) و اگر در کپی یا اعتبارسنجی خطایی رخ دهد، وضعیت قبلی برمی‌گردد.
- **آفلاین و بدون <bdi dir="ltr"><code dir="ltr">winhttp.dll</code></bdi>**: باینری دسکتاپ توکن‌ها را پارس یا لاگ نمی‌کند، باینری‌های IDE را دستکاری نمی‌کند و هیچ تضمینی درباره سیاست سرویس‌های ثالث نمی‌دهد.
- **مسیر داده‌ها**:
  - فایل‌های برنامه (نصاب): <bdi dir="ltr"><code dir="ltr">%LOCALAPPDATA%&#92;Programs&#92;Antigravity Quick Switcher&#92;</code></bdi>
  - پروفایل‌ها، بکاپ‌ها، تنظیمات و چک‌پوینت‌ها: <bdi dir="ltr"><code dir="ltr">%LOCALAPPDATA%&#92;AntigravityQuickSwitcher&#92;</code></bdi> (هنگام Uninstall حفظ می‌شوند مگر این‌که دستی حذفشان کنید)

---

## 🛠️ ساخت از سورس

این ابزار عمداً فقط برای **ویندوز ۱۰/۱۱ (۶۴ بیتی)** با APIهای بومی C++20، Win32، GDI+، DWM و Windows Credential Manager/DPAPI ساخته شده؛ macOS و Linux پشتیبانی نمی‌شوند.

روی اوبونتو/دبیان (یا WSL2) با <bdi dir="ltr"><code dir="ltr">g++</code></bdi>، <bdi dir="ltr"><code dir="ltr">g++-mingw-w64-x86-64</code></bdi>، <bdi dir="ltr"><code dir="ltr">nsis</code></bdi> و <bdi dir="ltr"><code dir="ltr">python3</code></bdi>:

<div dir="ltr">

```bash
sudo apt-get update && sudo apt-get install -y g++ g++-mingw-w64-x86-64 nsis python3
bash build_windows.sh
```

</div>

این اسکریپت <bdi dir="ltr"><code dir="ltr">scripts/check_release_integrity.py</code></bdi> را اجرا می‌کند، <bdi dir="ltr"><code dir="ltr">build/AntigravityQuickSwitcher.exe</code></bdi> را کامپایل می‌کند، ۱۰۶ تست رگرسیون C++ را اجرا می‌کند، <bdi dir="ltr"><code dir="ltr">.vsix</code></bdi> و نصاب NSIS را می‌سازد و <bdi dir="ltr"><code dir="ltr">build/SHA256SUMS.txt</code></bdi> را تولید می‌کند.

برای اجرای تست خودکار روی ویندوز ۱۱:

<div dir="ltr">

```powershell
powershell -ExecutionPolicy Bypass -File scripts/verify_windows_ui.ps1 -BuildDir build -RequireAllArtifacts -TestSilentInstaller
```

</div>

---

## 🐛 گزارش مشکل

برنامه کاملاً آفلاین است و هیچ تله‌متری یا گزارشی به بیرون نمی‌فرستد. اگر به باگی برخوردید، آپدیت جدید IDE مشکلی ایجاد کرد یا ایده‌ای برای نسخه‌های بعدی داشتید، یک [Issue](https://github.com/itsatnorz/antigravity-quick-switcher/issues/new/choose) باز کنید یا در بخش [Discussions](https://github.com/itsatnorz/antigravity-quick-switcher/discussions) بنویسید.

---

## 📄 مجوز

منتشرشده تحت مجوز MIT — فایل [LICENSE](LICENSE) را ببینید.

---

🦆 بررسی‌شده توسط اردک مریخی · ابزارهای کوچک و صادقانه ویندوز از مریخ — ساخته‌ی [عطا (itsatnorz)](https://github.com/itsatnorz)

</div>

