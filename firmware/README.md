[English](README.md) | [Русский](README.ru.md)

# SmartTV ESP32 Pomodoro — firmware guide (v0.14.1)

Custom firmware for **GeekMagic SmallTV Pro** (classic ESP32, 8 MB flash,
ST7789V 240×240 display, T9 touch controller). Project license: **GPL-3.0**
(`../LICENSE`), because the Pomodoro logic and pixel sprites are ported from
`davicorrea0/smalltv-pomodoro`.

## What's fixed in 0.14.1 (2026-12-26)

- The Flip `focus_hide` checkbox is now synchronized from `/api/info` on
  every refresh. A short tap on the Flip clock screen also toggles this
  preference (intentional shortcut); previously the web page read the
  checkbox only once, so a device-side tap left the displayed tick stale.
  The UI now also tells the user about the tap shortcut.
- First-install note: the original project's `loader` is for
  SmallTV Ultra (ESP8266), not for the ESP32 SmallTV Pro. Flash our
  full `pomodoro-0.14.1-factory.bin` at 0x0 over USB; no extra loader
  is needed, and later updates use the OTA image.

## What was new in 0.14.0 (2026-12-26)

- `pixel6x8_map.h`: map U+00B0 (`°`, UTF-8 C2 B0) to the original
  CP437 0xF8 ring glyph.  `flip_face.c` now measures the temperature
  string and uses scale 3 when it fits the available card width (four
  chars such as `-25°` = 69 px); longer strings drop to scale 2/1.
- Themes are now always real filesystem themes.  `theme_ensure_active()`
  selects an installed theme (preferring `win95`) if `settings.theme_id`
  is empty, and the HTML no longer renders a built-in-theme row.
  `theme_delete()` refuses to delete the last installed theme and, when
  deleting the active one, applies another installed theme.
- `theme.h/.c`: added Flip palette keys (`flip_bg/card/text/muted/short/
  top/bottom/fg`) and defaults; `flip_face.c` uses `theme_color()` for
  all its palette constants.  `theme_pick_installed` and
  `theme_ensure_active` handle selection.
- Factory themes: `tools/gen_builtin_themes.py` generates editable
  source themes in `firmware/themes/{win95,macos}` and STORE ZIPs in
  `firmware/assets/themes/`.  `gen_bootstrap_assets.py` embeds those
  ZIPs as `bootstrap_themes[]`.  `storage.c` seeds each one (using the
  normal `theme_install_zip`) when its directory is missing; existing
  themes/faces are not overwritten.  Win95 reproduces the previous
  palette/icon/boot look; macOS is a new graphite-blue theme with
  rounded app icons and Finder-like boot art.
- `/api/themes` now starts with `win95` active.  The GUI lists
  `macOS` and `Windows 95` as ordinary entries.  `theme_apply()` only
  accepts an installed id (no empty built-in id).
- Host UI preview stubs were updated for the theme-dependent calls and
  now use the real original 6x8 glyph table and degree mapping.
- Tested over OTA on the device: `win95` and `macos` seeded; `macos`
  applied and `win95` restored; 8 face packages remained; heap ~95 KB;
  `full_frame=false`.

## What was new in 0.13.0 (2026-12-26)

- New `theme.c/.h`: install/list/apply/delete themes under
  `/storage/themes/<id>/`. `theme.json` is validated with jsmn (format 1,
  id, name, optional `boot_ms`, `colors`, `font.sizes`, exact image map).
  A ZIP is read in streaming mode from the fixed upload path and **only
  STORE entries** are accepted (no inflate library on the ESP32); the
  Python `theme_pack.py` now writes STORE ZIPs.
- Theme assets: static `boot.bmp` 240x240 24-bit is drawn in display bands
  before network init; five 32x32 24-bit carousel icons are converted to
  RGB565 with a 1-bit transparency mask (`#FF00FF` = transparent). Icons
  are loaded into BSS only while a theme is active. Without an active
  theme the original `WIN95_*` icon arrays and gradient splash remain.
- `theme_color()` replaces the old `COL_*` constants in `main.c`; a
  theme can set `bg`, `text`, `muted`, `accent`, `card`, `line` and
  optional semantic colours. `bg`/`text`/`muted` also feed the Pomo and
  weather palettes unless explicitly overridden. `theme_font_size()`
  applies `clock`, `date`, `title`, `label`, `value`, `hint` roles to
  the built-in screens. JSON packages keep their explicit colours/sizes;
  `temps.json` is never restyled by a theme.
- `settings`: new NVS `themeid` field (`g_settings.theme_id[24]`).
  `/api/themes` returns installed themes + active id;
  `/api/theme-install` streams the raw ZIP; `/api/theme-apply`,
  `/api/theme-delete` manage the active theme. The Settings HTML card
  lists the built-in theme and installed themes with Apply/Delete,
  uploads a ZIP, and reloads the list.
- `storage.c`: face JSON seeding now skips files that already exist, so
  an asset-version bump cannot overwrite the user's edited `temps.json`.
  Missing faces are still seeded.
- **Original 6x8 font**: `font6x8.h` + `pixel6x8_map.h` replace the
  horizontally squeezed Public Pixel 8x8 fallback. Glyphs are real 5x7
  (column-major, bit 0 top) in a 6x8 cell from the Adafruit/TFT_eSPI
  GLCD ASCII/CP437 table plus the original project's CYR/LAT glyphs and
  UTF-8 mapping. `display_draw_text_6x8()` uses 5 columns per glyph;
  width remains `n*6*size-size`. The native 8x8 Public Pixel path for
  large built-in text is unchanged.
- Memory stays safe: `full_frame=false` remains (band renderer); theme
  BSS adds ~11 KB for the five decoded icons. OTA to v0.13.0 showed
  ~93–96 KB free heap. Tested: 8 faces listed, theme ZIP installed,
  listed, applied, two themes stored, default applied, both deleted,
  active theme persisted over reboot.

## What was fixed in 0.12.3 (2026-12-26)

- v0.12.0–v0.12.2 suffered a memory regression. `facepack_list()` and
  `facepack_install_json()` allocate a temporary `facepack_t` plus the
  jsmn token array. With `s_qr` still static and the full-frame display
  buffer active, free heap fell to ~22–33 KB with no contiguous 8–10 KB
  block: /api/faces returned only built-ins and uploads failed with
  "out of memory for parser".
