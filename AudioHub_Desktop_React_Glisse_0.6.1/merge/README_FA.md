# Audio Hub Desktop · React + Glisse

این شاخه، بازنویسی دسکتاپ Audio Hub از Qt/PySide6 به React/TypeScript و Tauri 2 است. نسخهٔ Qt در پوشهٔ `../desktop_app` دست‌نخورده باقی مانده و تا زمان تأیید کامل نسخهٔ جدید نقش نسخهٔ مرجع و بازگشت امن را دارد.

## فناوری‌ها

- React 19 + TypeScript + Vite
- Glisse 1.0.2 به‌عنوان کتابخانهٔ واقعی کنترل‌های Liquid Glass
- Tauri 2 برای پوستهٔ دسکتاپ ویندوز
- Rust + `serialport` برای USB CDC و خواندن/نوشتن سریال خارج از Thread رابط
- `lucide-react` برای آیکن‌ها

Glisse از پکیج `glisse` نصب و Import می‌شود. دکمه، اسلایدر، Switch، Select، Segmented Control، Toolbar، Sidebar، Progress و Glass از خود کتابخانه هستند. CSS پروژه فقط چیدمان و زمینهٔ برنامه را کنترل می‌کند و متریال Glisse را با `backdrop-filter` یا border/shadow دست‌ساز بازسازی نمی‌کند.

## پیش‌نیازهای ویندوز

- Windows 10 یا 11 با WebView2 Runtime
- Node.js نسخهٔ 20 یا جدیدتر
- Rust stable با MSVC toolchain
- Visual Studio Build Tools با C++ Desktop workload

## اجرای برنامه

در PowerShell از همین پوشه:

```powershell
npm install
npm run tauri:dev
```

برای اجرای نسخهٔ وب/پیش‌نمایش (بدون دسترسی سخت‌افزاری COM):

```powershell
npm run dev
```

در مرورگر، دکمهٔ **Demo mode** شبیه‌ساز محلی AHPC را فعال می‌کند. ارتباط واقعی USB Serial فقط در پوستهٔ Tauri دسکتاپ در دسترس است.

## ساخت Installer

```powershell
npm run tauri:build
```

خروجی‌های NSIS/MSI در `src-tauri/target/release/bundle/` ساخته می‌شوند.

## انتقال تنظیمات Qt قدیمی

برای حفظ تنظیمات نصب قبلی:

1. PowerShell را در ریشهٔ پروژهٔ قدیمی باز کن.
2. اسکریپت Export را با همان محیط Python که PySide6 در آن نصب است اجرا کن:

```powershell
python .\desktop_react\scripts\export_qsettings.py -o .\audiohub-qt-migration.json
```

3. در برنامهٔ React وارد **Desktop Settings** شو و **Import Qt settings** را بزن.
4. فایل `audiohub-qt-migration.json` را انتخاب کن.

این انتقال تنظیمات دسکتاپ، پروفایل‌های Designer، ویجت‌های سفارشی و Widget Board را منتقل می‌کند. فایل QSettings قدیمی تغییر داده نمی‌شود.

## پروتکل و سخت‌افزار

- قرارداد ارتباطی: AHPC v1، خط‌محور UTF-8/ASCII و 115200 baud
- درخواست دوره‌ای `AHPC/1|GET` هر 850ms
- فرمان‌های پخش، Seek مرحله‌ای، تنظیمات دستگاه و RGB مطابق parser فعلی Firmware
- پورت سریال در Rust با timeout کوتاه خوانده می‌شود تا UI قفل نشود
- Firmware و کد دو برد ESP32 در این مهاجرت تغییر نکرده‌اند

محدودیت‌های واقعی Firmware حفظ شده‌اند: AHPC v1 فرمانی برای انتقال چیدمان Designer یا اجرای Widget سفارشی روی نمایشگر ندارد. بنابراین Designer فقط Preview/پروفایل محلی است و Add to Device صرفاً عنصر را به ویرایشگر اضافه می‌کند؛ Live Sync ادعا نمی‌شود.

