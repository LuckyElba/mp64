# mp64 User Manual

**mp64** is a native Windows Commodore 64 emulator built with MSVC C++NEXT 2026 (`/std:c++latest`), Win32, and Direct2D.

---

## Table of Contents

1. [Overview & Requirements](#1-overview--requirements)
2. [Getting Started](#2-getting-started)
3. [Keyboard Shortcuts & C64 Key Mapping](#3-keyboard-shortcuts--c64-key-mapping)
4. [Loading Software](#4-loading-software)
   - [1541 Disk Images (`.D64`, `.G64`)](#1541-disk-images-d64-g64)
   - [PRG & T64 Programs](#prg--t64-programs)
   - [Cartridges (`.CRT`, `.BIN`)](#cartridges-crt-bin)
   - [Datasette Tape (`.TAP`)](#datasette-tape-tap)
5. [Controllers (Joystick & Paddle Setup)](#5-controllers-joystick--paddle-setup)
6. [Video, Audio & Theme Settings](#6-video-audio--theme-settings)
7. [Save States & Quick Save](#7-save-states--quick-save)
8. [Debug & Developer Tools](#8-debug--developer-tools)
9. [Configuration & Data Files](#9-configuration--data-files)
10. [Building from Source & Running Tests](#10-building-from-source--running-tests)
11. [Troubleshooting](#11-troubleshooting)
12. [License & Attribution](#12-license--attribution)

---

## 1. Overview & Requirements

### System Requirements
- **OS:** Windows 10 or Windows 11 (x64)
- **Graphics:** Direct2D-capable display adapter
- **Audio:** Standard Windows audio output (for SID emulation)

### Required ROM Files
Place the following Commodore 64 ROM files in the `ROMS/` folder:

| File | Size | Purpose | Required? |
| :--- | :--- | :--- | :--- |
| `CHAR.ROM` | 4 KB | Character generator ROM | Yes |
| `KERNAL.ROM` | 8 KB | C64 KERNAL ROM | Yes |
| `BASIC.ROM` | 8 KB | C64 BASIC V2 ROM | Yes |
| `1541.ROM` (or `DOS1541.ROM`) | 16 KB | Commodore 1541 drive ROM | Only for `.G64` true 1541 hardware emulation |

#### ROM Search Order
`mp64` automatically searches for a `ROMS/` directory relative to the executable and current working directory:
1. `<exe_dir>\ROMS`
2. `<exe_dir>\..\ROMS`, `<exe_dir>\..\..\ROMS`, `<exe_dir>\..\..\..\ROMS`
3. `<cwd>\ROMS`, `<cwd>\..\ROMS`, `<cwd>\..\..\ROMS`

---

## 2. Getting Started

1. Launch `mp64.exe` (for example, `build\Release\mp64.exe`).
2. `mp64` automatically loads the ROMs and boots into the standard C64 BASIC `READY.` screen.
3. **Right-click** anywhere on the C64 screen (or press the keyboard Menu key) to open the main context menu:
   - Attach/eject 1541 disks (`.D64` / `.G64`)
   - Load `.PRG` / `.T64` files
   - Save/load emulator states and Quick Save/Load
   - Attach/detach cartridges (`.CRT` / `.BIN`)
   - Attach/play/detach Datasette tapes (`.TAP`)
   - Configure controllers
   - Switch Video Standard (PAL / NTSC) and Audio (SID 6581 / 8580, Mute)
   - Switch Theme (Auto / Light / Dark)
   - Warm Reset, Cold Reset, Stop/Resume Emulation
   - Toggle Fullscreen (`F11`) and Debug Window (`F12`)
   - Open **About mp64...** or Exit
4. You can resize the C64 screen window freely — the video output scales with aspect ratio preserved (nearest-neighbor pixel crispness).

---

## 3. Keyboard Shortcuts & C64 Key Mapping

### Emulator Shortcuts

| Key | Action |
| :--- | :--- |
| `F9` | Quick Save state to `quicksave.m64s` |
| `F10` | Quick Load state from `quicksave.m64s` |
| `F11` or `Alt+Enter` | Toggle Fullscreen |
| `F12` | Show / hide the Debug Window |
| `Alt+F4` | Exit `mp64` |
| Right-click / Menu key | Open main screen context menu |

### PC-to-C64 Keyboard Mapping

Letters (`A`–`Z`), digits (`0`–`9`), `Return`, `Space`, and Numpad digits/operators map directly to their C64 equivalents. Special and symbolic keys are mapped as follows:

| PC Key | C64 Key | Notes |
| :--- | :--- | :--- |
| `Esc` | `RUN/STOP` | Breaks BASIC programs |
| `Page Up` | `RESTORE` | Triggers CIA2 NMI (`RUN/STOP+RESTORE` resets BASIC) |
| `Tab` | `Commodore (C=)` | Used for graphics characters and color codes |
| `Home` | `CLR/HOME` | Moves cursor home (`Shift+Home` clears screen) |
| `Backspace` / `Delete` | `INST/DEL` | Deletes character left of cursor |
| `Insert` | `SHIFT+INST/DEL` | Inserts a blank space |
| `Arrow Right` / `Left` | `CRSR Right` / `Left` | Shift is handled automatically |
| `Arrow Down` / `Up` | `CRSR Down` / `Up` | Shift is handled automatically |
| `F1` – `F8` | `F1` – `F8` | Even keys (`F2`, `F4`, `F6`, `F8`) apply shift automatically |
| `Left Shift` / `Right Shift` | `L-Shift` / `R-Shift` | |
| `Ctrl` (`L`/`R`) | `CTRL` | Used for C64 color keys (`CTRL+1`–`8`) and `RVS ON/OFF` |
| `` ` `` (grave/tilde) | `←` (left arrow) | |
| `\` (backslash) | `£` (pound sign) | |
| `=` / `+` (`Shift+=`) | `=` / `+` | |
| `-` | `-` | |
| `;` / `:` (`Shift+;`) | `;` / `:` | |
| `'` / `"` (`Shift+'`) | `'` / `"` | |
| `[` / `]` | `[` / `]` | Mapped to shifted `:` / `;` |
| `,` / `.` / `/` | `,` / `.` / `/` | |
| `Shift+2` | `@` | Automatic C64 shift handling |
| `Shift+6` | `↑` (up arrow) | |
| `Shift+8` | `*` | |
| `Shift+1, 3, 4, 5, 7, 9, 0` | `! # $ % & ( )` | |
| Numpad `0–9`, `+`, `-`, `*`, `/`, `.` | Unshifted C64 digits & operators | |

> **Tip:** Any key currently bound to a C64 joystick port (for example, Arrow keys or Right Ctrl when Keyboard mode is enabled) is captured as controller input instead of typing into the C64.

---

## 4. Loading Software

### 1541 Disk Images (`.D64`, `.G64`)

Open the disk browser via **Right-click → Attach Disk (1541)...** or in the Debug Window via **Drive → Attach 1541...** / **Attach Disc...**.

#### Using the Disk Browser
- **`Folder...`**: Opens the Windows folder picker.
- **`Up`** (or `Backspace` in the list): Moves to the parent directory.
- **Path bar** + **`Go`** (or press `Enter`): Editable text box — paste or type any folder path, or a full path to a `.d64`/`.g64` file to jump straight to it and select it.
- **File list**: Displays `..` (parent folder), subfolders, and `.d64`/`.g64` disk images with shell icons, type, and size. Double-click or press `Enter` on a folder to open it, or on a disk image to attach it.
- **`Show all files`**: Reveals non-disk files in the current directory for reference.
- The last visited folder is automatically remembered in `mp64.ini` (`[Disk1541] LastFolder`).

#### `.D64` vs `.G64`
- **`.D64`**: Works immediately using the built-in Virtual 1541 (device 8), and also mounts into the hardware 1541 engine when `1541.ROM` is available.
- **`.G64`**: Requires a 16 KB `1541.ROM` (or `DOS1541.ROM`) in the `ROMS/` folder for true 1541 hardware emulation.

#### Common C64 Disk Commands
Once a disk is attached, type these on the C64 screen:
```basic
LOAD"$",8
LIST
LOAD"PROGRAMNAME",8,1
RUN
```
To load the first program on a disk:
```basic
LOAD"*",8,1
RUN
```
To eject the disk, choose **Eject Disk** from the context menu or **Drive → Eject Disk**.

---

### PRG & T64 Programs

Choose **Right-click → Load PRG / T64...** (or **Drive → Load PRG / T64...**).
- Loads the `.prg` or first entry of a `.t64` directly into C64 memory.
- If the load address is `$0801` (standard BASIC start address), `mp64` automatically types `RUN` and presses `Return`.

---

### Cartridges (`.CRT`, `.BIN`)

Choose **Right-click → Cartridge → Attach Cartridge (.CRT/.BIN)...** (or **Drive → Attach Cartridge...**).
- Automatically performs a **Cold Reset** so the cartridge boots immediately.
- Choose **Detach Cartridge** to remove it and cold-reset back to BASIC.

#### Supported Cartridge Types
- **Standard 8K / 16K / Ultimax** (Type `0`, plus raw 8K/16K `.BIN` images)
- **Action Replay** (Type `1`)
- **Final Cartridge III** (Type `3`)
- **Simons' BASIC** (Type `4`)
- **Ocean Type 1** (Type `5`)
- **Fun Play / Power Play** (Type `7`)
- **Super Games** (Type `8`)
- **Epyx FastLoad** (Type `10`)
- **C64 Game System** (Type `15`)
- **Magic Desk** (Type `19`)
- **EasyFlash** (Type `32`)

---

### Datasette Tape (`.TAP`)

Choose **Right-click → Datasette (Tape) → Attach Tape (.TAP)...** (or **Drive → Attach Tape...**).
- Attaching a `.tap` image automatically presses **Play**.
- On the C64 screen, type `LOAD` and press `Return` to begin loading from tape.
- Toggle **Datasette Play** from the menu to pause or resume tape playback.
- Choose **Detach Tape** when finished.

---

## 5. Controllers (Joystick & Paddle Setup)

Open **Right-click → Controllers Setup...** (or **Controllers → Setup...** in the Debug Window).

### Options
- **Port:** Select **Port 1 (Joy 0)** or **Port 2 (Joy 1)**. *(Note: Most C64 games use Port 2, while some use Port 1.)*
- **Mode:** Choose **Joystick** or **Paddles**.
- **Window Controllers:** Select from:
  - **None**
  - **Keyboard**
  - **XInput** (Xbox-compatible controllers)
  - **Sony HID** (native DualSense & DualShock 4 over **USB** and **Bluetooth**, with LED/lightbar feedback)
  - **WinMM** (legacy Windows joysticks and gamepads)

### Default Bindings

| Input | Keyboard (Port 1) | Keyboard (Port 2) | XInput | Sony HID (DS4/DualSense) | WinMM |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Top** | `Up Arrow` | `Numpad 8` | D-Pad Up | Left Stick Up (Axis 1 −) | Axis 1 − |
| **Bottom** | `Down Arrow` | `Numpad 2` | D-Pad Down | Left Stick Down (Axis 1 +) | Axis 1 + |
| **Left** | `Left Arrow` | `Numpad 4` | D-Pad Left | Left Stick Left (Axis 0 −) | Axis 0 − |
| **Right** | `Right Arrow` | `Numpad 6` | D-Pad Right | Left Stick Right (Axis 0 +) | Axis 0 + |
| **Fire 1** | `Right Ctrl` | `Numpad 0` | `A` | Cross (`X`) | Button 0 |
| **Fire 2** | *(Unassigned)* | *(Unassigned)* | `B` | Circle (`O`) | Button 1 |
| **Fire 3** | *(Unassigned)* | *(Unassigned)* | `X` | Square | Button 2 |

### Remapping Controls
1. Click any binding box (`TOP`, `BOTTOM`, `LEFT`, `RIGHT`, `FIRE 1`, `FIRE 2`, `FIRE 3`) — it turns **yellow** while listening for input.
2. Press the key, button, stick direction, trigger, or D-Pad/POV direction you want to assign.
3. Press **`Delete`** or **`Backspace`** to clear a binding, or **`Esc`** to cancel capture.
4. Hover over any box to see a tooltip describing the full binding.
5. Click **`Okay`** to apply and save your settings to `controllers.ini` (or **`Cancel`** to discard changes).

---

## 6. Video, Audio & Theme Settings

### Video Standard
Switch via **Video Standard** (context menu) or **Emulate** (Debug menu):
- **PAL (50 Hz)** *(default)* — 312 lines × 63 cycles @ 985,248 Hz
- **NTSC (60 Hz)** — 263 lines × 65 cycles @ 1,022,727 Hz

### Audio (SID)
Switch via **Audio (SID)** (context menu) or **Emulate** (Debug menu):
- **MOS 6581** *(default)* — Original C64 SID model
- **MOS 8580** — Later C64C SID revision
- **Mute Audio** — Toggles audio output on/off

### Light / Dark Theme
Switch via **Theme** (context menu) or **Windows → Theme** (Debug menu):
- **Auto (System)** *(default)* — Automatically follows your Windows light/dark app mode and updates live when Windows switches themes
- **Light** — Forces light theme across all `mp64` dialogs and title bars
- **Dark** — Forces dark theme across all `mp64` dialogs, title bars, menus, and controls

Your theme preference is saved in `mp64.ini` (`[UI] Theme`).

---

## 7. Save States & Quick Save

Save states capture the complete machine state (CPU registers, 64 KB RAM, I/O, VIC-II, SID, video standard, CIAs, cartridge state, and Virtual 1541 state) in `.m64s` files (`MP64ST01` format).

- **Save State...**: Saves the current emulator state to any `.m64s` file you choose.
- **Load State...**: Loads and restores a previously saved `.m64s` file (automatically loads ROMs if needed).
- **Quick Save (`F9`)**: Instantly saves to `quicksave.m64s` beside `mp64.exe`.
- **Quick Load (`F10`)**: Instantly restores `quicksave.m64s` (enabled once a quick save file exists).

---

## 8. Debug & Developer Tools

Press **`F12`** (or choose **Debug Window (F12)** from the context menu) to open the Debug Window. Closing it hides it and returns focus to the C64 screen.

### Debug Window Controls
- **Execution:** `Emulate`, `Stop`, `Step`, `Resume`, `Cold Reset`, `Warm Reset`
- **IRQ Controls:** `IRQ` (trigger manual IRQ), `Break on IRQ` checkbox
- **Register Status Bar:** Displays live `PC`, `A`, `X`, `Y`, `SP`, and processor status flags
- **Disassemble:** Enter a hex address (e.g., `E000`) and click **Disassemble** (when paused)
- **Dump Stack:** Prints the current 6502 stack (`$0100–$01FF`)
- **Memory Dump:** Enter a hex start address (e.g., `200`) and click **Memory**
- **POKE:** Enter a hex address (e.g., `BFF0`) and hex value (e.g., `43`) and click **POKE**
- **Tests:** Loads the configured CPU test routine
- **Clear / Clear Registers:** Clears output text or resets register display
- **Notes Panel:** Editable scratchpad pane for debugging notes

### Auxiliary Debug Windows
Open from **Windows** in the Debug Window menu bar:
- **Disassembly Window:** Displays disassembly output with **Clear** and **Save** (exports to `disam.txt`).
- **CIA Debug Log:** Shows live CIA1/CIA2 event logs (including `RESTORE` NMIs) with a **Clear** button.

---

## 9. Configuration & Data Files

| File | Location | Purpose |
| :--- | :--- | :--- |
| `mp64.ini` | Beside `mp64.exe` | Stores UI theme (`[UI] Theme`) and last disk browser folder (`[Disk1541] LastFolder`) |
| `controllers.ini` | Beside `mp64.exe` | Stores Port 1 and Port 2 controller device selections and custom bindings |
| `quicksave.m64s` | Beside `mp64.exe` | Quick Save state written by `F9` and loaded by `F10` |
| `disam.txt` | Current working directory | Exported disassembly text from the Disassembly window **Save** button |
| `ROMS\` | Executable or parent directory | C64 ROMs (`CHAR.ROM`, `KERNAL.ROM`, `BASIC.ROM`) and optional `1541.ROM` |

---

## 10. Building from Source & Running Tests

### Requirements
- Visual Studio 2026 (v145 / MSVC C++NEXT) with C++ desktop workload
- CMake 3.25+ (included with Visual Studio)

### Build with CMake
```powershell
cmake --preset vs2026-x64
cmake --build build --config Release
```
Alternatively, open `mp64.sln` in Visual Studio and build the **Release | x64** configuration.

### Build Outputs
- `build\Release\mp64.exe` — Main emulator executable
- `build\Release\mp64_tests.exe` — Headless verification test suite

### Run the Test Suite
```powershell
.\build\Release\mp64_tests.exe
```
The test suite verifies ROM loading, C64 boot to `READY.`, keyboard matrix typing and BASIC evaluation, SID register/model switching, Datasette PRG loading, cartridge state, Virtual/True 1541 resets, 6502 functional test execution, DualSense/DualShock 4 HID report parsing & CRC-32 output reports, and save-state round-tripping.

---

## 11. Troubleshooting

- **Blank/error on boot ("ROM not found"):** Confirm `CHAR.ROM`, `KERNAL.ROM`, and `BASIC.ROM` are located in a `ROMS/` folder next to `mp64.exe` (or in one of its parent directories).
- **`.G64` disk image fails to mount:** `.G64` requires a 16 KB `1541.ROM` (or `DOS1541.ROM`) inside `ROMS/`. Use `.D64` if you don't have a 1541 ROM.
- **Typing doesn't work for arrow keys or certain keys:** Check **Controllers Setup...** — keys assigned to a C64 controller port override keyboard input to the C64.
- **No sound:** Check **Audio (SID) → Mute Audio** in the context menu or Debug menu, and verify your Windows output device.
- **Attach Disk window shows no `.D64`/`.G64` files:** Check the current path shown in the top bar, navigate using `Up` / `Folder...`, or enable **`Show all files`** to see what's in the directory.
- **DualSense / DualShock 4 lags or shows duplicate entries:** `mp64` automatically uses its native Sony HID backend for connected DualSense/DualShock 4 controllers over USB and Bluetooth and hides duplicate WinMM entries. Re-open **Controllers Setup...** and select the Sony HID entry if migrating from an older config.

---

## 12. License & Attribution

**mp64** is licensed under the **PeggSoft Permissive Attribution License**.

- **Copyright (c) 2026 D. Matthew Pegg, PeggSoft**
- **Repository:** <https://github.com/LuckyElba/mp64>

See the license file in the repository root for full terms and conditions.