- `app_main()` no longer calls `display_try_full_frame()` for now
  (temporary; full-frame code remains in display.c). The device uses the
  16-row band renderer and has ~90–112 KB free heap. `/api/info` shows
  `full_frame=false`.
- Memory reductions: `FP_MAX_TOKENS` 1024→528 (temps.json uses 513),
  `FP_MAX_TEXT` 96→64, `FP_MAX_WHEN` 64→32, `value_ref`/`max_ref`/`path`
  48→32; `s_qr` is now a pointer allocated only in `load_qr_from_storage()`
  and freed after the setup screen draws. Static DRAM: ~119 KB → ~109 KB.
- `/api/info` adds `data_ok` and `data_age_s`, updated after every data
  fetch (also cleared when the source changes).
- Tested on the actual device after OTA to 0.12.3: `/api/faces` returned
  8 entries (3 builtins + balance/demo-home/demo-neon/temps/terminal),
  still 8 after the web screen switch to MINI; `balance.json` upload
  returned 200; with `temps` active `data_ok=true` and `data_age_s`
  reset 0→5→0 during a 15-second observation.

## What was in 0.12.0 (2026-12-26)

- `facepack.c/.h`: `data.select` can be one query object or an array of
  up to 5. New `parse_selects()` and `parse_select_one()` implement:
  `into` (named output array), `match` (1 direct string field equality),
  `within` (1 field of an ancestor object — for `HardwareId`),
  `include`/`exclude` (up to 4/3 allowed/disallowed string values, OR for
  repeated keys), `fields` (up to 3 output mappings) and `group` (up to
  2 fields copied from the matching ancestor). The parser also validates
  unique `into` values and a union of at most 8 captured fields. The
  streaming selector emits one compact JSON object per query:
  `{"motherboard":[...],"ssd":[...]}`. Caps are deliberately small because
  the selector arrays are stored both in `s_active` and in the data-source
  snapshot.
- `fp_select_parser_t` (`sel_*`) replaces the single-query streaming
  parser. Frames keep all relevant string fields (union built at
  `sel_begin`); ancestor frames remain on the stack, allowing `within` and
  `group` lookup. Per-query output parts are built in RAM and combined at
  the end; no raw 73 KB LHM body is stored.
- `facepack.c`: `facepack_t` has `n_pages` and `fp_page_t pages[4]`
  (`first` layer index, `count`, `seconds`). `fp_parse` accepts top-level
  `pages: [{seconds, layers}, ...]` (1..4) or the old single `layers`.
  Shared layer limit is 24. `facepack_draw()` draws only the active page's
  layer range and auto-draws two page dots at y=232. `facepack_sync()`
  resets the page state when the package changes.
  `facepack_pages_tick()` (called from `main.c` only while the Mini
  screen is visible) advances according to each page's `seconds`, wraps,
  and returns true so the main loop forces a redraw. Tap still switches
  to the next mini-app.
- `main.c`: includes `app_control.h` APIs `app_request_screen()` /
  `app_current_screen()`. The main loop consumes the pending screen request,
  rejects hidden screens, closes the carousel, reloads the mini list for
  MINI and resets the weather sub-view. Web path:
  `POST /api/screen?value=0..4`; `/api/info` returns `screen`. The
  Settings tab has a "Device screen" card with five buttons; the active
  one is highlighted and hidden ones are disabled. Switching is applied
  on the next loop iteration, no reboot.
- `assets/faces/temps.json`: now 2 pages × 10 s, 24 layers total. Page 1:
  four cards (SSD 3 values, CPU 1, GPU 2, HDD 2) using the `ssd`, `cpu`,
  `gpu`, `hdd` arrays; page 2: one big card with three motherboard values.
  It uses 5 generic queries: motherboard `/motherboard` excluding
  `Temperature #3`; SSD `/nvme/2` excluding SensorIds
  `/nvme/2/temperature/2`, `/10`, `/11`; CPU `/amdcpu/0`; GPU
  `/gpu-nvidia/0`; HDD with two included SensorIds. `group` copies the
  ancestor `Text`/`HardwareId` into every result. Host check asserts
  array counts 3/3/1/2/2, names, an excluded SensorId and both page
  intervals.
- `web_i18n_map.json` refreshed for the new HTML strings; `assets_bootstrap.cpp`
  regenerated (5 faces).

## What was in 0.11.0 (2026-12-26)

- `facepack.c/.h`: package category is an explicit top-level
  `"kind": "clock" | "app" | "weather"`. Without `kind`, a package that
  uses external data becomes `app`, otherwise `clock`. `facepack_entry_t`
  now carries `kind` (legacy `miniapp` is `kind == APP`);
  `facepack_install_json()` has an extra `out_kind` argument.
- `web.cpp`: `/api/faces` and `/api/face-install` include `kind`;
  `/api/face` accepts only clock packages. New
  `POST /api/weather-face?value=<id>` (or `builtin`) validates a weather
  package and persists `g_settings.weather_face_id` (NVS `wfaceid`).
  `/api/info` includes `weather_face_id`. Installing a different kind
  under an active id resets that selection, and deleting a weather
  package clears it.
- `main.c`: mini-app list includes only `kind == APP`. Weather screen calls
  `screen_face_id()` with `weather_face_id`; when that package loads and
  has kind `weather`, `render_ui()` draws it through `facepack_draw()`.
  The generic weather background/tokens still apply. A wrong-kind active
  package falls back to the built-in Open-Meteo screen.
- `assets/index.html`: kind filtering in Clock, Mini apps and the new
  Weather JSON section. The only JSON file input/upload card is in Mini
  apps. Weather has a selector plus its own list; Clock keeps its list.
- `facepack.c` data sources: the 0.10.0 `data.format: "lhm-temps"` and
  its LHM-specific parser were removed. A generic `data.select` is parsed
  into `fp_select_t` (up to two `match` string fields, up to four `fields`
  mappings and `into`). The stream tokenizer recursively walks any JSON
  object tree, matches direct string fields and copies the mapped direct
  string fields into a compact array such as
  `{"temps":[{"name":"...","value":"...","id":"..."},...]}`.
  No raw body/token array is stored for this path; the output stays under
  the existing 8 KB data limit and is read by normal `{json.*}` paths.
  A package can change the query without firmware changes (tested with a
  different non-LHM schema). Plain raw JSON remains for documents under
  8 KB / 512 tokens. `data.refresh` minimum is 5 s; table `rows` max is 16.
