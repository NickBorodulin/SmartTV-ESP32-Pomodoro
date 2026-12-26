[English](README.md) | [Русский](README.ru.md)

# SmartTV ESP32 Pomodoro

Custom firmware for **GeekMagic SmallTV Pro (ESP32)**: flip clock, Pomodoro
timer, weather, JSON mini-apps, web control panel and OTA updates.

`#geek_magik_pro` · `#esp32` · `#esp-idf` · `#pomodoro` · `#flipclock` ·
`#smartclock` · `#st7789` · `#opensource`

GitHub: [NickBorodulin/SmartTV-ESP32-Pomodoro](https://github.com/NickBorodulin/SmartTV-ESP32-Pomodoro)

## Current version — v0.14.1 (2026-12-26)

What's fixed in 0.14.1:

- **Flip humidity checkbox now stays in sync.** `focus_hide` can also be
  toggled by a short tap on the Flip clock screen (this is our intentional
  shortcut, documented in the UI now). The web page used to read the
  checkbox only once when first opened, so after a device-side tap it
  could still show the old tick while Flip showed the focus counter.
  `/api/info` is now applied to the checkbox on every refresh. The UI also
  shows a hint that a short tap on the clock toggles humidity/focuses.
- **First installation from factory firmware:** no separate loader is
  needed for the ESP32 SmallTV Pro. The `loader` from the original
  `smalltv-pomodoro` project is for **SmallTV Ultra (ESP8266)** and must
  not be used on our device. Flash the full
  `pomodoro-0.14.1-factory.bin` over USB at **0x0** with ESP32 esptool /
  Flash Download Tool; it contains the ESP32 bootloader, partition table
  and app, and first boot creates and populates LittleFS. After that,
  OTA uses the `-ota.bin` image.

## What was in v0.14.0 (2026-12-26)

What's new in 0.14.0:

- **Degree symbol restored.** U+00B0 is now mapped to the original CP437
  `0xF8` ring glyph, so `-4°`, `-25°`, `25°C` in Flip/weather/temps draw
  the real degree. Flip's temperature field also adapts: four characters
  such as `-25°` fit at scale 3 (69 px inside the card); longer values
  drop to scale 2/1 instead of being clipped. UTF-8 mapping came from
  the original project's `utf8_pixel.h`; the original `degree()` helper
  was the reason this glyph was previously dropped by the font map.
- **No "built-in theme" row.** Win95 is now an ordinary factory theme in
  `/storage/themes/win95` and `macOS` is in `/storage/themes/macos`.
  Both are seeded as normal ZIP-installed theme directories; the HTML
  lists only installed themes and Win95 is selected when no theme id is
  active. Deleting the active theme switches to another installed one;
  deleting the last installed theme is refused.
- **New macOS theme:** graphite/blue dark palette, rounded macOS-style
  carousel icons (clock, stopwatch focus, Launchpad-like mini apps,
  weather, settings), Finder-like boot image. Win95 theme reproduces
  the previous palette (including the Flip palette fields) and uses the
  original Win95 icons and boot gradient/logo.
- **Flip is themeable too:** new optional `flip_bg`, `flip_card`,
  `flip_text`, `flip_muted`, `flip_short`, `flip_top`, `flip_bottom`,
  `flip_fg` colour keys. Themes can still set the shared six colours;
  Flip fields default to the old values if omitted.
- **Factory theme generator:** `firmware/tools/gen_builtin_themes.py`
  regenerates both source themes and `firmware/assets/themes/*.theme.zip`;
  `gen_bootstrap_assets.py` embeds those ZIPs into the firmware and
  `storage.c` seeds them once on first boot/asset update. Existing
  installed themes and face JSONs (including `temps.json`) are not
  overwritten.
- OTA v0.14.0 verified on the device: both factory themes appeared,
  `win95` became active by default, `macos` applied and `win95`
  restored, user face packages stayed intact (8 entries), and the
  device reported ~95 KB free heap with `full_frame=false`.

## What was in v0.13.0 (2026-12-26)

What's new in 0.13.0:

- **Device themes.** A theme is one `theme.zip` with `theme.json`,
  `boot.bmp` (240×240, 24-bit) and five 32×32 carousel icons
  (`icons/clock.bmp` … `icons/settings.bmp`, `#FF00FF` is transparent).
  Install from **Settings → Themes**; keep 2–3 themes and use
  Apply/Delete. The active theme is stored in NVS and survives reboot.
- **New APIs:** `GET /api/themes`, `POST /api/theme-install` (raw ZIP),
  `POST /api/theme-apply?id=<id|empty>`, `POST /api/theme-delete?id=<id>`.
  `theme.json` supports `boot_ms` (1000–10000), `colors` (`bg`, `text`,
  `muted`, `accent`, `card`, `line`; optional extra semantic colours) and
  `font.sizes` (`clock`, `date`, `title`, `label`, `value`, `hint`).
  The builder is [theme_pack.py](firmware/tools/theme_pack.py); its ZIPs
  use STORE (the ESP32 has no inflate library).
- **Themes affect built-in screens only.** JSON packages, including the
  user's edited `temps.json`, are not recoloured or resized. Names in
  `theme.json` may be UTF-8; theme assets are validated on install.
- **Boot splash:** an active theme's `boot.bmp` replaces the old gradient
  splash; `boot_ms` defaults to 5000. Without a theme the old splash is
  used.
- **Original 6×8 pixel font.** The horizontally squeezed Public Pixel
  8×8 glyphs were visibly crooked. `display_draw_text_6x8()` now uses the
  real original 5×7 glyphs in a 6×8 cell: Adafruit/TFT_eSPI GLCD ASCII
  table plus the original project's CYR/LAT glyphs and UTF-8 mapping.
  Widths remain `n*6*size-size`, so existing facepack/terminal/temps
  layouts stay compatible. The native 8×8 Public Pixel font is still
  used by the large built-in text that was drawn with it.
- **Asset upgrades preserve edited faces.** Face JSONs are seeded only
  when missing; an existing installed `temps.json` is not overwritten
  by an asset-version update. The full-frame display buffer remains
  disabled (band rendering; `full_frame=false`) to keep heap for JSON
  parsing and theme assets.
- Verified on the actual device after OTA: v0.13.0 booted, `/api/faces`
  returned all 8 packages, a test theme installed/listed/applied, two
  themes coexisted, switching back to the built-in theme and deleting
  worked, and the active theme survived a reboot. Test themes were then
  deleted, leaving the device on the built-in theme.

## What was in v0.12.3 (2026-12-26)

What's fixed in 0.12.3:

- **v0.12.0–v0.12.2 must not be flashed.** After the multi-query selector
  arrays grew, `facepack_list()` no longer had enough contiguous heap while
  the full-frame display buffer was active. Result: `/api/faces` returned
  only the three built-in clocks, the Mini screen said "no mini-apps", the
  Settings HTML showed no JSON clocks/mini-apps, and uploads failed with
  `out of memory for parser`. v0.12.2 reduced the parser allocations, but
  the heap was still too fragmented.
- **The full-frame display buffer is temporarily disabled** in v0.12.3
  (the `display_try_full_frame()` call in `app_main` is commented out).
  The device now uses the normal 16-row band renderer; free heap is around
  90–112 KB instead of ~30 KB, and JSON package listing/upload works again.
  `/api/info` reports `full_frame=false`.
- `facepack_t` and parser buffers were reduced: `FP_MAX_TOKENS` 1024→528
  (`temps.json` uses 513), `FP_MAX_TEXT` 96→64, `FP_MAX_WHEN` 64→32,
  `value_ref`/`max_ref`/`path` 48→32. The 7.2 KB static QR bitmap is now
  allocated only while the Setup QR screen is drawn and freed immediately.
  Static DRAM dropped from ~119 KB to ~109 KB.
- **Fetch diagnostics were added to `/api/info`:** `data_ok` (last fetch
  success) and `data_age_s` (seconds since the last fetch attempt).
- Verified on the actual device after OTA to v0.12.3:
  - `faces count=8` (3 built-in clocks + `balance`, `demo-home`,
    `demo-neon`, `temps`, `terminal`), before and after switching to MINI;
  - uploading `balance.json` returns `200 ok`;
  - with `temps` active, `data_ok=true` and `data_age_s` repeatedly resets
    (0 → 5 → 0), so the LHM JSON is re-fetched successfully every 10 s.

## What was in v0.12.0 (2026-12-26, superseded by v0.12.3)

What's new in 0.12.0:

- **`data.select` can now be a list of queries with context filters.**
  Each query supports `into`, `match` (1 direct field), `within` (1 field of
  an ancestor object), `include` (up to 4 values, OR within the same field),
  `exclude` (up to 3 values), `fields` (up to 3 mappings) and `group`
  (up to 2 fields copied from the matching ancestor). Results are emitted
  as named arrays: `{"motherboard":[...],"ssd":[...],...}`. A single query
  object remains accepted. Up to 5 queries / 8 distinct captured fields.
- **Pages are described in JSON.** Top-level `pages` is a 1..4 element
  array; each page has `seconds` (1..3600) and `layers`. The old single
  `layers` field is still a one-page package. All page layers share the
  24-layer budget. On the Mini screen the active package cycles its pages
  using each page's own interval, starts with page 0 when entered, and
  wraps; the tap still switches to the next mini-app. Page dots are drawn
  automatically at the bottom centre.
- **Temperature mini-app reworked into two pages** (10 s each):
  page 1 has four cards SSD / CPU / GPU / HDD, page 2 has a large
  motherboard card. The JSON uses 5 generic queries:
  - motherboard: `within.HardwareId=/motherboard`, exclude
    `Text=Temperature #3` → 3 temperatures;
  - SSD: `within.HardwareId=/nvme/2`, exclude SensorIds
    `/nvme/2/temperature/2`, `/10`, `/11` → 3 temperatures;
  - CPU: `within.HardwareId=/amdcpu/0` → 1;
  - GPU: `within.HardwareId=/gpu-nvidia/0` → 2;
  - HDD: the two SensorIds `/hdd/0/temperature/0` and
    `/hdd/1/temperature/0` → 2 records.
  Hardware names come from the ancestor `Text` (`MSI X470 GAMING PLUS MAX
  (MS-7B79)`, `KINGSTON SNV3S1000G`, `AMD Ryzen 5 2600X`, `NVIDIA GeForce
  RTX 5060 Ti`, `ST4000DM004-2U9104`, `WDC WD7501AALS-00J7B0`). Labels
  are ordinary text layers in the package JSON and can be changed freely.
- **Settings → "Device screen"** now has five buttons for the device
  screens. Pressing one sends `POST /api/screen?value=0..4`; the main loop
  switches the screen immediately without reboot. Hidden screens are
  disabled in the UI and rejected by the API. The active screen is
  highlighted; `/api/info` now includes `screen` (0..4).
- v0.11.0's generic `data.select` and all earlier fixes remain; v0.9.2
  stays withdrawn (40 MHz SPI remains the working value).

What was in 0.11.0:

- **JSON packages now declare their kind.** Add top-level
  `"kind": "clock" | "app" | "weather"`. Packages without `kind` keep the
  old inference: external data → `app`, otherwise → `clock`. `/api/faces`
  and `/api/face-install` return `kind`.
- **Each kind is shown in its own web section.** "Clock" lists `clock`
  packages; "Mini apps" lists `app` packages and keeps their order
  controls; "Weather" lists `weather` packages. A new selector on the
  Weather tab chooses built-in Open-Meteo or a JSON weather package
  (`POST /api/weather-face?value=<id>` or `builtin`, persisted as
  `weather_face_id`).
- **There is now one upload location — the Mini apps tab.** The Clock
  and Weather sections show their installed packages (show/delete), but
  have no file picker. The single upload card says to set `kind` in the
  JSON. A package pops up in the matching section.
- **A JSON weather package is drawn on the Weather screen** with normal
  facepack tokens such as `{TEMP}`, `{WX}`, `{HUM}`. If it is missing or
  has the wrong kind, the built-in Open-Meteo screen is used.
- **Correction to 0.10.0: there is no LHM-specific parser any more.**
  The old `data.format: "lhm-temps"` was removed. Large JSON trees now
  use a generic `data.select` query defined by the package itself:
  ```json
  "data": {
    "url": "http://192.168.50.176:8085/data.json",
    "refresh": 10,
    "select": {
      "match": {"Type": "Temperature"},
      "fields": {"name": "Text", "value": "Value", "id": "SensorId"},
      "into": "temps"
    }
  }
  ```
  The stream scanner walks any JSON object tree, matches objects by up to
  two direct string fields and copies up to four matched string fields
  into a compact array (`{"temps":[...]}`). It is not tied to LHM field
  names: another schema can use `"match":{"tag":"temp"}` and
  `"fields":{"name":"sensor","value":"reading"}`, for example.
  The output is read with the usual `{json.temps[0].value}` / table path.
  A host test with such a different schema passes.
- **New built-in mini-app "PC Temperatures" (`temps`)** is just a normal
  JSON package using that generic query. It reads
  `http://192.168.50.176:8085/data.json`, shows 15 temperatures
  (motherboard sensors, Core (Tctl/Tdie), GPU Core, GPU Memory Junction,
  NVMe and two HDDs) with 12 px rows and refreshes every 10 seconds.
  The file is `firmware/assets/faces/temps.json`; if the PC IP changes,
  edit `data.url` there and upload it again.
- Without `data.select`, the normal raw JSON source stays available:
  responses up to 8 KB / 512 jsmn tokens can be read by `{json.path}`
  like before. `data.refresh` minimum is 5 s; tables accept up to 16 rows.
- v0.9.2 remains withdrawn (80 MHz SPI killed the display); v0.11.0
  keeps the working 40 MHz clock and all v0.9.3 fixes.

## What was in v0.9.3 (2026-12-25)

> **v0.9.2 is withdrawn — do not flash it.** Raising the display SPI clock
> to 80 MHz failed on hardware: the screen went dark and did not come back.
> v0.9.3 restores the working **40 MHz** clock (same as v0.9.1).

What's new in 0.9.3:

- `LCD_PIXEL_CLOCK_HZ` is back at **40 MHz**. This is the only behaviour
  change from 0.9.2. Everything from 0.9.1/0.9.0 is preserved: smooth
  Flip animation (no 20 ms pause), the localized HTML panel, carousel
  screen settings in "Settings", the full-frame buffer, the removed
  400 ms TAP lockout and the face_id fix.
- **If your screen went dark after 0.9.2:** try installing 0.9.3 through
  the web panel first (the device may still be running with a dead
  display). If the web panel is unavailable, flash
  `pomodoro-0.9.3-factory.bin` over USB at `0x0` (see the firmware section).

What was in 0.9.2 — **withdrawn, do not flash**:

- An experiment with an 80 MHz SPI clock for faster carousel ↔ screen
  transitions. The screen did not turn on after installing it; use
  v0.9.3 with 40 MHz.

What was in 0.9.1 — smoother Flip:

- **Flip animation now updates without a 20 ms pause.** While the flip
  is running, the main loop calls `vTaskDelay(0)` (which just yields) and
  immediately draws the next frame. The angle is still computed from the
  real elapsed time: 280 ms fall + 90 ms bounce; there are simply more frames.
- **Display SPI clock was raised from 20 to 40 MHz**, as in the original
  firmware. This shortens frame/strip transfers. If a specific unit shows
  artifacts, set `LCD_PIXEL_CLOCK_HZ` back to 20 MHz.
- **Text rendering skips rows outside the current 16-row band**, avoiding
  unnecessary calls for each strip; this is especially noticeable during
  animation.
- Everything from 0.9.0 remains: the HTML panel localization, the
  carousel screen settings moved to "Settings", the optional full-frame
  buffer (`full_frame`/`heap` in `/api/info`), the removed 400 ms TAP
  lockout, and the face_id fix.

What was in 0.9.0:

- **The HTML panel now follows the device language.** A built-in
  `WEB_I18N` dictionary (EN/DE/FR/PT/ES/IT; RU is the source) covers
  static labels and JS messages. `webApplyLanguage()` translates text
  nodes and `placeholder`/`title`/`aria-label` attributes; a
  MutationObserver translates newly added nodes. Changing the language
  reloads the page so the new dictionary is applied cleanly. Dictionary
  generator: `firmware/tools/gen_web_i18n.py` + `web_i18n_map.json`.
- **The "Screens in carousel" block was moved from "Clock" to the
  "Settings" tab** (immediately after the language selector).
- **Full-frame buffer for instant refresh.** After Wi‑Fi/web/background
  tasks are up, `display_try_full_frame()` tries to allocate:
  1. a full-screen RGB565 buffer, 240×240 (115,200 bytes), if the heap allows;
  2. otherwise an 8-bit palette frame, 57,600 bytes (up to 256 colors,
     dynamic palette);
  3. otherwise it keeps the previous 16-row band renderer.
  In full-frame mode the image is composed in RAM and on the last band
  `display_flush()` pushes it to the ST7789 in one go (the palette frame is
  converted to RGB565 in 16-row bands with DMA). This removes the visible
  top-to-bottom "fill". `/api/info` now exposes `full_frame` and `heap`; if
  `full_frame=false`, the heap could not provide a buffer and the band
  fallback is still in use.
- Includes v0.8.0: URL JSON data sources, `{json.*}` paths, row tables,
  and the fix that prevents a mini-app from being selected as a clock face.

What was in 0.8.0:

- **Found and fixed a real bug “I select Clock and a mini-app opens.”**
`g_settings.face_id` could point to a mini-app - previously it could
  select as a clock face using the “Show” button in the list of mini-apps or in
  general list of clock faces. The “Clock” screen drew this face_id, and tap on
  it only switched target/humidity - so it seemed that the Clock was not
  open, but the mini-apps do not switch. Now:
  - the web panel no longer offers mini-apps as a clock face and does not have
    they have “Show” buttons;
  - `/api/face` rejects the mini-app as a clock face;
  - when loading, if the saved `face_id` turned out to be a mini-app, it
    automatically reset to `classic`;
- The Clock screen never draws the package with `uses_external` as a clock face.
- **400ms TAP blocking logic has been completely removed** - it was based on
  on the wrong hypothesis. The same tap handler has been retained.
- **JSON mini-apps can now specify the data URL themselves.** New block
  top level `data` in JSON:
  ```json
  "data": {
    "url": "https://api.example.com/account",
    "token": "YOUR_TOKEN",
    "token_header": "Authorization",
    "token_prefix": "Bearer ",
    "refresh": 300
  }
  ```
  `token_header`/`token_prefix` are optional. By default the token goes away
  as `Authorization: Bearer <token>`. `refresh` - update period in
  sec (30…86400, default 300). HTTP and HTTPS supported
  checking the system CA bundle. Data is loaded in the background when the package
  active; until the first response and in case of an error, `--` remains.
- **JSON branches in rendering commands:** `{json.account.balance}` (or
  short `{j.account.balance}`) - get the value along the path. Supported
  nested objects and arrays: `{json.transactions[0].amount}`. `null`,
  missing path or error → `--`. You can now write to `when`
  `json.status=OK`, `json.amount>=100`, `!json.flag`, etc. IN `bar`
  `value`/`max` can be referenced as `json.percent`.
- **Table from JSON array:**
  ```json
  {"type":"table", "path":"transactions", "x":12, "y":90,
   "rows":3, "row_height":22, "size":2,
   "text":"{r.date}  {r.amount}"}
  ```
  `rows` — how many lines to take (default **3**, maximum 12);
  `row_height` default 20; `path` - path to the array (empty = root
  array). In the template, `{r.поле}` is the current line field. You can also
use `{row.поле}` and `{json....}`.
- New source limits: URL up to 219 characters, token up to 159, response up to
  8 KB and 512 JSON tokens. `refresh` applies only to the active
  package; When you change the package, the old data is cleared.

What was in 0.7.1 (experimental, do not flash):

- Version with 400ms short TAP blocking. The rattling hypothesis is not
  confirmed; in 0.8.0 the blocking was removed. The real reason is described above.

What was in 0.7.0:

- **Carousel has been redesigned:** now on the screen **one large icon 128×128**
  and a large signature underneath (plus indicator dots and a hint). Tap -
next icon in visible order, long press - select.
- **Order and hiding of screens:** in the web panel “Clock → Screens in the carousel”
  You can change the order using the ▲▼ buttons and uncheck “see”. Hidden
  screens are removed from the carousel; if the start screen is hidden, it will open
  first visible. The order and mask are stored in NVS.
- **Order of mini-applications:** in the “Miniapps” web panel for each line
  there is ▲▼; the order is saved in NVS and applied on the device
  (widgets that don't exist are skipped).
- **Windows 95 boot splash for 5 seconds:** blue gradient, large
  Windows flag from Win95 icons, `Windows 95` and `Pomodoro`. Shown
when loading to the main screen; SETUP/QR - after it.
- **Settings screen** takes strings from the current language (tested
  host renderer: `НАСТРОЙКИ`/`OTA готово` ↔ `SETTINGS`/`OTA ready`).
- **New built-in widget `Баланс`** (`balance.json`):
  shows the large amount, currency and update time. Data - via
  existing `POST /api/apps/data` (`balance`, `currency`, `updated`);
  there is a helper [`firmware/tools/set_balance.ps1`](firmware/tools/set_balance.ps1).
  The live source of a specific account has not yet been connected - it requires
  API/token of this service.
- **Icons:** the final set is still the same; for Settings - `settings`;
`windows-logo.png` for splash has been added to the project.
- Touch, timer ring, weather and Focus/Mini/Weather screens - as in 0.6.0.

What was in 0.6.0 - five screens, a carousel and a new touch:

- **Device screens:** Clock → Focus → Widgets → Weather → Settings.
  In the web panel “Clock → Boot screen”, select the start screen;
  default is Clock. The Weather screen opens earlier if it is selected.
- **Carousel:** long press on any screen opens a carousel of five
  Windows 95 icons with captions. Recruitment approved: `time-date`, `run`,
  `programs`, `entire-network`, `settings` (for Settings - alternative
  icon, not `control-panel`). In the carousel, tap - the next icon,
long press - select and go to the screen.
- **Touch across screens:**
  - Clock - tap switches pill Focus (`сегодня/цель`) ↔ humidity
    (same setting `focus_hide`, saved in NVS);
  - Focus - tap toggles the start/pause of the timer; Screen Focus is now
    also available in idle, shows the full ring, `25:00` and `ГОТОВ`;
  - Mini-applications - tap switches installed mini-applications;
  - Weather - large full screen: large animated icon
    and major current weather temperature; tap switches
    “now” → “6 o’clock” → “3 days”;
- Settings - jumping tomato, IP and `http://IP/`.
- **Timer ring:** is now completely painted over at the start and is “erased”
  counterclockwise (colored arc length = remaining / total).
- **Weather:** added `hourly`-Open-Meteo forecast for 6 hours
  (`hour_count`, `hour[]`, `htemp[]`, `hcode[]` to `weather_info_t`).
- **Long press is no longer SETUP** - it is occupied by the carousel. Wi-Fi SETUP
  remains accessible from the web panel or after 5 minutes without Wi‑Fi.
- **Autostart timer** remains the same: `auto_start=1` by default
  continues the next phase after the previous one has completed (including transition
  after a long break to the working phase). Disabled by tick
"Autostart next phase" in Pomodoro.

![Screens v0.7.0 - host render of real UI](dist/previews/device-ui-v070-contact-sheet.png)

What was new in 0.5.11 - the original transition after a long break:

- **We do not change focus dots:** `2/3` on Flip - daily focus sessions/goal,
  4 Pomodoro points - slots of the current cycle (`longEvery`). These are different counters
  and in the original.
- **After the end of the long break** now, as in the original,
  `cycle_done` is reset to 0 and the **working phase** is started
  (`startPhase(WORK, autoStart)`); when auto start is turned off it stays on
  on pause. Previously, we returned to the clock screen - that was the difference.

What was new in 0.5.10:

- **Fixed “wild” animation of the weather icon in Flip.** Partial redrawing
  called `display_begin_band(y)` and `display_flush()` without filling the band
  buffer: the driver stores only one 240x16 strip, so each strip
  the contents of the last strip were sent (with IP address) + icon - this is
  it looked like stripes going from top to bottom. Now every 150 ms one step at a time
  icons, the full band-render of the frame is called (`flip_face_weather_due()` →
  `render_ui()`), as for other animations. Animation again only in
  24x24 areas inside the weather pill.

What was new in 0.5.9 - we achieve differences between Flip and the original:

- **12-hour format** for Flip: `ЧАСЫ → «12-часовой формат времени в Flip»`;
  `hour12` in NVS, `/api/info`, new handle `/api/clock-prefs`.
- **Humidity instead of focus sessions:** checkbox “In Flip, show humidity instead
  focus sessions"; the right pill shows `ВЛАЖНОСТЬ`/`HUMIDITY` and `54%` (or
  `--`), exactly like the focus-hide mode of the original.
- **CHEER-tomato:** when the daily goal is completed in the focus-pill now
  original `TOMATE_COMEMORANDO` with confetti (used to be regular).
- **Localized Date Flip:** `WD/MO` for all 7 languages
  (`ПНД 25 ДЕК`, `MON 25 DEZ`, ...), and not just English ones.
- **Weather icon animation:** dynamic `wxPixIcon` ported —
4 frames of the sun, cloud drift, fog, falling drops/snowflakes and lightning.
  The icon is updated by partially redrawing the 24x24 area every 150 ms,
  without completely redrawing the screen.
- Added `main/flip_wx_icons.h`, `I18N_HUMIDITY`, fields `hour12` and
  `focus_hide` in the settings.

What was new in 0.5.8 - Flip from the original:

- **Full Flip screen from `face_flip.cpp`.** Two cards 108×124
  on `x=8` and `x=124`, `y=40`, original contours **Bebas Neue**,
  card gradient/roundings, dark hinge line and true 3D flip
  when changing minute/hour: fall 280 ms + rebound 90 ms (angle `t²`, then
`sin`), two cards at the same time when the hour changes. Animation is non-blocking
  (20 ms redraw), so Wi-Fi/touch continues to work.
- Original layout: date on top `FRI 25 DEC`, two bottom pills with
  weather (original icon `wxPixIcon` + temperature) and focus
  (tomato + `сегодня/цель`), IP below `y=229`. Old title
  POMODORO/weather bar/hints for Flip have been removed.
- Ported weather sprites (`flip_wx_icons.h`) and original geometry
  (`flip_face.c`), the CMake project is built in `cmake-build-esp32`.
- Limitations: animation of the weather icon itself has not been added (static frame);
  date uses English abbreviations `WD/MO`, as in the original
screenshot; 12-hour mode and focus-hide humidity mode were not transferred.

What was new in 0.5.7:

- **Animation of a tomato at the end of a phase.** Ported from the original
  `SPR_TOMATE_FIM`: 16×20, 6 frames at 160 ms, display 4 seconds after
  natural end of the phase; is drawn on `(104,138)` scale 2 instead
  regular tomato + icons. At rest and on pause, the tomato is static - in
  The original `uiRenderPomodoro` does not have constant swaying.
- **The points under the timer are the cycle's focus sessions, not today's.** In the original:
  `total = longEvery (0→1)`, `done = phase==LONG ? total : cycleDone % total`;
  filled = completed focus sessions of the cycle, empty - remaining (we have the same).
  During the long break, all points are filled.
- Signatures “READING/STUDYING/CODING/TASKS/DRAWING”, `PAUSED`, `ends` and
  short `BREAK` are given to the original in all 7 languages.

What was new in 0.5.6:

- **Pomodoro screen remade from the original** (`uiRenderPomodoro`):
  large ring of radius 110 with 1° increments and rounded ends; phase color
  (coral / green / blue); above - occupation (`READING/STUDYING/CODING/…`)
  or `BREAK`/`LONG BREAK`; large numbers 5x7 (6 px cell) with colon,
  fading on pause; a number of cycle points; below is a tomato + activity icon
  or a cup of coffee (original 16×16 sprites) and `ends HH:MM` / `PAUSED`.
  Removed our POMODORO header, small ring and tooltips.
- The assembly now goes to the existing `firmware/cmake-build-esp32`
  (`idf.py -B cmake-build-esp32 …`), and `build.ps1` has been updated and is no longer
  creates `build/`.
- Sources of icons and DM numbers - from the GPL-3.0 original; see
  `main/orig_pomo_icons.h` and `main/main.c`.

What was new in 0.5.5:

- **Pixel text in facepack is now 6x8, like in the original.** Previously after
  installation `terminal.json` the last digit of the time was cut off: our Public
  Pixel 8x8 gave 5x8x6 = 240 px at x=10. Added
  `display_draw_text_6x8()` / `display_text_width_6x8()`: 8-column
The glyph is compressed into 6 columns, pitch = `6*size`, width = `n*6*size-size`.
  The built-in C-faces have not changed. `terminal` now fits (width
  time 174 px at x=10).
- The rest of the 0.5.4 behavior is preserved: language text objects, `bar`
  `sec/min/hour/focos/hum`, tokens `{UNIT}` = C/F, `{HUM}`, `{CITY}`,
  `{BEST}`, `{RAIN}`, humidity in the weather.

What was in 0.5.4 - the first step of compatibility with the original gallery:

- **The original `terminal.json` from smalltv-pomodoro now opens and
  is drawn here** (built into the firmware as an example `Terminal`, author
  davicorrea0). This is the first real original face.
- `text` now accepts a source languages object
  `{"pt":"…","en":"…","es":"…"}` (select by current language, fallback en/pt).
- `bar.value` understands the original `sec`, `min`, `hour`, `focos`, `hum`;
  for `focos` without `max` the maximum is taken from the daily target.
- Tokens are brought closer to the original: `{UNIT}` is now `C`/`F` (icon `°`
  written in the text: `{TEMP}°{UNIT}`), added `{HUM}`, `{CITY}`, `{BEST}`,
  `{RAIN}`. The weather additionally requests `relative_humidity_2m`.
- Updated `demo-neon` (degree) and this README.

This is not yet **full** compatible with the gallery. From 46 original packages
most use large fonts (`bebas/outfit/righteous/geo/dseg/dm`),
animated sprites (`frames`/`fps`), `motion`, `overlay`, `hand`, `arc`,
`ticks`, `weather`, `mascot`, `plant` - we don’t have them yet. Stage plan -
  in [`firmware/README.md`](firmware/README.md).

What was in 0.5.3:

- **Fixed layout on phone.** At the bottom tab bar on mobile
  remained `top:16px` from desktop-`position:sticky`; with `position:fixed` and
  `bottom:0` it stretched almost to the entire screen and covered the content.
  Now the mobile rule contains `top:auto`, the panel is really pressed to
  below. For narrow screens (≤420 px), the padding/font has been further reduced
  tabs, and `.grid2` goes into one column.

What was new in 0.5.2:

- **Multi-language screen - 7 languages.** English, Russian, Deutsch, Français,
  Português, Español, Italiano. Select - “Settings → Screen language”; saved
  in NVS (`language`), Russian by default.
- Screen font replaced with 8x8 **Public Pixel** (CC0) with ASCII, Latin-1,
  Cyrillic alphabet and signs; added UTF-8 decoder. All screen lines
  (phases, activity, `сегодня`, hints, setup-fallback, “waiting for time”)
  and weather descriptions (`ЯСНО/ПЕРЕМЕННО/ОБЛАЧНО/…`) go through the table `i18n.c`.
  The weather line has become compact: `+1°C ОБЛАЧНО В:+1/Н:-3`; in the rain
  the localized `RAIN` suffix is added.
- `POST /api/language?value=0..6`, the `language` field has appeared in `/api/info`.
  The language changes the screen and weather descriptions in the web card. **The rest are static
  The signatures of the web panel are still Russian** - translating the web panel itself is a separate step.
- Other major items (Flip, Pomodoro-presets/garden/achievements/icon,
  autosave forms, facepack extension, key and `/api/apps/show`) more
  not included; these are sequential steps after multilingualism.

What was in 0.5.1:

- **Degree icon.** 8x8 screen font can now draw `°`
  (UTF-8 `U+00B0`): The weather string looks like `+1°C CLOUDY  H:+1 L:-3`.
  Added token `{UNIT}` (`°C`/`°F`) to facepack; `demo-neon` rebuilt.
- **Weather settings as in the original.** In the “Weather” card:
  show/hide, °C/°F, rain warning and **city search by
  name** via Open-Meteo Geocoding with selection from a list (city, region,
  country). Coordinates - only in "Advanced". `{TEMP}/{TMIN}/{TMAX}`
  and the screen line are converted into the selected units; when turned on
  warning and rain, `RAIN` is added to the forecast. Settings are saved
  in NVS (`weather_units`, `weather_rain`, `weather_city`).
- **For now this is only the first block of the announced 0.6.0.** Flip as in the original,
  rest of Pomodoro (presets/garden/achievements/icon), autosave panel,
  facepack extension with fonts and authorization/`/api/apps/show` for mini-apps
are not done yet - they are taking the next steps.

What was in 0.5.0:

- **JSON clock faces (facepack v1).** Dial font/layers/colors are described
  JSON file in `/storage/faces/<id>.json`; it can be installed from the page
  (`.json` up to 24 KB), select and delete - without flashing. Supported
  practical subset of the original format: `bg`, `sprites` (static `px`
  or the first frame `frames`), layers `rect` (with rounding and stroke), `line`,
  `text`, `sprite`, `circle`, `bar`. Font – `pixel` (our 8×8, scale 1–8).
  Tokens: `{HH}`, `{H}`, `{MM}`, `{SS}`, `{DD}`, `{MO}`, `{MON}`, `{WD}`,
  `{YYYY}`, `{AMPM}`, `{TEMP}`, `{TMIN}`, `{TMAX}`, `{WX}`, `{IP}`, `{SSID}`,
  `{FOCOS}`, `{META}`, `{STREAK}`, `{VER}`, `{x.поле}`. Conditions `when`:
  `day/night`, `weather/noweather`, `rain/dry`, `goal/nogoal`, `streak`,
  `wifi/nowifi`, `x.field`, `!x.field`, `x.field=value`.
The built-in Classic/Neon/Flip remains fast C code; after installation
  `demo-neon` and `demo-home` appear in the list.
  Engine limitations: up to 24 layers, 3 sprites 24x24, no sprite animation,
  without additional fonts, pictures, `arc/hand/ticks`, `overlay`/`motion`.
  This is a subset, not a complete compatible format of the original.
- **Pomodoro is closer to the original.** Pixel tomato from the original project
  (`tomate_focado`, `tomate_feliz`, `tomate_relax`, `tomate_dormindo`): open
  eyes in focus, happy when a goal is achieved, relaxed during a break,
  sleeper on pause; rocking while working. Added focus activity
  (`Чтение / Учёба / Программирование / Задачи / Рисование`) - displayed
on the screen as `FOCUS - CODE`. The rest of 0.4: progress ring,
  `ENDS HH:MM`, RTC session saving, Today/Goal, 7-day statistics and series.
  Annual garden, individual achievements, session presets and a full set of original
  animations have not yet been transferred.
- **Panel with tabs.** As in the original: on the left on the computer, on the bottom on
  phone. **Clock**, **Focus**, **Miniapps**, **Weather**, **Settings**.
  In “Clock” you can select the clock face, set JSON, brightness and night mode;
  in "Focus" - timer, activity, settings and statistics; in “Weather” - summary
  and coordinates; in “Settings” - firmware and Wi‑Fi. Miniapps tab shows
  installed mini-apps and accepted fields. This is a structure based on the original;
“Save” buttons in forms remain for now.
- **Miniapps.** Miniapp is the same JSON package using `{x.поле}` and/or
  `x.field` in conditions/`bar`. Fields are accepted on
  `POST /api/apps/data` (`Content-Type: application/json`):
  ```json
  {"ttl": 900, "values": {"temp": 22, "hum": 58, "state": "HOME"}}
  ```
  `ttl` - 10..86400 sec (default for example 300 sec), field name
  `[a-z0-9_]{1,8}`, value up to 24 bytes. Fields are stored in RAM; after expiration
  The TTL token shows `--`. Up to 16 fields. Without authorization: anyone at home
  networks can send values (this is a prototype). Miniapp example -
  `demo-home`; its fields: `temp`, `hum`, `state`. `GET /api/apps/data` gives away
  list of fields and remaining TTL, `POST /api/apps/data` - accepts values.

### How to update to v0.14.1 (OTA, without cable)

1. Open `http://<IP>/` clock (v0.5.0 or v0.4.0).
2. In “Settings → Firmware” select
   [`dist/pomodoro-0.14.1-ota.bin`](dist/pomodoro-0.14.1-ota.bin)
   (1,809,392 bytes) and click “Update”.
3. After rebooting, the version should become `0.14.1`; HTML is updated
   automatically. Existing installed JSON packages (including an edited
   `temps.json`) are preserved. Settings and themes are preserved too.
4. Open the page again → **Weather** tab → “Weather settings” → enter
   city, click “Find”, select the result. Switches °C/°F and
   “Rain warnings” are saved immediately.

  Details, API and assembly - in [`firmware/README.md`](firmware/README.md).

## Current version files

| File | Destination |
|---|---|
| [`dist/pomodoro-0.14.1-ota.bin`](dist/pomodoro-0.14.1-ota.bin) | app image for OTA (1,809,392 bytes) |
| [`dist/pomodoro-0.14.1-factory.bin`](dist/pomodoro-0.14.1-factory.bin) | full image for flashing cable with 0x0 (1,874,928 bytes) |
| [`dist/SHA256SUMS.txt`](dist/SHA256SUMS.txt) | SHA-256 of all images in `dist/` |

SHA-256 OTA v0.14.1: `f9b8db9f4cd75f0f7c7e35b4394a2578c3908f736c51e839d01a6a1d2455f344`

`dist/` also contains images v0.14.0, v0.13.0, v0.12.3, v0.12.2, v0.12.1, v0.12.0 (do not flash), v0.11.0, v0.10.0, v0.9.3, v0.9.2 (REVOKED), v0.9.1, v0.9.0, v0.8.0, v0.7.1 (do not flash), v0.7.0, v0.6.0, v0.5.11, v0.5.10, v0.5.9, v0.5.8, v0.5.7, v0.5.6, v0.5.5, v0.5.4, v0.5.3, v0.5.2, v0.5.1, v0.5.0, v0.4.0, v0.3.0 and v0.2.1 for rollback.

## Safety images (do not delete)

| File | What is this |
|---|---|
| `stock-pro-working-backup.bin` | full dump of 8 MB of working factory state; written with 0x0 |
| `stock-smalltv-pro-correct-layout.bin` | factory V3.4.88EN with the correct partition table (2x0x220000); written with 0x0 |

## License

The project is distributed under **GPL-3.0** (see [`LICENSE`](LICENSE)): logic
Pomodoro and pixel sprites taken from
[smalltv-pomodoro](https://github.com/davicorrea0/smalltv-pomodoro) (GPL-3.0).
Mini JSON parsing library `jsmn` (MIT) is located in `firmware/main/jsmn.h`
with the saved license text. Screen font - Public Pixel by GGBotNet,
CC0 1.0 (https://github.com/ggbotnet/fonts-cc0); hat `main/font8x8.h`
contains the source and license.

The firmware from `smalltv-pomodoro` (ESP8266) is not suitable for this device.
