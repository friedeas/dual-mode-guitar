# dual-mode-guitar

Dual-mode guitar controller: a Kramer PS2 guitar rebuilt with a Raspberry Pi Pico 2 that works as a **USB XInput guitar on PC** or as a **native PlayStation 2 guitar**, selected by the cable you plug into a detachable 6-pin XLR connector.

The original guitar boards (frets, start/select, strum, tilt, whammy) are kept. Their signals are wired to the Pico. A DPDT slide switch routes D+/D- either to the Pico's USB port or to the PS2 GPIO pins (PIO-based PS2 pad slave).

> **Status:** works on PC (USB) and on a real PS2 (tested with Guitar Hero 1, including whammy and star power/tilt). See [Known issues](#known-issues).

## Gallery

Click a photo for the full-size version.

<table>
<tr>
<td align="center"><a href="doc/images/01-guitar.jpg"><img src="doc/images/thumbs/01-guitar.jpg" height="240" alt="The guitar"></a><br><sub>The guitar</sub></td>
<td align="center"><a href="doc/images/02-fret-buttons.jpg"><img src="doc/images/thumbs/02-fret-buttons.jpg" height="240" alt="Fret buttons"></a><br><sub>Fret buttons</sub></td>
<td align="center"><a href="doc/images/03-outside-controls.jpg"><img src="doc/images/thumbs/03-outside-controls.jpg" height="240" alt="Outside"></a><br><sub>Outside: slide switch and red LED<br>at the lower edge, XLR cable at the side</sub></td>
<td align="center"><a href="doc/images/04-inside-overview.jpg"><img src="doc/images/thumbs/04-inside-overview.jpg" height="240" alt="Inside overview"></a><br><sub>Inside: Pico 2 between the original boards,<br>with the handwritten pin plan</sub></td>
</tr>
<tr>
<td align="center"><a href="doc/images/05-small-pcb.jpg"><img src="doc/images/thumbs/05-small-pcb.jpg" height="240" alt="Small PCB"></a><br><sub>Small PCB with slide switch and LED</sub></td>
<td align="center"><a href="doc/images/06-main-pcb-cuts.jpg"><img src="doc/images/thumbs/06-main-pcb-cuts.jpg" height="240" alt="Main PCB"></a><br><sub>Main PCB: close-up of a cut trace</sub></td>
<td align="center"><a href="doc/images/07-start-select-whammy.jpg"><img src="doc/images/thumbs/07-start-select-whammy.jpg" height="240" alt="Start/Select board"></a><br><sub>Start/Select board next to<br>the whammy mechanism</sub></td>
</tr>
</table>

## Wiring

Colors in the diagrams indicate function, not wire color. Layout and component drawings are schematic. Click an image for the full-size version.

**Inside the guitar**

[![Wiring inside the guitar](doc/gitarre_innen.png)](doc/gitarre_innen.svg)

**The two cables**

[![Connection cables](doc/kabel.png)](doc/kabel.svg)

### XLR connector

The XLR jack in the guitar is fixed and always wired the same way. The cable decides which mode is used.

| XLR pin | Signal | Pico pin / GPIO | Notes |
|---|---|---|---|
| 1 | ACK | 26 / GP20 | PS2 only |
| 2 | Power | 39 / VSYS | 5 V from USB, 3.3 V from the PS2 |
| 3 | DATA (PS2) / D+ (USB) | via slide switch | PS2: GP16, USB: Pico USB D+ |
| 4 | CMD (PS2) / D- (USB) | via slide switch | PS2: GP17, USB: Pico USB D- |
| 5 | ATT | 24 / GP18 | through a 1 kOhm series resistor |
| 6 | CLK | 25 / GP19 | PS2 only |
| Shell | GND | 38 / GND | |

### Mode detection

The USB cable has a jumper from XLR pin 5 (ATT) to the metal shell (GND). The PS2 cable connects ATT to the console, which holds it high when idle. The firmware selects USB mode only if ATT stays low for 40 ms. The slide switch (D+/D-) must be in the position that matches the cable in use.

### Inputs and outputs

| Function | Pico pin / GPIO |
|---|---|
| Fret Green / Red / Yellow / Blue / Orange | 4, 5, 6, 7, 9 / GP2 to GP6 |
| Strum Up / Strum Down | 10, 11 / GP7, GP8 |
| Start / Select | 12, 14 / GP9, GP10 |
| Tilt switch | 15 / GP11 |
| Whammy pot (wiper) | 31 / GP26 (ADC0), pot between 3V3 and GND |
| BOOTSEL button (reachable inside the battery compartment) | 27 / GP21 to GND |
| Status LED (red, series resistor in heat shrink) | 29 / GP22 |

All buttons and switches connect the GPIO to GND. The GND pins shown in the diagram are examples; any Pico GND pin works.

### Cables

- **USB cable:** XLR plug to USB-A with VBUS, D+, D-, GND and the pin 5 to shell jumper.
- **PlayStation 2 cable:** XLR plug to PS2 controller plug (ACK, 3.3 V, DATA, CMD, ATT, CLK, GND).

Both cables use the same XLR plug on the guitar side.

### Hardware notes

- The guitar boards were modified by soldering to pads or component pins. Where a wire is on a component pin, the trace from that pin to the chip was cut, so only the Pico wire is connected at that point.
- The Pico is powered from VSYS (accepts 1.8 V to 5.5 V), so it runs from the USB 5 V as well as from the PS2 3.3 V.

## Firmware

- Pico SDK (CMake), board `pico2`, TinyUSB for the XInput device, and one PIO program (`ps2_slave.pio`) for the PS2 bus.
- **USB mode:** XInput guitar report. Whammy and tilt are mapped to analog axes; strum is debounced in firmware.
- **PS2 mode:** the Pico answers PS2 pad commands (0x40 to 0x4F) with a Guitar Hero guitar report. Digital mode (ID 0x41), analog mode (ID 0x73) and configuration mode (ID 0xF3) are supported. Strum is also sent as an analog value, and D-pad Left is held permanently so that games and OPL identify the device as a guitar.
- **Debug log:** set `#define PS2_DEBUG_LOG 1` in `main.cpp` to log the PS2 traffic on UART0 (GP0, 115200 baud, 8N1). Use a 3.3 V USB-UART adapter and connect only GP0 and GND.

### Download

A ready-to-flash `dual_mode_guitar.uf2` is available on the [Releases page](https://github.com/friedeas/dual-mode-guitar/releases).

> **Note:** the firmware is built for the **Raspberry Pi Pico 2 (RP2350)** only. It does not run on the original Pico (RP2040) or the Pico W.

To flash it:

1. Set the slide switch (DPDT) to the **USB** position.
2. Hold the extra BOOTSEL button (reachable inside the battery compartment) and plug in the **USB cable** at the XLR jack.
3. Copy the `.uf2` file to the `RP2350` drive that appears.

### Build

**Prerequisites** (Windows setup used during development; versions may differ):

- [Raspberry Pi Pico SDK](https://github.com/raspberrypi/pico-sdk) with its submodules (TinyUSB), and the environment variable `PICO_SDK_PATH` pointing to it
- Arm GNU toolchain (`arm-none-eabi-gcc`) on the `PATH`
- CMake and Ninja
- Python 3
- Git (the SDK fetches helper tools such as picotool during the CMake configure step)
- A host C/C++ compiler for the SDK helper tools (for example Visual Studio Community with the C++ workload, used through its developer shell)

**Build steps** (PowerShell):

```powershell
# 1. Open a Visual Studio developer shell so that the compiler and tools are on the PATH.
#    Adjust the path to your Visual Studio installation.
Import-Module "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\Tools\Microsoft.VisualStudio.DevShell.Dll"
Enter-VsDevShell -VsInstallPath "C:\Program Files\Microsoft Visual Studio\18\Community" -DevCmdArguments "-arch=x64"

# 2. Go to the project folder (adjust the path).
cd C:\Develop\Projekte\dual-mode-guitar

# 3. Start with a clean build folder (removes any old CMake cache).
Remove-Item -Recurse -Force build -ErrorAction SilentlyContinue
mkdir build
cd build

# 4. Configure the project with the Ninja generator.
cmake -G Ninja ..

# 5. Build the firmware.
cmake --build .
```

On Linux or macOS, skip step 1 and use the normal shell with the Arm toolchain on the `PATH`.

**Flash:**

1. Set the slide switch (DPDT) to the **USB** position.
2. Hold the extra BOOTSEL button (reachable inside the battery compartment) and plug in the **USB cable** at the XLR jack.
3. Copy `build/dual_mode_guitar.uf2` to the `RP2350` drive that appears.

### Using it on a PS2

- Plug the guitar into **port 1**.
- Connect and disconnect the cable only while the console is off.
- In OPL (Open PS2 Loader), the permanently held D-pad Left can make menu navigation jumpy. Start the game with a normal controller if needed.

## Known issues

- With `PS2_DEBUG_LOG` set to 0, OPL menu navigation with the guitar jumps in some cases; with the log enabled it did not. The cause is not found yet.

## Roadmap

- **Wii U support** (planned) over the existing USB cable, so no new cable is needed. The idea is to reuse the existing USB detection and to hold the green fret button while plugging in; the firmware then uses the Wii U specific protocol instead of the XInput one. Not implemented yet.

## License

This project is licensed under the **GNU General Public License v3.0 or later** (`GPL-3.0-or-later`), see [`LICENSE`](LICENSE).

PS2 protocol details (command sequence, report layout, guitar identification) were checked against the [Santroller](https://github.com/Santroller/Santroller) project (GPL-3.0).