- New `assets/faces/temps.json` (kind `app`, name "Температуры ПК"):
  `data.url` is `http://192.168.50.176:8085/data.json`, refresh 10 s;
  `data.select.match` is `{"Type":"Temperature"}`, fields map
  `name←Text`, `value←Value`, `id←SensorId`, `into:"temps"`. The table
  shows `{r.name}  {r.value}` with 12 px rows. Existing built-in faces
  state their kind explicitly (`clock` for demo-neon/terminal, `app`
  for demo-home/balance).
- Host tests: the real 73 KB LHM response yields 15 objects and a
  1,179-byte compact JSON (`temps[4].name` = Core (Tctl/Tdie), value with
  a real °C sign); a second test with `tag/sensor/reading` fields also
  selects the expected two objects.
- v0.9.2 stays withdrawn; the SPI clock remains at the working 40 MHz.

## What was in 0.9.3 (2026-12-25)

- `board.h`: `LCD_PIXEL_CLOCK_HZ` is back at **40 MHz** (was 80 in 0.9.2).
  v0.9.2 did not pass the hardware test: the screen went dark and stayed
  dark. 0.9.3 is a recovery release and behaves like 0.9.1.
- Everything from 0.9.1/0.9.0 has been preserved.

## What was in 0.9.2 (2026-12-25) — WITHDRAWN, DO NOT FLASH

- `board.h`: `LCD_PIXEL_CLOCK_HZ` raised from 40 to 80 MHz. The screen did
  not turn on after that on hardware; the version is withdrawn.
- Everything else is unchanged relative to 0.9.1: Flip without the 20 ms
  pause, HTML localization, the carousel-screen block move, optional
  full-frame buffer, removed TAP lockout and the real face_id fix.

## What was in 0.9.1 (2026-12-25)

- `board.h`: `LCD_PIXEL_CLOCK_HZ` raised from 20 to 40 MHz (as in the
  original firmware) for faster frame/strip transfers; revert to 20 MHz
  if artifacts appear.
- `main.c`: during Flip animation the loop now calls `vTaskDelay(0)`
  instead of sleeping 20 ms, so it immediately draws the next frame.
  `s_frame_t` still uses real time (280+90 ms): the animation gets more
  frames rather than becoming shorter.
- `display.c`: `display_draw_text`/`display_draw_text_6x8` skip rows
  outside the current 16-row band before the pixel pass.
- Everything from 0.9.0 is preserved: `WEB_I18N`, the `screenOrderList`
  move to `tab-settings`, the full-frame buffer with `full_frame`/`heap`
  in `/api/info`, the removed 400 ms TAP lockout and the face_id mini-app fix.

## What was new in 0.9.0 (12/25/2026)

- HTML localization: `assets/web_i18n`-dictionary `WEB_I18N` built into
  `index.html` for EN/DE/FR/PT/ES/IT (RU - original). `webTr()` and
  `webApplyLanguage()` translate static and dynamic text
  nodes, attributes placeholder/title/aria-label; MutationObserver catches
new nodes; after changing the language `location.reload()`. Generator:
  `tools/gen_web_i18n.py`, cache `tools/web_i18n_map.json`.
- Block `screenOrderList` moved to `<section id="tab-settings">`.
- `display.c`: Added optional fullscreen frame.
  `display_try_full_frame()` is called in `app_main` after Wi‑Fi/web/
  background tasks and tries (1) RGB565 115200 bytes, (2) 8-bit
  palette frame 57600 bytes (up to 256 colors), (3) leaves band-mode.
  In full screen mode `display_clear/fill/text/mono` is written to the frame,
  `display_flush()` on the last stripe sends a full frame;
  for 8-bit mode, the frame is converted to RGB565 by 16 lines.
`display_full_frame()` is given to `/api/info` as `full_frame`,
  next to `heap = esp_get_free_heap_size()`. If `full_frame=false`,
  This means that the buffer was not enough and the same stripe fallback remained.
- `fp_data_task`, URL/token/branches/tables and face_id fix -
  from 0.8.0, no changes.

## What was new in 0.8.0 (12/25/2026)

- **Real bug “The clock shows a mini-app”:** `g_settings.face_id` could
  be the id of the mini-app - it was set by the old “Show” button in the list
  mini-apps or general `<select>` clock faces. CLOCK screen draws
  `face_id`; tapping on it changed focus_hide, so it seemed that “The clock is not
are opening”, but in fact it was a mini-app opening. Corrections:
  - web: `loadFaces()` excludes `miniapp` from `faceSel` and
    `customFaceList`; the `Показать` button has been removed from mini-app lines;
  - `/api/face` returns 400 `miniapp is not a clock face` for mini-app;
  - `main.c`: when booting after `mini_reload()` saved `face_id`,
    which turns out to be a mini id, is reset to `classic` from `settings_save()`;
  - `screen_face_id()` for CLOCK returns `classic` if face_id is all
    it turned out to be a mini-app;
- **Removed 400ms TAP blocking** `s_last_tap_ms`; tap handler
  restored as in 0.7.0. The rattling hypothesis was incorrect.
- **JSON URL data source** in `facepack.c`:
  - `facepack_t`: `data_url[220]`, `data_token[160]`, `data_header[40]`,
    `data_prefix[24]`, `data_refresh_s`;
  - parsing the top level `"data":{"url","token","token_header","token_prefix","refresh"}`;
  - `fp_data_task` (stack 8192, priority 3) does HTTP GET in the background,
    sends `Authorization: Bearer <token>` by default (can be changed
    `token_header`/`token_prefix`), reads up to 8192 bytes and parses jsmn
    (512 tokens); `crt_bundle_attach = esp_crt_bundle_attach` (HTTPS);
  - `facepack_data_init()` is called in `app_main` after `weather_init`;
    data is stored under a mutex, `refresh` by default 300 sec
    (30..86400); when changing the package, the data is cleared;
  - `{json.path.to.value}` and `{j.path...}` in the text; `{json..}` to `when`
