# Kardium Arcade: game integration (for Max)

The game logic from `GAME_HANDOFF.md` is done. It only adds files under `console/` and
doesn't touch any existing file except the `console/game.c` placeholder. You need to do
three things to run it on the console Pico.

## 1. Add the game files to the build

In `console/CMakeLists.txt`, change the `add_executable` line to:

```cmake
add_executable(console main.c game.c game_fight.c game_gfx.c game_art.c game_stages.c game_assets_data.c display.c)
```

Nothing else in CMake changes: no new libraries, include paths or flags. The game is
plain C11 and builds clean under the existing `-Wall -Wextra`.
`game_assets_data.c` is about 1 MB of source, but it's all `const` pixel data that
ends up in flash, so it compiles slowly but costs no RAM.

Don't add anything from `console/assets/` or `console/sim/`. Those are desktop tools
(the art converter and a keyboard play-test window), not firmware.

## 2. Replace the stand-in loop in `main.c`

At the end of `main()`, replace the "Game loop stand-in" block (the `printf` loop with
`sleep_ms(5)`) with the loop from the handoff:

```c
#include "display.h"
#include "game.h"
...
    hci_power_control(HCI_POWER_ON);

    display_init();
    game_init();
    while (true) {
        game_update();                       // reads both controllers via console_get_input()
        game_draw(display_back_buffer());    // draws the whole frame
        display_swap();                      // waits for vsync -> 60 fps
    }
```

The game calls `console_get_input()` once per player per frame, inside
`game_update()`. It never calls `display_init()`, `display_swap()` or any BTstack or
radio function, and it never sleeps or busy-waits. The loop no longer has a
`sleep_ms`, so check that BTstack keeps servicing the radio while the loop is blocked
in `display_swap()`. It should, since the stand-in already relied on BTstack running
in the background.

## 3. Check these on hardware

1. **Colors.** The game writes RGB332 bytes (`RRRGGGBB`), which is what the
   `expand_tmds` setup in `display_init()` decodes: red is the top 3 bits, then green,
   then blue in the low 2 bits. (The `colour_rgb332()` helper in `display.c` packs the
   bits in a different order, but nothing calls it.) If the screen colors look wrong,
   or you switch to a real palette later:
   - C-side colors (UI, HUD, effects) are all in `console/game_colors.h`. Change
     `KA_RGB()` or the individual entries.
   - The pixel art is baked by `console/assets/build_assets.py`. Change its `rgb332()`
     function and rerun it (instructions at the top of the script).
2. **Frame time.** Not measured on hardware yet. The main per-frame cost is copying
   the 320x240 stage background (76.8 KB) out of flash; menus also remap every pixel
   through a 256-byte table to dim it. I estimate 3–5 ms of the 16.7 ms budget.
   Quick check:
   ```c
   uint32_t t0 = time_us_32();
   game_update();
   game_draw(display_back_buffer());
   uint32_t dt = time_us_32() - t0;   // print the max now and then; should stay well under 16700
   ```
   If it's too slow, the easiest fix is copying the current stage's background into
   a RAM buffer when a match starts (+76.8 KB RAM). Tell me first, since that trades
   against the handoff's RAM budget.
3. **Controller drop mid-fight.** The fight pauses with "WAITING FOR P2 CONTROLLER"
   and resumes on reconnect. Holding Shoot auto-fires every 0.4 s, which relies on
   button releases arriving reliably (BLE notifications are acknowledged, and
   `main.c` clears a player's buttons on disconnect).

## Resource use

| | |
|---|---|
| Static RAM (game state + color tables) | ~2.4 KB, no `malloc` |
| Flash (pixel art, `const`) | ~260 KB: 3 stage backgrounds at 75 KB each, the rest is sprites |
| Stack | small; no large locals or recursion |

## Optional getters (`console/game.h`)

None of these call into firmware. Use them if the console needs game state, e.g. for
controller LEDs:

```c
bool game_in_match(void);              // a best-of-3 is in progress
bool game_is_over(void);               // the winner screen is showing
int  game_winner(void);                // 0 = P1, 1 = P2, -1 = none
int  game_round_wins(int player_idx);  // 0..2
```

## Testing without the Pico

`./console/sim/play.sh` (needs SDL2: `brew install sdl2`) builds the same game files
against a keyboard stand-in for `console_get_input()` and opens a 60 fps window.
P1: WASD + Space, P2: arrows + Enter, 1/2 unplug a controller.