## وضعیت انتقال

### منتقل‌شده در این شاخه

- پوستهٔ React، Navigation، Toolbar و Sidebar با اجزای واقعی Glisse
- تنظیمات دسکتاپ با نگهداری محلی و Import/Reset
- Music Player، کنترل‌های پخش، حجم، متادیتا، کاور خودکار iTunes و انتخاب دستی کاور برای هر ترک
- ارتباط COM در Tauri/Rust و parser رویدادهای AHPC v1
- شبیه‌ساز محلی Demo
- Device Settings برای backlight، theme و فونت‌ها
- RGB Studio و کنترل پروفایل RGB
- Designer نمایشگر 320×240 با Grid snapping در هر دو محور، 8 دستگیرهٔ Resize، ترتیب لایه‌ها، Duplicate/Delete، Undo/Redo و پروفایل‌ها
- Widget Library، Custom Widget Schema و Widget Board زندهٔ دسکتاپ
- Diagnostics، اسکن پورت، PING/GET، لاگ و Export لاگ
- تست‌های واحد برای parser پروتکل، نرمال‌سازی Layout و Settings

### هنوز نیازمند تکمیل/تأیید روی ویندوز

- اجرای واقعی `npm install`, TypeScript build و Tauri packaging در محیط ویندوز
- تست سخت‌افزاری COM روی ESP32-S3 واقعی و سنجش رفتار reconnect / unplug
- پورت کامل Windows WASAPI loopback analyzer؛ Visualizer فعلی پیش‌نمایش است
- Runtime اجرایی برای Widgetهای سفارشی؛ فعلاً Schema، Preview و Board داریم
- کش دیسکی کاور و بررسی کامل fallbackهای Artwork در شبکه‌های مختلف
- بازبینی نهایی تمام رشته‌های UI برای Localization صددرصدی فارسی/انگلیسی

هیچ‌کدام از موارد بخش آخر به‌عنوان قابلیت تست‌شده یا کامل‌شده معرفی نمی‌شوند.

## تغییرات 0.4.1 (اصلاح باگ‌ها و ترکیب عمیق‌تر با Glisse)

باگ‌هایی که در 0.4.0 با اجرای واقعی در مرورگر پیدا و رفع شدند:

| مشکل | علت | اصلاح |
|---|---|---|
| اسلایدر در رابط فارسی برعکس بود (به راست ببری، مقدار کم می‌شد) | `<input type=range>` زیر `dir="rtl"` جهتش را برعکس می‌کند | کنترل‌ها داخل جزیرهٔ `dir="ltr"` (`Ltr` در `components/ui.tsx`)؛ فقط متن از زبان صفحه پیروی می‌کند |
| سوئیچ‌ها کش می‌آمدند و روشن/خاموش‌شان معلوم نبود؛ نشانگر Segmented روی گزینهٔ اشتباه بود | CSS قدیمی `.setting-control > :first-child { flex: 1 }` | فقط فیلدها (`.lg-slider/.lg-select/.lg-input`) کش می‌آیند |
| منوها، دیالوگ‌ها و گزینه‌ها «می‌پریدند» یا بسته می‌شدند | در حالت Demo/دستگاه، کل برنامه هر ~۸۵۰ms با تله‌متری دوباره رندر می‌شد | `useAppCore()` (بدون تله‌متری) برای Designer و تنظیمات + `memo`؛ آیتم‌های Toolbar با `useMemo` |
| `npm run build` اصلاً کامپایل نمی‌شد (۴ خطای TypeScript) و یک تست فیل بود | `disabled` روی SegmentedControl وجود ندارد؛ متغیرهای بلااستفاده؛ تست theme با فرمت قدیمی (فرمور `dark/light` می‌خواهد) | رفع شد؛ ساخت و ۱۲ تست واحد سبز |
| فونت عناصر Designer اشتباه بود | واحد `cqw` بدون `container-type` | `container-type: inline-size` روی بوم |
| نوار پیشرفت/seek در RTL از راست پر می‌شد | div دست‌ساز | `Progress` از Glisse در جزیرهٔ LTR |
| حالت Compact سایدبار آیکن‌ریل نمی‌شد | `open` همیشه `true` بود | open بر اساس حالت: Expanded همیشه باز، Compact ریل، Auto-hide با ماوس |
| هر کلیک روی Designer یک مرحلهٔ Undo خالی می‌ساخت؛ حذف پروفایل، Select را روی نام حذف‌شده می‌گذاشت | — | Undo فقط هنگام جابه‌جایی واقعی؛ بعد از حذف به Default برمی‌گردد |