comparisons (`=`, `<`, `>`, `<=`, `>=`, truthiness, `!`);
    `value`/`max` y `bar` — `json....`/`j....`;
  - new layer type `table`: `path`, `rows` (default 3, max 12),
    `row_height` (default 20), `text` - template with `{r.field}` /
    `{row.field}` for the current row of the array; `{json....}` is available and
    inside the template; if there is no array, `--` is drawn;
  - `FP_MAX_TEXT=96`, `FP_MAX_WHEN=64`, `value_ref/max_ref[48]`;
  - `fp_json_get`/`fp_json_array_count` checked by host test
    (`JSON path tests: OK`, `table/data parse tests: OK`).
- `STORAGE_ASSET_VERSION=0.8.0` - after OTA, HTML and
  4 built-in face files (`balance.json` remains via `{x.*}`,
  because the specific service URL has not yet been set).

## What was in 0.7.1 (experimental, DO NOT flash)

- Version with 400ms TAP blocking; the hypothesis was not confirmed, in 0.8.0
  logic removed. Do not use.

## What was new in 0.7.0 (12/25/2026)

- `draw_carousel_contents(int band_y)` now draws one selected screen:
  icon ×4 (128×128), large signature ×3, dots according to the number of visible screens,
  hint. The order is taken from `g_settings.screen_order`, hidden
  (`screen_hidden`) are skipped; `s_carousel_index` - index in visible
  list. If the current/start screen is hidden, the first visible one is selected.
- `settings`: `screen_order[5]`, `screen_hidden`, `mini_order[192]`
  (NVS `scrorder` blob, `scrhide`, `miniorder`). Added to `/api/info`
`screen_order`, `screen_hidden`, `mini_order`; new POST handles
  `/api/screen-order?s0..s4&hidden=` and `/api/mini-order?order=...`.
- Web panel: “Clock → Screens in the carousel” (▲▼, hiding, at least one
  visible), “Miniapps” (▲▼, order is maintained). JS verified
  `node --check`.
- `mini_reload()` applies `mini_order` to installed mini-applications,
  saves the currently selected id, appends new applications to the end.
  The change `mini_order` from the web is picked up in the main loop.
- Boot splash: `boot_splash_draw()` (gradient, `WIN95_LOGO` ×4, `Windows 95`,
  `Pomodoro`), called after `display_init`; in `app_main` we are waiting for the rest
  to `BOOT_SPLASH_MS=5000`. Logo icon - `icons/win95/windows-logo.png`,
to `win95_icons.h` via `tools/gen_win95_icons.py`.
- New built-in mini-app `assets/faces/balance.json` (`balance`):
  large amount `{x.balance}`, `{x.currency}`, `{x.updated}`.
  `gen_bootstrap_assets.py` now places 4 face files. Script
  `tools/set_balance.ps1` sends the amount to `/api/apps/data`.
- The Settings screen uses `i18n_get(I18N_SCREEN_SETTINGS)` and
  `I18N_OTA_READY`; The RU/EN host check confirmed the language change.
- `STORAGE_ASSET_VERSION` = 0.7.0, so new HTML is written after OTA
  and `balance.json`.

## What was new in 0.6.0 - screens, carousel and touch (12/25/2026)

- Added five device screens: `DEV_SCREEN_CLOCK`, `FOCUS`, `MINI`,
  `WEATHER`, `SETTINGS` (`main.c`). The start screen is stored in NVS
  `boot_screen` (0..4, default 0 - Clock), set on the “Clock” tab
  web panel, sent to `/api/info`, saved via
  `/api/clock-prefs?boot_screen=…`.
- `s_carousel_open/s_carousel_index`: long tap on a regular screen
  opens the carousel, tap in the carousel switches the selection, long tap
  selects the screen. Icons – 4bpp `win95_icons.h` (generated
  `tools/gen_win95_icons.py` from `icons/win95/`), order
  clock/focus/mini/weather/settings; for Settings is used
  approved alternative icon `settings`.
- `render_ui()` now draws the screen by state, and not just the clock/focus:
  Focus screen includes idle view (`READY`, full ring, working time);
  the “Mini” screen scrolls through the installed `miniapp` through `facepack_list()`;
  the “Weather” screen draws a large `flip_weather_icon_draw` (scale 4),
  high temperature and switches `s_weather_view` 0/1/2; screen
  “Settings” draws a jumping tomato and IP.
- Pomodoro Ring: `draw_pomo_ring(accent, remaining, total)` now
  paints over `0..remaining/total*360` - start in full color,
  the edge of the arc goes counterclockwise; the track is dark.
- `weather.c`: request is being supplemented
  `&hourly=temperature_2m,weather_code&forecast_hours=6`;
`weather_info_t` received `hour_count`, `hour[6]`, `htemp[6]`,
  `hcode[6]`; parser - `parse_hour_times`, `parse_floats/parse_ints`.
- `settings`: `boot_screen` (NVS `bootscr`); `i18n`: screen signatures,
  `READY`, `NO MINI APPS`, `SCREENS`, carousel tip.
- A long tap no longer launches Wi-Fi SETUP: SETUP remains after
  web button or timeout 5 minutes without Wi‑Fi. 
- Autostart phases have not changed: `auto_start` default 1; after
  end of phase (and long break, from 0.5.11) next phase
  starts automatically.
- Host preview of new screens: `tools/host_ui_preview/` (not included in
IDF assembly), finished sheet: `dist/previews/device-ui-v060-contact-sheet.png`.

## What was new in 0.5.11 (12/25/2026)

- **The transition has been restored to the original after a long break:** in
  `advance_locked()` phase LONG resets `cycle_done=0` and starts
  `start_phase_locked(POMO_PHASE_WORK, auto_start)` (with auto-start=0 -
  paused working phase). We used to go to the clock screen.
- This does not change the meaning of the dots: Flip pill `today/dailyGoal` and dots
  `cycleDone % longEvery` - independent counters, as in the original.

## What was new in 0.5.10 (12/25/2026)

- **Fixed animation of the Flip weather icon.** Old
`flip_face_tick_weather()` did `display_begin_band(y)` + only
  `display_fill_rect(20,185,24,24)` + `display_flush()`. In the driver
  `s_band` - one 240×16 strip without storing the entire frame, so in each
  the stripe was sent the last drawn stripe (with IP) plus an icon;
  on the screen it looked like content moving from top to bottom.
- Now the function is called `flip_face_weather_due()` and only says
  that the 150ms step has changed; `main.c` calls the full `render_ui()` by band.
  The icon is still animated only inside 24x24, just a frame
  is redrawn entirely (as in a flip).

