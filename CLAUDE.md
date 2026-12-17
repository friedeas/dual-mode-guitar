# CLAUDE.md

Firmware for a dual-mode guitar controller: a Kramer PS2 guitar rebuilt around a Raspberry Pi Pico 2 (RP2350). It works as a native PlayStation 2 guitar (PIO slave) or as a USB XInput guitar on a PC. The mode is selected by the cable on the detachable 6-pin XLR connector.

See `README.md` for the full wiring tables, diagrams (`doc/`) and build instructions. Do not duplicate them here; keep README and code consistent instead.

## Target and files

- Hardware: **Raspberry Pi Pico 2 (RP2350) only**, board `pico2`. Not RP2040 / Pico W.
- `main.cpp`: inputs, debouncing, mode detection, USB mode loop, PS2 mode loop, optional UART debug log.
- `ps2_slave.pio`: PIO program for the PS2 bus (DATA/CMD/ATT/CLK/ACK, open-drain via PINDIRS).
- `usb_descriptors.c`, `xinput_driver.c/.h`, `tusb_config.h`: TinyUSB XInput guitar (VID 045E, PID 028E, subtype 0x06, 1000 Hz).
- `CMakeLists.txt`: Pico SDK build, UART stdio on, USB stdio off.

## Cables and connection (do not confuse)

- The guitar has exactly **one** external connection: the XLR jack. Nothing else is plugged in from outside. The Pico's micro-USB port is used internally: the D+ and D- wires from the slide switch are connected to it with a plug, so it is not free for a separate cable. Flashing also goes through the **USB cable** on the XLR jack (slide switch in the **USB** position, hold the extra BOOTSEL button, reachable inside the battery compartment, while plugging in).
- There are two cables, **USB cable** and **PlayStation 2 cable**, but they are **alternatives**. Only one of them is plugged into the XLR jack at a time, and each connects the guitar to a single device: the USB cable to a PC (later also Wii U), the PS2 cable to a PS2.
- The guitar never talks to a PC and a PS2 at the same time. The cable decides the mode at power-on (ATT low = USB cable, ATT high = PS2 cable).
- The XLR connector has 6 pins (1 ACK, 2 power, 3 DATA/D+, 4 CMD/D-, 5 ATT, 6 CLK). **GND is not a pin**: it is carried by the metal shell of the XLR connector. Keep this in mind for both cables (the USB cable's pin 5 jumper also goes to the shell).
- Both cables have the same XLR plug on the guitar side. The slide switch (D+/D-) must match the cable in use.

## Key facts

- Mode detection at power-on: ATT (GP18, XLR pin 5) must stay LOW for about 40 ms for USB mode. The USB cable ties XLR pin 5 to the shell (GND). A PS2 holds ATT high when idle.
- PS2 pins: GP16 DATA, GP17 CMD, GP18 ATT, GP19 CLK, GP20 ACK. D+/D- are routed by a DPDT slide switch.
- PS2 identification as a guitar: D-pad Left is held permanently; digital ID 0x41 (5 bytes), analog ID 0x73 (9 bytes), config ID 0xF3. Strum is also sent as an analog value.
- Inputs: frets GP2 to GP6, strum up/down GP7/GP8, Start GP9, Select GP10, tilt GP11, whammy GP26 (ADC0), extra BOOTSEL button GP21, status LED GP22.
- Whammy calibration constants in `main.cpp` (`WHAMMY_REST_RAW`, `WHAMMY_MAX_RAW`) are not measured; they were only checked by behaviour in Windows `joy.cpl`.

## Build (Windows, PowerShell)

Needs a Visual Studio developer shell, the Pico SDK (`PICO_SDK_PATH`), Arm GNU toolchain, CMake, Ninja, Python 3 and Git. Exact steps are in the README. Short form from the project folder:

```powershell
Remove-Item -Recurse -Force build -ErrorAction SilentlyContinue
mkdir build; cd build
cmake -G Ninja ..
cmake --build .
```

Output: `build/dual_mode_guitar.uf2`. Flash by holding BOOTSEL while plugging in, then copy the file to the `RP2350` drive.

## Conventions

- Code, comments, log output and documentation are in **English**.
- Every source file starts with `SPDX-License-Identifier: GPL-3.0-or-later` and `Copyright (C) 2026 friedeas`. Add the same header to new source files, using the file's comment style.
- Keep `#define PS2_DEBUG_LOG 0` in committed code and before building a release. The log is only for debugging with a 3.3 V UART adapter on GP0.
- The PS2 timing is tight. Do not add blocking work, `printf` or long computation inside the PS2 transfer path. Logging must stay deferred to idle time.
- Keep changes minimal and justified. If something about the hardware or protocol is unclear, ask instead of guessing.

## Verified and unverified

- Verified on real hardware: USB mode on PC; PS2 mode on a real PS2 with Guitar Hero 1, including whammy and tilt.
- Known issue: with `PS2_DEBUG_LOG` set to 0, OPL menu navigation can jump; with the log enabled it did not. Cause not found.
- Not implemented: Wii U support (planned over the existing USB cable, mode chosen by holding the green fret button while plugging in, Wii U specific protocol instead of XInput).

## Releases

Firmware binaries are published as GitHub Releases (`dual_mode_guitar.uf2`), built from the tagged commit. State clearly in release notes that it is for the Pico 2 only.
