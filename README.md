<div align="center">
  <img src="ArtWork/mp64.webp" alt="mp64 icon" width="128">
  <h1>mp64</h1>
  <p><strong>Native Windows Commodore 64 Emulator</strong><br>
  MSVC C++NEXT 2026 (<code>/std:c++latest</code>) &middot; Win32 &middot; Direct2D &middot; Version 1.1.0</p>
</div>

---

## Features

- **Core C64 Emulation:** 6502/6510 CPU, VIC-II video, dual CIA 6526 timers/keyboard/IEC, and SID audio (**MOS 6581** & **MOS 8580** with mute toggle).
- **Video Standards:** Switchable **PAL (50 Hz)** and **NTSC (60 Hz)** timing with crisp aspect-preserved Direct2D rendering and fullscreen mode (`F11` / `Alt+Enter`).
- **1541 Disk Drive Support:**
  - Built-in **Virtual 1541** (`.D64`) and **True 1541 hardware emulation** (`.G64` / `.D64` with `1541.ROM`).
  - Integrated browsable **Attach 1541 Disk Image** dialog with editable path bar, folder navigation, shell icons, `Show all files` toggle, and remembered last folder.
- **Software Formats:**
  - Disk images: `.D64`, `.G64`
  - Programs: `.PRG`, `.T64` (auto-runs BASIC programs loaded at `$0801`)
  - Cartridges: `.CRT` (Types 0, 1, 3, 4, 5, 7, 8, 10, 15, 19, 32) and raw 8K/16K `.BIN`
  - Tape images: `.TAP` Datasette support
- **Controllers:** Port 1 & Port 2 supporting **Keyboard**, **XInput** (Xbox), **native Sony HID** (DualSense & DualShock 4 over USB and Bluetooth with LED/lightbar feedback), and **WinMM**. Includes Joystick/Paddles modes and interactive remapping saved to `controllers.ini`.
- **Save States:** Full machine snapshots (`.m64s`), plus instant **Quick Save (`F9`)** and **Quick Load (`F10`)**.
- **Themes:** **Auto (System)**, **Light**, and **Dark** theme modes across all windows, title bars, menus, and dialogs, synced live with Windows appearance settings and persisted in `mp64.ini`.
- **Developer & Debug Tools:** Debug window (`F12`) with step/resume, register & flag viewer, IRQ controls, memory/stack dumps, `POKE`, Disassembly window (export to `disam.txt`), and live CIA Debug Log.

## Documentation

- **Markdown Manual:** [Docs/mp64_Manual.md](Docs/mp64_Manual.md)
- **HTML Manual (offline, with Auto/Light/Dark toggle):** [Docs/mp64_Manual.html](Docs/mp64_Manual.html)

## Quick Start

### 1. Add ROM Files
Commodore ROMs may not be included in this repository. Place the following files in [`ROMS/`](ROMS/README.txt) if needed:

| File | Size | Required? |
| :--- | :--- | :--- |
| `CHAR.ROM` | 4 KB | Yes |
| `KERNAL.ROM` | 8 KB | Yes |
| `BASIC.ROM` | 8 KB | Yes |
| `1541.ROM` (or `DOS1541.ROM`) | 16 KB | Only for `.G64` true 1541 emulation |

### 2. Build (Visual Studio 2026 / CMake)
```powershell
cmake --preset vs2026-x64
cmake --build build --config Release
```
Alternatively, open `mp64.sln` in Visual Studio 2026 and build **Release | x64**.

### 3. Run & Test
```powershell
# Launch emulator
.\build\Release\mp64.exe

# Run headless verification suite
.\build\Release\mp64_tests.exe
```

## License & Attribution

**mp64** is licensed under the **PeggSoft Permissive Attribution License**.

- **Copyright (c) 2026 D. Matthew Pegg, PeggSoft**
- **Repository:** <https://github.com/LuckyElba/mp64>

See [LICENSE](LICENSE) for full license terms.