## What was new in 0.5.9 - Flip, remaining differences (12/25/2026)

- `flip_face.c`: 12h (`hour12`), focus-hide → humidity (`focus_hide`),
  `TOMATE_COMEMORANDO` upon reaching the daily goal, localized by `WD/MO`
  for EN/RU/DE/FR/PT/ES/IT, animated `wxPixIcon` (sun 4 frames,
  drift of clouds/fog, drops/snow, lightning).
- The weather icon is partially updated: `flip_face_tick_weather()` draws
  only 24x24 area on `(20,185)` each step is 150ms, no full frame.
  In `flip_face_render` the call has been improved: the animation step is passed to `flip_wx_icon`.
- `settings`: `hour12`, `focus_hide` (NVS keys `hour12`, `focushide`);
  `/api/info` returns both fields; `/api/clock-prefs?hour12=&focus_hide=`
  saves them. There are two checkboxes in the Clock web panel.
- `i18n`: added `I18N_HUMIDITY` (7 languages).
- **Limitations:** 12 hour mode now applies to Flip (not to
  Classic/Neon); localized Flip date made into separate tables
  `FLIP_WD/FLIP_MO`; the remaining screen dates are not localized.

## What was new in 0.5.8 - Flip from the original (12/25/2026)

- Added `main/flip_face.c/.h` - port `face_flip.cpp`:
  - original 588 points/18 contours **Bebas Neue** (numbers/colon),
    rasterization over 1/16 px coverage, `oldV/newV` pairs for each card;
  - cards: `FL_X0=8`, `FL_X1=124`, `FL_Y=40`, `FL_W=108`, `FL_H=124`,
    `FL_HALF=62`, `FL_EXT=4`, `FL_DTOP=17`; colors `FL_TOP/BOT/FG`;
- non-blocking animation: `FL_T_FALL=280 мс` (`180*(t/T)^2`) +
    `FL_T_BOUNCE=90 мс` (`180 − 10*sin(π*(t−T)/90)`); condition
    `old/new/shown` to `flip_face.c`; fast redraw every 20ms does
    main loop in `main.c`;
  - `flipStatic` and `flipTopHalf`/`flipBottomHalf` ported with direct
    drawing to the display strip via `display_fill_rect` (without framebuffer);
  - date `WD DD MO` at the top `y=12`, two pills `PL_Y=172`, `PL_H=50`:
    on the left are the original weather sprites (`flip_wx_icons.h`,
    `flip_wx_icon` - static frame `wxPixIcon`) + temperature,
    right - `TOMATE_FELIZ` + `сегодня/цель`; IP `y=229`;
- color focus-goal, colors of cards/text/Pill - from `ui_kit.h` original.
- `main.c`: old `flip_card`/`draw_flip_contents` removed; challenge
  `flip_face_render(now, band_y)` inside the stripe render. Background Flip
  Now black, like the original. When switching to another screen
  `flip_face_leave()` resets the state to avoid a false flip.
- **Build:** `idf.py -B cmake-build-esp32 build` (uses existing
  folder; `build/` is not created). `build.ps1` has already been transferred to it.
- Icon animation, 12h, focus-hide and
  date localization - they were added in 0.5.9 (see above).

## What was new in 0.5.7 (12/25/2026)

- **Animation of the completion of the phase, as in the original.** `pomodoro.c` sets
  `celebrate` for 4 seconds after the natural end of the phase (`tick` →
  `advance`, not with manual skip/reset). Added to `orig_pomo_icons.h`
  `SPR_TOMATE_FIM` (16x20, 6 frames, 160 ms, 4bpp); drawn in
  `(104,138)` scale 2 instead of the usual tomato+icons. Main loop
  redraws the screen every 100ms until `celebrate`.
- **Checking points against the original:** in `uiRenderPomodoro`
  `total = longEvery?longEvery:1; done = phase==LONG ? total : cycleDone % total;`
  filled dots - completed focus sessions of the current cycle (not “today”);
  During the long break, everyone is filled. Our firmware has the same formula.
- `i18n`: classes → `READING/STUDYING/CODING/TASKS/DRAWING` (and analogues on
other languages), `PAUSED`/`ends`/`BREAK` short as in the original.
- In the original screen there is no constant swaying of the tomato: in the usual
  in this state it is static, only the final `SPR_TOMATE_FIM` is animated.

## What was new in 0.5.6 (12/25/2026)

- **Pomodoro screen is now like the original `uiRenderPomodoro`:**
  ring of 360 circles of radius 6 at radius 110 (center 120,120), progress
  from the top point clockwise; phase colors coral / green / blue;
  label activities (`READING/STUDYING/CODING/TASKS/DRAWING`) or
  `BREAK`/`LONG BREAK`; large DM numbers according to layout
  `{44,79,132,167}, y=70, p=6, colonX=117`; when paused, the numbers fade and
the colon flashes once every 2 s; cycle points by `long_every` (filled
  coral, empty - ring MUTED); tomato 32×32 (`86,144`, scale 2) and
  activity/coffee icon 32×32 (`122,144`); status centered y=186:
  `ends HH:MM` or `PAUSED`. The title and old tooltips have been removed.
- Transferred the original 16×16 4bpp sprites `SPR_LIVRO/CADERNO/NOTEBOOK/
  PRANCHETA/PALETA_PINTOR/CAFE` в `main/orig_pomo_icons.h` and table
  DM 5x7 in `main/main.c`.
- Assembly now into **existing** `cmake-build-esp32`
  (`idf.py -B cmake-build-esp32 build`), and not into the new `build/`.
  `build.ps1` also writes to `cmake-build-esp32` and assembles a factory there.

## What was new in 0.5.5 (12/25/2026)

- **Facepack pixel text has been translated to the original 6×8 metrics.** B
  `display.c` added `display_draw_text_6x8()` and
  `display_text_width_6x8()`: Public Pixel 8x8 glyph is compressed into 6 columns,
  pitch `6*size`, width `n*6*size - size`. Facepack text layers use
  them; inline C-faces remained at 8x8.
- This fixes the cropped last digit of `terminal.json` in the photo:
  "03:46" at `x=10,size=6` is now 174 px wide and ends
  at 184 px.
- The rest is from 0.5.4: language text objects `{pt,en,es}`, bar variables
  `sec/min/hour/focos/hum`, `{UNIT}` = C/F, `{HUM}`, `{CITY}`, `{BEST}`,