ترکیب بیشتر با Glisse: همهٔ کارت‌ها `Glass` واقعی‌اند (روی پس‌زمینهٔ رنگی تا شکست نور دیده شود)؛ `ScrollArea` زیر `Toolbar` (محتوا زیر شیشه محو می‌شود)؛ `Dialog` برای تأیید Reset/حذف پروفایل/حذف ویجت/پاک‌کردن لاگ؛ `ContextMenu` روی بوم Designer (کلیک راست: کپی، جلو/عقب، حذف)؛ `Progress`؛ `SegmentedControl` به‌جای دکمه‌های دست‌ساز؛ کلیدهای جهت‌نما/Delete/Ctrl+Z در Designer.

### تست مرورگر
`npm run dev` در یک ترمینال، سپس (نیاز: `pip install playwright && playwright install chromium`):

```
python scripts/ui_check.py
```

۴۵ بررسی خودکار: جهت اسلایدر در فارسی و انگلیسی، سوئیچ، Segmented، Select، دیالوگ، Demo + پلیر، Drag/Resize/کیبورد/منوی Designer، حالت‌های سایدبار، رندر هر ۸ صفحه و نبود خطای کنسول.

## تغییرات 0.5.0 (ادغام 0.4.3 شما + اصلاحات)
| بخش | تغییر |
|---|---|
| ادغام | تغییرات 0.4.3 (Press Stretch، GlisseLabSheet، حرکت محیطی، منبع ویژوالایزر، Combobox پورت) روی اصلاحات 0.4.1 سه‌طرفه merge شد؛ هر دو حفظ شدند |
| کاور آهنگ | جستجو یک‌بار در کل برنامه (`useArtworkResolver`) انجام می‌شود، نه فقط وقتی صفحهٔ پلیر باز است؛ کاور روی Home، پلیر و پس‌زمینه دیده می‌شود. کش خودکار، اگر CORS نباشد بدون refraction نمایش داده می‌شود، Spinner هنگام جستجو، «Search artwork again» واقعاً دوباره جستجو می‌کند |
| گزینه‌ها | `Select` بومی → `Combobox` (جستجوپذیر) با `PickField`؛ گزینه‌های ۲–۵تایی → `SegmentedControl` |
| ذخیره | دکمهٔ «ذخیرهٔ پروفایل» بالای Designer بدون نام کار نمی‌کرد؛ حالا پروفایل فعلی را ذخیره می‌کند و Spinner (`loading`) نشان می‌دهد؛ ذخیرهٔ ویجت هم همین‌طور |
| TabBar | در RTL روی هم می‌افتاد؛ داخل جزیرهٔ LTR با ترتیب معکوس + برچسب کوتاه |
| صفحه‌ها | با تعویض صفحه اسکرول از وسط شروع می‌شد؛ حالا از بالا |
| پلیر | ترتیب قبلی/پخش/بعدی در RTL معکوس بود؛ ثابت شد |
| ظاهر | شیشه خیلی سفید و کم‌کنتراست بود؛ فونت‌ها (DM Sans، Vazirmatn) داخل برنامه bundle شدند |
| تست | `scripts/ui_check.py` با iTunes شبیه‌سازی‌شده؛ ~۹۰ بررسی در دو اندازهٔ پنجره (1440×950 و 1100×700) |

