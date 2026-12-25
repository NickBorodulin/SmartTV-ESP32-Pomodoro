# Windows 95 screen icons

Approved set for the v0.6.0 device carousel:

| Screen | File | Win95 resource |
|---|---|---|
| Clock | `time-date.png` | `time-date-32.png` |
| Focus | `run.png` | `run-32.png` |
| Mini-apps | `programs.png` | `programs-32.png` |
| Weather | `entire-network.png` | `entire-network-32.png` |
| Settings | `settings.png` | `settings-32.png` |
| Boot splash | `windows-logo.png` | `windows-logo-32.png` |

`settings.png` was chosen over the original proposal's `control-panel.png`.
`windows-logo.png` is used only by the 5-second Windows 95-style boot splash.

Source: [wieslawsoltes/Win95](https://github.com/wieslawsoltes/Win95/tree/main/public/os/assets/icons).

These are resources of the original Microsoft Windows 95 shell. They are used
here for a personal device UI; redistribution is the project owner's decision.
`firmware/tools/gen_win95_icons.py` converts the 32×32 PNGs into the compact
4bpp header `firmware/main/win95_icons.h` (index 0 = transparent).