`{RAIN}`, humidity in weather query, built-in `terminal.json`.
- The rest of the gallery fonts, layers, animation and mini-app contract are yet to come.

## What was in 0.5.4 - compatibility with the gallery, stage 1 (12/25/2026)

The goal is to install `.json` from the original gallery `smalltv-pomodoro` without
edits Done:

- **`terminal.json` (author davicorrea0) is built in as an example and passes
  host parser+render check**: 14 layers, 11 texts, `bar focos`.
- `text` can be an object `{pt,en,es}` - selected by `language`
  (for ru/de/fr/it take en, fallback es/pt).
- `bar.value`: `sec`, `min`, `hour`, `focos`, `hum` (original semantics;
`focos` max = daily target).
- Tokens: `{UNIT}` → `C`/`F` (as in the original; `°` is written separately),
  added `{HUM}`, `{CITY}`, `{BEST}`, `{RAIN}`. Added to weather request
  `relative_humidity_2m`.
- `demo-neon` updated to `{TEMP}°{UNIT}`.

Audit of 46 gallery packages: 34 format 1, 12 format 2; only 2 use
exclusively pixel text and base layers (and one of them with animation). The rest require large fonts (outfit 28, bebas 11,
dm/geo/righteous/dseg), sprite animations (76), motion (46), overlay (12),
hand/arc/ticks/weather/mascot. Therefore, compatibility occurs in stages:

1. **Foundation (0.5.4, ready).** Text objects, bar variables,
   tokens, humidity, first original package `terminal`.
2. **Fonts:** port/rasterize `dm`, `geo`, `dseg`, `bebas`,
   `outfit`, `righteous`; metrics `pixel` 6×8 (metrics made in 0.5.5,
   other fonts - not yet).
3. **Layers:** `hand`, `ticks`, `arc`, `weather`, `mascot`, `plant`; `color:none`,
   `glow/pulse`, `overlay`.
4. **Animation:** sprites `frames/fps` up to 16 frames, limits 12×32×32, `motion`.
5. **Miniapps:** contract `/api/apps/data` (fields/TTL/responses), access key,
   `/api/apps/show`; tests on original mini-app packages.

While **not supported** listed in paragraphs. 2–5 things; files with them
are rejected by the parser with the message, other people's faces are not disguised as ours.

## What was new in 0.5.3 (12/25/2026)

- **Mobile CSS fix.** In `@media(max-width:760px)` `.tabs` only had
  `position:fixed; bottom:0`, but inherited `top:16px` from the desktop rule
  `position:sticky; top:16px`. Because of this, the fixed bottom panel
  stretched almost to the entire screen and covered the page. Added
  `top:auto`. For ≤420 px: less padding/font of tabs, `.grid2` into one
  column. The version was raised only because of this (assets `0.5.3`).

## What was new in 0.5.2 (12/25/2026)

- **7 screen languages.** English, Russian, German, French, Portuguese,
  Spanish, Italian. `language` (NVS, 0..6; default 1=Russian),
  `POST /api/language?value=N`, field `language` in `/api/info`.
Translated Pomodoro phases, activities, `TODAY`, hints, “waiting for time”,
  setup-fallback, weather descriptions and rain suffix.
- **Font.** `font8x8.h` replaced by table CC0 **Public Pixel** (GGBotNet):
  ASCII + Latin-1 + Cyrillic + punctuation, 303 glyphs, binary search
  codepoint. In `display.c` UTF-8 decoder; `display_text_width()` counts
  codepoints. License - CC0 (see header `font8x8.h`).
- **Compact weather line** with translated labels:
  `+1°C ОБЛАЧНО В:+1/Н:-3`; rain is a localized suffix. Width ≤ 30 characters.
- **Limitation:** static signatures of the web panel are still in Russian; language
  switches the screen and weather descriptions in the card. Full translation of the web panel -
separate task.
- Flip and other major plan items (Pomodoro presets/garden/achievements,
  autosave forms, new facepack fonts, key/`/api/apps/show`)
  were not included in 0.5.2.

## What was new in 0.5.1 (12/25/2026)

- **Degree.** `display_draw_text()` understands UTF-8 `°` (`0xC2 0xB0`) and draws
  its separate 8x8 glyph; the width of the text considers it to be one character. String
  weather - `+1°C CLOUDY  H:+1 L:-3`; facepack received the token `{UNIT}`.
- **Weather.** In settings: show/hide, °C/°F, rain warning,
  **search for a city by name** (Open-Meteo Geocoding, `language=ru`, up to 5
results: name/admin1/country + coordinates). Coordinates are in the attachment
  "Additional." New NVS fields: `weather_units`, `weather_rain`,
  `weather_city`; old `weather_on/lat/lon` saved.
  `/api/weather-config` now accepts optional `on`, `units`, `rain`,
  `lat`+`lon`(+`name`); new `/api/weather-geocode?q=…` (GET).
  In `{TEMP}/{TMIN}/{TMAX}`, `draw_weather_line()` and web card the temperature
  converted into selected units; with `weather_rain` and rain in
  current/3-day forecast line gets `RAIN`.
- **This is part of a major release announced.** Flip, rest of Pomodoro,
  autosave, facepack extension and /`/api/apps/show` key for mini-apps
still to come - see notes in the root `README.md`.

## What was new in 0.5.0 (12/25/2026)

- **JSON clock faces (facepack v1).** The clock face is described by a JSON file in
  `/storage/faces/<id>.json`; installation/selection/removal - from the page, without
  flashing. The kit includes built-in examples `demo-neon` (regular clock) and
  `demo-home` (mini-app, fields `x.temp`, `x.hum`, `x.state`).
  - Format: `format`, `id`, `name`, `bg`, `sprites`, `layers`;
    layers `rect` (color, rounding `r`, `stroke`), `line`, `text`, `sprite`,
    `circle`, `bar` (numeric `value`/`max` or `x.field`).
  - Font only `pixel` (our 8×8), scale 1–8. Sprites up to 24x24:
