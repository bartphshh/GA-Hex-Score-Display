# Victory Point Tracker for Gundam Assemble – CYD (ESP32-2432S028R)

A touch-screen VP counter for the "Cheap Yellow Display". It's an unofficial fan tool, and every graphic is original and drawn in code.

## What it looks like
- **Red team:** a crimson hexagon crest with three stacked "assault" chevrons, red/black hazard stripes, and big red numerals.
- **Blue team:** a cobalt hexagon crest with a "vanguard" star-compass, blue/black hazard stripes, and big blue numerals.
- Team colours never change: the winner is whoever has the most VP after the last phase.
- In split-screen mode, a red-vs-blue lead bar under the scores shows who is ahead.

## Modes (Settings → "This screen shows")
| Mode | Use |
|------|-----|
| RED  | Full screen Red tracker. Put one CYD on each side of the table. |
| BLUE | Full screen Blue tracker. |
| BOTH | Split screen: Red on the left, Blue on the right. One CYD for the whole table. |

The board remembers the mode, the scores, the phase and the display settings when it's switched off.

## Controls
- **-1 / +1:** change Victory Points (0–200). Hold the button to keep counting; it speeds up after 10 steps.
- **PHASE box:** advance to the next phase (1–9, then back to 1)
- **≡ (menu):** opens Settings: mode, current phase (−/+ to step back or forward), NEW GAME (tap twice to confirm; this resets scores and the phase), and DISPLAY TEST

## Flashing with PlatformIO (easiest)
1. Install VS Code and the PlatformIO extension.
2. Open this folder, plug in the CYD, and click **Upload**. Or run `pio run -t upload`.

## Flashing with the Arduino IDE
See **INSTALL_ARDUINO_IDE.pdf** for the full step-by-step guide. In short:
1. Boards Manager: install **esp32 by Espressif** (tested with 3.3.12). Select the board **ESP32 Dev Module** and set Upload Speed to **115200**.
2. Library Manager: install **TFT_eSPI** (Bodmer) and **XPT2046_Touchscreen** (Paul Stoffregen).
3. Copy `User_Setup.h` over `Documents/Arduino/libraries/TFT_eSPI/User_Setup.h`.
4. Open `GundamAssembleVP/GundamAssembleVP.ino`. Hold BOOT, tap RST, release BOOT, then click Upload.

## Troubleshooting
- **Upload fails with "Failed to connect to ESP32: No serial data received":** put the board into upload mode first: hold BOOT, tap RST, release BOOT. Use an upload speed of 115200: in the Arduino IDE that's Tools → Upload Speed; in PlatformIO, set `upload_speed = 115200`.
- **Any colour looks wrong (red shows yellow, red/blue swapped, negative image):** go to Settings → **DISPLAY TEST**. Switch colour order (RGB/BGR), normal/inverted and gamma A/B until the swatches match their names. The setting is saved on that board, so each CYD can be tuned without re-flashing. The default is BGR + inverted + gamma A.
- **Garbled or blank screen:** some CYD versions (often the 2-USB ones) use a different driver. Try `ILI9341_DRIVER` or `ST7789_DRIVER` in place of `ILI9341_2_DRIVER`.
- **Taps land in the wrong spot:** open the Serial Monitor at 115200. Each tap prints its raw and screen coordinates. Adjust `TS_MINX/MAXX/MINY/MAXY`, or `TS_FLIP_X/Y`, at the top of the sketch.