## تغییرات 0.5.1 (بازخورد اجرای واقعی روی ویندوز)
| مشکل | علت و اصلاح |
|---|---|
| لگ و «جابه‌جا شدن» صفحه | انیمیشن پس‌زمینه (`ambientDrift`) باعث می‌شد همهٔ پنل‌های شیشه‌ای هر فریم دوباره نمونه‌برداری کنند؛ حذف شد. تله‌متری بدون تغییر هم دیگر رندر نمی‌سازد |
| تب‌های بالای تنظیمات | هندسهٔ نشانگر TabBar در WebView خراب می‌شد؛ با `SegmentedControl` جایگزین شد |
| منو روی دکمهٔ Playground باز می‌شد | Playground به همان منو منتقل شد |
| پنجرهٔ Playground از پایین می‌آمد و صفحه را جابه‌جا می‌کرد | `Sheet` → `Modal` وسط صفحه، محتوا LTR |
| کاور دریافت نمی‌شد | iTunes هدر CORS ندارد و WebView جلویش را می‌گیرد؛ جستجو در نسخهٔ دسکتاپ از Rust (`artwork_search`، پکیج `ureq`) انجام می‌شود. دو بار جستجو: با آلبوم و بدون آلبوم |
| دکمه‌ها | کارت‌های خانه و لایه‌های Designer حالا `Glass interactive` (کشسان) هستند؛ رنگ بر اساس کار: اصلی=filled، حذف/قطع=destructive، اسکن/PING=آبی، Demo=بنفش، Export/Copy/Add=سبز |

## 0.6.0

- دکمهٔ Sidebar مثل Glisse باز/بسته می‌کند (حالت‌های expanded/compact/auto هماهنگ‌اند).
- انعطاف دکمه‌ها برگشت: قاعدهٔ CSS که `--lg-press-stretch` را برای همهٔ کنترل‌ها خاموش می‌کرد حذف شد.
- تمام متن‌ها دوزبانه‌اند (`t(en, fa)`)؛ در حالت English هیچ متن فارسی‌ای نمی‌ماند (تست خودکار دارد). فقط آهنگ Demo عمداً فارسی است.
- پلیر: ویژوالایزر Canvas (هماهنگ با وضعیت پخش و آهنگ، یا «ورودی زنده» از میکروفون/Stereo Mix)، کاور و glow با ضربه می‌تپند و کاور هنگام پخش شناور است.
- Liquid Glass: `--lg-blur` مستقیماً روی هر سطح اعمال می‌شود؛ پیش‌نمایش روی یک تصویر Canvas واقعی است و با تغییر blur/depth/zoom/rim دوباره ساخته می‌شود. بقیهٔ صفحه‌ها مقدار جدید را در mount بعدی می‌خوانند.

## 0.6.1

- Sidebar دقیقاً مثل Glisse: بسته = کاملاً بیرون پنجره (offcanvas) و دکمه در گوشهٔ محتوا؛ Toolbar به اندازهٔ `--lg-sidebar-trigger-room` کنار می‌رود. حالت «فشرده» همان rail آیکنی Glisse است.
- علت الاستیک‌نبودن بعضی دکمه‌ها: کارت‌های غیرتعاملی `--lg-press-stretch: none` را به همهٔ دکمه‌های داخلشان ارث می‌دادند؛ حذف شد.
- کاور: جست‌وجو و دانلود عکس در Rust انجام می‌شود (iTunes ← Deezer ← MusicBrainz/CoverArtArchive) و عکس به‌صورت data: URL به برنامه می‌رسد؛ اگر هیچ‌کدام در دسترس نباشند، دلیلش در tooltip برچسب «کاور پیدا نشد» و در کنسول می‌آید.