`pal` (up to 15 colors) + `px` lines; `frames` uses only the first frame.
  - Tokens: `{HH}`, `{H}`, `{MM}`, `{SS}`, `{DD}`, `{MO}`, `{MON}`, `{WD}`,
    `{YYYY}`, `{AMPM}`, `{TEMP}`, `{TMIN}`, `{TMAX}`, `{UNIT}`, `{WX}`, `{IP}`, `{SSID}`,
    `{FOCOS}`, `{META}`, `{STREAK}`, `{VER}`, `{x.field}`.
  - `when`: `day`, `night`, `weather`, `noweather`, `rain`, `dry`, `goal`,
    `nogoal`, `streak`, `wifi`, `nowifi`, `x.field`, `!x.field`,
    `x.field=value`, `!x.field=value`.
  - Colors: `#rrggbb` or names `accent`, `text`, `muted`, `dim`, `card`,
    `card2`, `bg`, `work`, `short`, `long`, `sun`, `cloud`, `rain`, `white`,
    `black`.
  - Engine limits: JSON < 24 KB, up to 24 layers, 3 sprites, 1024 JSON tokens.
    **Not supported:** sprite animation, fonts other than `pixel`,
    `arc/ticks/hand`, `weather/mascot/plant`, pictures, `motion`/`overlay`,
    language object strings. This is a subset, not the full format of the original.
  - Built-in `classic`, `neon`, `flip` remain C code. The selection is stored
    line `face_id` in NVS; old numeric setting migrates
    (0→classic, 1→neon, 2→flip).
- **Pomodoro.** Four original tomato sprites are ported (16x16,
scale 3): `focado` - focus, `feliz` - goal of the day completed, `relax` - break,
  `dormindo` — pause; rocking when working. Added focus activity
  (`Чтение/Учёба/Программирование/Задачи/Рисование`), on the screen
  `FOCUS - CODE`. Saved progress ring, `ENDS HH:MM`, Today/Goal,
  RTC session recovery, 7-day statistics and series.
  Annual “garden”, session presets, individual achievements and the full set
  The original animations have not yet been transferred.
- **Tabbed panel** (inspired by the original PAINEL): left on
  computer, bottom on the phone - `Часы`, `Фокус`, `Миниаппы`, `Погода`,
  `Настройки`. In the “Clock” there is a clock face, JSON setting, brightness, night mode;
in “Focus” - timer/activity/settings/statistics; in “Weather” - summary and
  coordinates; in “Settings” - firmware and Wi‑Fi; in "Miniapps" - a list,
  data and example. The “Save” buttons in forms remain for now (autosave
  as in the original - they didn’t do it).
- **Miniapps.** JSON package with external `x.*`. Data is sent via POST request
  to `/api/apps/data`: `{"ttl": 900, "values": {"temp": 22, "hum": 58, "state": "HOME"}}`.
  `ttl` 10..86400 sec, name `[a-z0-9_]{1,8}`, value up to 24 bytes, up to 16 fields.
  Fields and TTL live in RAM; after expiration `{x.field}` → `--`. On the page
  The “MiniApps” tab shows fields/TTL and can send test data.
  **No authorization** - anyone on the local network can send values
(the original API has a key; ours is a prototype).

### What was new in 0.4.0

Name Pomodoro; AP `Pomodoro-Setup` / password `pomodoro`; RTC saving
Pomodoro sessions; night brightness; three built-in clock faces (Classic/Neon/Flip); weather
Open-Meteo (current + 3 days, default coordinates Moscow); up to 5 Wi‑Fi networks
with the choice of the strongest, repeated scan and “Forget”; auto-SETUP in 5 minutes;
HTML/QR and new APIs.

## Iron

| Signal | GPIO |
|---|---|
| ST7789 SCLK | 18 |
| ST7789 MOSI | 23 |
| ST7789 DC | 2 |
| ST7789 RST | 4 |
| ST7789 CS | GND (SPI mode 3 required) |
| Backlight | 25, active-low (0 = enabled), LEDC PWM |
| Touch field (T9) | 32 |

SPI: 20 MHz, DIO, 80 MHz. Markup: `app0` 0x10000/0x220000,
`app1` 0x230000/0x220000, `spiffs` 0x450000/0x3B0000 (LittleFS),
`otadata` 0xE000/0x2000. The CMake project is called `pomodoro`, so
binaries - `cmake-build-esp32/pomodoro.bin`,
`cmake-build-esp32/pomodoro-factory.bin`.

## Update to v0.5.0 via OTA

1. Open `http://<IP>/` clock (v0.4.0).
2. `Настройки → Прошивка` → `dist/pomodoro-0.5.0-ota.bin` → “Update”.
3. After reboot, version `0.5.0`; auto-update of assets `0.5.0`
   will rewrite the HTML, QR, version marker and create two demo packages
`/storage/faces/demo-neon.json` and `/storage/faces/demo-home.json`.
   Custom `/storage/faces/*.json` are not touched.
4. Open the page again: tabs “Clock/Focus/Miniapps/Weather/Settings”.
   `demo-neon` can be selected in the “Clock”; `demo-home` - in “Miniapps” →
   "Show." Checking the mini-app: “Send test data” button →
   the screen should show `temp/hum/state` and a clock; after 300 from the field they will become `--`.

## Facepack and mini-apps

- The directory `/storage/faces` is created at startup. Files are written atomically
  (`.part` → `rename`).
- `POST /api/face-install` (body - JSON, ≤24575 B) checks the package, writes
  `/storage/faces/<id>.json` and returns `{ok,id,name,miniapp}`.
- `GET /api/faces` returns built-in and installed packages
  (`id,name,builtin,miniapp`), `POST /api/face?value=<id>` selects a face,
  `POST /api/face-delete?id=<id>` deletes. When removing an active package
  the selection switches to `classic`.
- Miniapp - a package where there is `{x.*}`/`x.*` in the conditions or `bar`. He is not
  separate code: draws the same `facepack.c`.
- Storage `appdata.c`: up to 16 fields in RAM; `POST /api/apps/data` - JSON
  `ttl`+`values`, `GET /api/apps/data` — `{"on":N,"f":[[name,value,ttl],...]}`.
  Expired fields are removed when read/updated.
- `jsmn.h` - MIT, vendor JSON tokenizer (license text inside).

## Pomodoro

Settings: focus 25, short 5, long 15, long every 4, auto start,
goal 8, activity 0. Activity and duration change in “Focus → Settings”
Pomodoro." A short touch on the clock - start, on the Pomodoro screen - pause /
continue; hold for 2.5 s - SETUP. “Skip” buttons (does not count
Focus), Reset and Settings - on the web page.

