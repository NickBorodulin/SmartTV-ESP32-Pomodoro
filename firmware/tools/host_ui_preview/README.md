# Host UI preview

This is **not part of the ESP-IDF build**. It compiles the real
`main/main.c`, `main/flip_face.c` and `main/i18n.c` with small board stubs so
the 240×240 screen layout can be checked on a PC. `host_ui.c` sets a fake
snapshot/weather, renders the carousel, idle/running Focus, all three Weather
views, Settings and Flip, and writes PPM files to `out/`.

Example build from this folder (MinGW GCC):

```powershell
$gcc = 'D:\Program Files\JetBrains\CLion 2026.2.1\bin\mingw\bin\gcc.exe'
& $gcc -std=gnu11 -O1 -ffunction-sections -fdata-sections -Wl,--gc-sections `
  -Wno-implicit-function-declaration -D_POSIX_C_SOURCE=200809L `
  -I stubs -I ..\..\main -o host_ui.exe `
  host_ui.c ..\..\main\flip_face.c ..\..\main\i18n.c -lm
.\host_ui.exe
```

The committed review images live in `dist/previews/`; the generated PPMs and
the `.exe` are not kept. The stubs only replace board I/O, Wi‑Fi, weather,
facepack, NVS and the app entry point; the screen drawing code is the firmware
code itself.
