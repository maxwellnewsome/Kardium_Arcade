# Kardium Arcade

A two-player fighting game on three Raspberry Pi Pico 2 W boards, built by a team at the
Kardium hackathon (Oct–Nov 2026). Two battery-powered controllers send button input over
Bluetooth Low Energy to a console Pico. The console runs the game and outputs 640×480 DVI to a
monitor.

```
 ┌──────────────┐   BLE notify    ┌──────────────────────────────┐   DVI (HSTX)   ┌─────────┐
 │ controller_p1│ ──────────────► │           console            │ ─────────────► │ monitor │
 │  (KA-P1)     │ ◄────────────── │ core 0: BTstack + game loop  │                └─────────┘
 └──────────────┘   LED write     │ core 1: DVI scanout DMA IRQ  │   PWM          ┌─────────┐
 ┌──────────────┐                 │                              │ ─────────────► │ buzzers │
 │ controller_p2│ ◄─────────────► │                              │                └─────────┘
 │  (KA-P2)     │                 └──────────────────────────────┘
 └──────────────┘
```

## My part

I owned the firmware and hardware: the BLE link, controller input, the DVI display driver,
sound, and integrating the game into the main loop. Teammates wrote the game logic and art in
`console/game*.c`.

## How it works

### Controllers (`controller/`)
- Each controller is a BLE GATT server (GAP peripheral) that advertises as `KA-P1` or `KA-P2`.
  The same source builds both, with `PLAYER_ID` set by CMake.
- Five buttons (left, right, jump, crouch, shoot) are polled every 2 ms and debounced. When the
  button state changes, the controller sends a 1-byte notification.
- RP2350-E9 workaround: GPIO input is enabled only while a pin is being read, because the
  erratum can make a pin with a weak internal pull-down stick high (`controller/buttons.c`).
- The GATT profile is in `controller/controller.gatt`. BTstack's `compile_gatt.py` turns it
  into a header at build time.

### Console (`console/`)
- **BLE central** (`main.c`): scans for `KA-Pn` adverts that carry the service UUID. It runs
  one state machine per player (connect, discover service, discover characteristics, enable
  notifications, ready). Connects time out after 3 s. If a controller disconnects, its slot is
  freed and the console scans again.
- **Display** (`display.c`): DVI through the RP2350 HSTX peripheral's TMDS encoder, driven by
  DMA. The game draws into a 320×240 RGB332 framebuffer. Each line is doubled horizontally and
  vertically to 640×480 at 60 Hz. Two framebuffers fit in the 520 KB SRAM alongside BTstack.
  The game draws into one while the other is scanned out, and they swap at vblank, so the
  screen never tears. The scanout IRQ runs from RAM on core 1, so flash writes on core 0 don't
  stall the video signal.
- **Sound** (`sound.c`): a non-blocking player for five piezo buzzers. A 2 ms timer steps
  through note and glide segments and sets the PWM frequency. The game only posts requests, so
  no locks are needed.
- **Game** (`game*.c`): title, character select, stage select, a best-of-3 fight with
  shooting, knockouts and round banners, and a victory screen. The fight pauses if a controller
  disconnects.

### Shared protocol (`protocol.h`)
The contract between both programs: the advert name prefix, the service and characteristic
UUIDs, button bit masks and the packed packet structs. If you change a UUID, change it in
`controller/controller.gatt` too.

## Hardware

| Part | Details |
|---|---|
| Boards | 3× Raspberry Pi Pico 2 W (RP2350 + CYW43439) |
| Controller buttons | GP2 left, GP5 right, GP4 jump, GP3 crouch, GP18 shoot (active high, internal pull-downs) |
| DVI | Adafruit DVI breakout or Pico DVI Sock on GP12–19 (HSTX) |
| Buzzers | GP20, GP21, GP22, GP26, GP27 through 100 Ω to GND |
| Controller power | 2× AA cells through a Schottky diode, so USB can be plugged in to flash without back-feeding the batteries |

## Build and flash

Requires Pico SDK 2.3.1 (the Raspberry Pi Pico VS Code extension sets it up) and Python 3 for
the GATT compiler.

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Outputs:
- `build/console/console.uf2`
- `build/controller/controller_p1.uf2`
- `build/controller/controller_p2.uf2`

To flash, hold BOOTSEL while plugging in the board, then copy the `.uf2` file to the drive, or
run `picotool load <file>.uf2 -x`. USB serial is on for logging: controllers print button
changes, and the console prints received inputs and frame-time stats.

## Desktop simulator

`console/sim/` runs the real game code in an SDL2 window, with the keyboard standing in for
both controllers. This makes it possible to test gameplay without hardware.

```sh
./console/sim/play.sh
```

P1: `A`/`D` move, `W` jump, `S` crouch, `Space` shoot. P2: arrow keys, `Enter` to shoot.
Press `1` or `2` to unplug or replug a controller.

## Repo layout

```
protocol.h                 shared BLE contract (UUIDs, buttons, packets)
btstack_config.h           BTstack settings for both programs
controller/                BLE peripheral firmware (built twice, P1 and P2)
console/                   BLE central, DVI driver, sound, game
console/assets/            Python scripts that turn reference art into C sprite data
console/sim/               SDL2 desktop play-test harness
GAME_HANDOFF.md            interface contract given to the game-logic team
DISPLAY_DEBUG_HANDOFF.md   notes on the DVI frame-rate bug and how it was measured
```