Screen: time, phase, `ENDS HH:MM` (while working), progress ring 44px around
sprite, tomato sprite from the original, activity line, `TODAY n/цель`,
hint. Status (`phase`, `remaining_ms`, `total_ms`, `running`,
`cycle_done`) is written to `RTC_NOINIT` on each tick/command and
restored after `esp_restart`/OTA; after complete blackout
may not be saved. In SETUP the timer is set. Settings/statistics in NVS.

Statistics: today, goal, series (7 days each, counted in the UI), total
focus sessions/minutes and 7-day bars. `pomodoro.c` stores daily slots (7) and
general results; annual history/achievements not realized.

## Weather, brightness, Wi‑Fi (from 0.4)

- Weather: Open-Meteo HTTP, background task every 15 minutes (error → retry
  in 2 minutes), `current.temperature_2m/weather_code` + 3 days `daily`.
  By default Moscow (55.7558, 37.6173), changes in “Weather”. On the screen
  string `+1C CLOUDY H:+1 L:-3`; the tab shows 3 days. Without data - `--`.
- Brightness: LEDC 5 kHz/10 bit/GPIO25, active-low; daily 100% by default.
  Night mode according to local time (`night_on=0` by default; blank
  23:00–07:00, 20 %); `settings_effective_brightness()`.
- Wi‑Fi: up to 5 networks (`wifi_list`), migration from old `ssid`/`pass`; at
  start scanning and choosing the strongest available; after losing connection 12 attempts
  (5 s each) → repeat scan; auto-SETUP after 300 s. In SETUP APSTA without
  `esp_wifi_connect`. List of networks and “Forget” in “Settings”.
- Touch: touch_sens channel GPIO32; tap/long press; baseline calibration.

## Assembly

ESP-IDF 6.0.2 (`D:\esp\v6.0.2\esp-idf`), PowerShell:

```powershell
cd E:\Install\ESP\Pomoodoro\firmware
Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass -Force
.\build.ps1
```

Result: `cmake-build-esp32/pomodoro.bin` (OTA) and
`cmake-build-esp32/pomodoro-factory.bin`
(full image with 0x0; `otadata` clean). CLion: profile `ESP32-Debug`,
toolchain `ESP32-Xtensa`, env `D:\esp\espidf_clion_env.bat`; after the shift
CMakeLists do Reload CMake Project.

After changing HTML/QR/`assets/faces/*.json`:

```powershell
python tools\gen_qr_setup.py            # assets/qr_setup.bin + preview
python tools\gen_bootstrap_assets.py    # main/assets_bootstrap.cpp/.h (HTML, QR, faces)
```

Then raise `STORAGE_ASSET_VERSION` to `main/storage.c` (now `0.5.0`):
When you first start it will overwrite assets in LittleFS and create demo packages.
Version - `main/board.h` (`POMO_VERSION`) + `CMakeLists.txt` (`PROJECT_VER`).
After the edits `main/board.h`/`web.cpp` a complete rebuild is needed.

## API v0.5 (GET/POST; parameters are in the query string, unless otherwise stated)

| Path | Destination |
|---|---|
| `/api/info` | status/settings/Pomodoro/weather/week/saved_networks |
| `/api/ota` (POST, body bin) | OTA |
| `/api/wifi`, `/api/wifi-forget`, `/api/setup`, `/api/exit-setup` | Wi‑Fi |
| `/api/scan` (GET, SETUP) | list of networks |
| `/api/pomo?cmd=…`, `/api/pomo-config?…` | timer and settings (including `activity`) |
| `/api/brightness`, `/api/night`, `/api/face`, `/api/face-delete` | appearance |
| `/api/faces` (GET) | built-in and installed packages |
| `/api/face-install` (POST, body JSON) | check and install package |
| `/api/weather-config`, `/api/weather-refresh` | weather |
| `/api/apps/data` (GET/POST JSON) | mini-app fields |

## Where is it?

| File | Destination |
|---|---|
| `main/main.c` | launch, modes, Classic/Neon/Flip built-in clock faces, Pomodoro screen, sprites, brightness, SNTP, touch |
| `main/facepack.c/.h` | JSON engine, `/storage/faces`, installation/list, C-layer renderer |
| `main/flip_face.c/.h`, `main/flip_wx_icons.h` | Flip from the original: Bebas contours, 3D flip, date, weather and focus pill |
| `main/appdata.c/.h` | RAM storage `x.*` with TTL, JSON API for mini-apps |
| `main/jsmn.h` | MIT JSON tokenizer |
| `main/pomodoro.c/.h` | timer, statistics in NVS, session in RTC_NOINIT |
| `main/settings.c/.h` | brightness/night, face_id, activity, weather, Pomodoro settings |
| `main/weather.c/.h` | Open-Meteo task/parser |
| `main/wifi.c/.h` | list of networks, strongest, scan, APSTA, reconnect |
| `main/captive.c/.h` | wildcard DNS |
| `main/storage.c/.h` | LittleFS, seed assets and JSON packages by version |
| `main/web.cpp` | HTTP/API, captive redirect, JSON |
| `main/display.c/.h` | ST7789 240×240, 16px stripes, LEDC |
| `main/touch.c/.h` | touch_sens |
| `main/board.h` | pins, AP, version (`POMO_VERSION`) |
| `assets/index.html`, `assets/qr_setup.bin`, `assets/faces/*.json` | sources for FS |
| `tools/gen_qr_setup.py`, `tools/gen_bootstrap_assets.py` | generators |
| `sdkconfig.defaults`, `partitions.csv` | target/flash/partitions |

## Limitations 0.5.0

- Facepack is a subset of the original format (see above), not 1:1 compatible.
- Miniapps without an authorization key (the original has a key) and without `/api/apps/show`.
- Yearly history/garden, session presets, achievements and a full set of animations
  Pomodoro no; Autosaving of the panel as in the original is not done.
- Default weather Moscow, HTTP without TLS (for public coordinates).
- OTA page and API without password; trusted home network only.
- Image retention of the ST7789 panel (discussed) is not yet mitigated.
- Time zone is fixed (`MSK-3`), `LOCALE` C; screen font 8x8 without
  Cyrillic alphabet (interface messages are mostly English).
- `sdkconfig.defaults`: target ESP32, flash 8MB DIO 80MHz, OTA rollback.
