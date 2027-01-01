# Hormoz Wave (موج هرمز) — ماد رادیو محلی چندکاناله و پادکست سفارشی (GTA VI / VODKA)

**Hormoz Wave** یک افزونه‌ی نیتیو C++ (`.asi`) برای اضافه کردن **چند کانال رادیویی محلی (FM)** و **آلبوم‌ها و پادکست‌های افزایشی در بخش درخواستی (On-Demand)** است؛ بدون نیاز به اکانت Spotify، بدون اجرای برنامه‌ی جانبی در پس‌زمینه و با پشتیبانی کامل از **زبان فارسی و انگلیسی**.

> **وضعیت نسخه:** `v0.9-beta` — مخصوص نسخه **`GTA6.Xbox.v1.0.2.1`** | تست‌شده روی **لانچر ودکا نسخه ۹ (`VODKA Launcher v9`)** و **ماد فارسی‌ساز `Poormaz`** (ویندوز ۶۴ بیتی)

---

## فهرست مطالب
- [معرفی و قابلیت‌های اصلی (فارسی)](#قابلیت‌های-اصلی-ماد-hormoz-wave)
- [ساختار پوشه‌ها و مدیریت کاور](#ساختار-پوشه‌ها-و-اولویت-کاورها)
- [آموزش نصب و راه‌اندازی](#آموزش-نصب-و-راه‌اندازی)
- [کلیدهای میانبر](#کلیدهای-میانبر)
- [بیلد از سورس‌کد](#بیلد-از-سورس‌کد)
- [مشکلات شناخته‌شده (نسخه بتا)](#مشکلات-شناخته‌شده-v09-beta)
- [English Documentation (SEO & Full Guide)](#english-documentation)

---

## قابلیت‌های اصلی ماد Hormoz Wave

- **رادیو محلی چندکاناله (Multi-Channel Local FM Radio):**
  - هر زیرپوشه داخل مسیر `Hormoz Wave\RADIO\` به‌صورت خودکار به یک **کانال رادیویی مستقل** روی چرخ رادیوی بازی تبدیل می‌شود.
  - پخش زنده و پیوسته با تعویض خودکار آهنگ‌ها و **جابه‌جایی سریع و پایدار** بین کانال‌های رادیویی و آلبوم‌های درخواستی (حتی بلافاصله بعد از پخش پادکست).
- **آلبوم‌ها و پادکست‌های افزایشی (Additive On-Demand Albums & Podcasts):**
  - هر زیرپوشه داخل `Hormoz Wave\ALBUM\` به‌عنوان یک **آلبوم یا پادکست جدید** کنار پادکست‌های اصلی بازی در بخش **درخواستی (On-Demand)** اضافه می‌شود — بدون حذف یا جایگزینی محتوای اصلی بازی.
  - نمایش لیست قسمت‌ها و پخش پیوسته و خودکار از یک قسمت به قسمت بعدی.
- **پشتیبانی هوشمند از کاور آلبوم و ایستگاه رادیویی:**
  - امکان قرار دادن **کاور ثابت** برای هر کانال رادیویی (`cover.jpg` یا `cover.png`).
  - خواندن خودکار **کاور داخلی (Embedded Album Art)** فایل‌های صوتی در صورت نبود کاور ثابت.
  - نمایش تصویر پیش‌فرض ماد (`default_cover.png`) در صورت نبود هیچ کاوری.
- **پشتیبانی کامل از متون فارسی و انگلیسی:**
  - خواندن متادیتای استاندارد فایل صوتی (عنوان آهنگ/قسمت و نام خواننده/سخنران/پادکستر) و **تست‌شده روی ماد فارسی‌ساز `Poormaz`**.
- **دیکودر نیتیو Windows Media Foundation:**
  - پشتیبانی مستقیم و سبک از فرمت‌های `MP3`, `FLAC`, `WAV`, `OGG`, `M4A`, `AAC` در داخل خود پردازش بازی.
- **بدون وابستگی جانبی:**
  - تمام موتور صوتی در یک فایل واحد `HormozWave.asi` قرار دارد و هیچ `.exe` پس‌زمینه یا اتصال اینترنتی نیاز ندارد.

---

## ساختار پوشه‌ها و اولویت کاورها

برای کانال‌های رادیویی (`RADIO\`):
1. اگر فایل `cover.jpg` یا `cover.png` داخل پوشه‌ی کانال باشد، به‌عنوان **کاور ثابت** آن ایستگاه نمایش داده می‌شود.
2. در غیر این صورت، **کاور داخلی** هر آهنگ در حال پخش نمایش داده می‌شود.
3. اگر آهنگ کاور داخلی نداشت، فایل `default_cover.png` در ریشه‌ی `Hormoz Wave\` استفاده می‌شود.

```text
<مسیر_بازی>\mods\
├── HormozWave.asi
└── Hormoz Wave\
    ├── default_cover.png
    ├── RADIO\
    │   ├── Persian Mix\
    │   │   ├── song1.mp3
    │   │   └── song2.mp3
    │   ├── RAP FM\
    │   │   └── track1.mp3
    │   └── SHOOTI FM\
    │       ├── cover.jpg        (اختیاری: لوگوی ثابت کانال)
    │       └── track1.mp3
    └── ALBUM\
        ├── My Album\
        │   ├── cover.jpg        (اختیاری: کاور آلبوم)
        │   ├── 01.mp3
        │   └── 02.mp3
        └── My Podcast\
            └── ep1.mp3
```

---

## آموزش نصب و راه‌اندازی
1. آخرین نسخه را از بخش **Releases** گیت‌هاب دانلود کنید (`HormozWave.asi` و `default_cover.png`).
2. فایل `HormozWave.asi` را در پوشه‌ی `mods\` بازی قرار دهید.
3. پوشه‌ی `mods\Hormoz Wave\` را بسازید و فایل `default_cover.png` را داخل آن بگذارید.
4. آهنگ‌ها و پادکست‌های دلخواهتان را طبق ساختار بالا در `RADIO\` و `ALBUM\` قرار دهید.
5. بازی را اجرا کنید (گزارش عملکرد ماد در `mods\Hormoz Wave\HormozWave.log` ذخیره می‌شود).

---

## کلیدهای میانبر
| کلید | عملکرد |
|---|---|
| `PgDn` | رفتن به آهنگ بعدی |
| `PgUp` | برگشت به آهنگ قبلی |
| `Home` | توقف / ادامه پخش (Pause / Resume) |
| `Ctrl + M` | باز کردن تنظیمات |

---

## بررسی سلامت فایل‌ها (Checksums — `v0.9-beta`)
برای اطمینان از اصلی و سالم بودن فایل‌های دانلودشده از بخش Releases:
- **SHA-256 (`HormozWave.asi`):** `9DB2B11CA89389DB22F95458AE5FCE9D5BCF8764BB67A1E92BEE07B116704713`
- **SHA-1 (`HormozWave.asi`):** `59BD8B4FE322276FF7A6E0A51BC3FF4CFA4E7576`
- **SHA-256 (`default_cover.png`):** `C64712CAACEE2F4CF07075727A0CEAA70ADC0687FE4CB4E93F573C8CB1BE1375`
- **SHA-1 (`default_cover.png`):** `EF4A3B10E0B08E6DFFA868DE49FE4513BA07C95F`

در PowerShell:
```powershell
Get-FileHash .\HormozWave.asi -Algorithm SHA256
```

---

## بیلد از سورس‌کد
پیش‌نیازها: **Windows 10/11 (x64)** و **Visual Studio 2022** به همراه ابزار *Desktop development with C++*.

```bat
build.bat
```
این اسکریپت به‌صورت خودکار مسیر Visual Studio را با `vswhere` پیدا می‌کند و فایل‌های `HormozWave.asi` و `test_cli.exe` را می‌سازد. برای تست کتابخانه صوتی بدون باز کردن بازی:
```bat
test_cli.exe "path\to\mods\Hormoz Wave"
```

---

## مشکلات شناخته‌شده (`v0.9-beta`)
- **وضعیت ظاهری کاشی در بخش `درخواستی`:** آلبوم‌های سفارشی صدا و لیست قسمت‌ها را به‌طور کامل و پیوسته پخش می‌کنند، اما به دلیل نگاشت داخلی هش استریم در موتور بازی، کاشی آلبوم سفارشی در ظاهر روی حالت `خاموش` (هاله خاکستری و بدون نوار پیشرفت بومی `L2`/`R2`) می‌ماند.
- **نسخه‌ی سازگار:** آفست‌های حافظه مخصوص نسخه **`GTA6.Xbox.v1.0.2.1`** است و روی **لانچر ودکا نسخه ۹ (`VODKA Launcher v9`)** و همراه با **ماد فارسی‌ساز `Poormaz`** تست شده است.

---

# English Documentation

**Hormoz Wave** is a native C++ (`.asi`) **GTA VI / VODKA custom local radio and additive On-Demand podcast mod**. It lets you add **multiple custom FM radio channels** and **extra On-Demand albums/podcasts** directly into the in-game radio wheel—with **no Spotify account**, **no background `.exe`**, and **native Persian & English metadata support**.

> **Release Status:** `v0.9-beta` — Built specifically for **`GTA6.Xbox.v1.0.2.1`** | Tested on **`VODKA Launcher v9`** and with the **`Poormaz` Persian translation mod** (Windows x64).

## Key Features
- **Multi-Channel Custom FM Radio (`Hormoz Wave/RADIO/`):**
  - Every subfolder in `RADIO/` becomes an independent station on the in-game radio wheel.
  - Synchronized live playback, automatic track advancement, and instant switching between custom FM stations and On-Demand albums.
- **Additive On-Demand Albums & Podcasts (`Hormoz Wave/ALBUM/`):**
  - Injects custom albums and podcast series into the On-Demand tab **alongside vanilla shows** without replacing built-in content.
  - Full episode lists (Persian and English titles) with continuous auto-advance playback.
- **Smart Cover Art System:**
  - Supports fixed station covers (`cover.jpg` / `cover.png`), embedded audio artwork (ID3/metadata), and a `default_cover.png` fallback.
- **Native Audio Decoding (Windows Media Foundation):**
  - Plays `MP3`, `FLAC`, `WAV`, `OGG`, `M4A`, and `AAC` directly in-process with zero external runtime dependencies.
- **Single-File Native Plugin:**
  - Just drop `HormozWave.asi` into your `mods/` folder—no companion launcher or internet connection needed.

## Installation
1. Download `HormozWave.asi` and `default_cover.png` from **Releases**.
2. Copy `HormozWave.asi` to `<game_dir>\mods\HormozWave.asi`.
3. Create `<game_dir>\mods\Hormoz Wave\` with `RADIO\` and `ALBUM\` subfolders and place `default_cover.png` in the root of `Hormoz Wave\`.
4. Add your own subfolders (stations/albums) and audio files, then launch the game.
5. Runtime logs are written to `mods\Hormoz Wave\HormozWave.log`.

## Hotkeys
| Key | Action |
|---|---|
| `PgDn` | Next track |
| `PgUp` | Previous track |
| `Home` | Pause / Resume |
| `Ctrl + M` | Open Settings UI |

## Building from Source
Requires **Windows 10/11 (x64)** and **Visual Studio 2022** (*Desktop development with C++* workload).
```bat
build.bat
```
Verify your local music/podcast library without launching the game:
```bat
test_cli.exe "path\to\mods\Hormoz Wave"
```

## Known Issues (`v0.9-beta`)
- **On-Demand tile visual state:** Custom albums play audio, list episodes, and auto-advance cleanly, but the native tile UI currently stays dimmed (without a native `L2`/`R2` progress bar under the custom album tile itself) due to internal stream-hash mapping in the game engine.
- **Compatibility:** Memory offsets target **`GTA6.Xbox.v1.0.2.1`** specifically; verified on **`VODKA Launcher v9`** alongside the **`Poormaz` Persian translation mod**.

## Disclaimer & License
This repository contains **source code only** — no copyrighted music, podcasts, or game binaries are included. Licensed under the [MIT License](LICENSE).

---
<sub>Keywords: Hormoz Wave, GTA 6 custom radio mod, GTA VI local radio, VODKA radio mod, custom podcast mod, On-Demand album mod, multi-channel FM radio ASI plugin, رادیو محلی فارسی, ماد رادیو GTA 6, پادکست سفارشی.</sub>
