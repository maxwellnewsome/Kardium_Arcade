# Kardium Arcade: handoff to game logic

Two-player Smash-style fighter. Two controller Picos send button state over BLE to
one console Pico (Pico 2W, RP2350), which drives a monitor over DVI. Firmware
(radio, input, display) is done or owned by Max. **Your job: game logic and
drawing each frame into a buffer.**

## Rules

- **Do not modify any existing file.** That includes `console/main.c`,
  `console/display.c/.h`, `console/inputs.h`, `protocol.h`, `btstack_config.h`,
  everything in `controller/`, and all `CMakeLists.txt` files.
- **Do not implement the display functions** (`display.c`). Max is writing them.
- **Only add new files**, under `console/` (e.g. `console/game.h`,
  `console/game_*.c`). `console/game.c` already exists as an empty placeholder:
  you may fill it in.
- Max wires your code into the main loop and adds your `.c` files to the build.
  When done, list the files to add to `add_executable(console ...)`.
- No BTstack, no radio code, no locks. Inputs and display are already safe to call
  from the game.

## What you get

### Input: `console/inputs.h`
```c
bool console_get_input(int player_idx, Controller_input_t *out);
```
- `player_idx`: 0 = Player 1, 1 = Player 2 (`KA_MAX_PLAYERS` = 2).
- Copies that player's current buttons into `*out`. Returns `false` if that
  controller isn't connected yet (treat as no buttons held).
- `out->buttons` = bits of buttons **held right now** (`protocol.h`):
  `BTN_LEFT`, `BTN_RIGHT`, `BTN_JUMP`, `BTN_CROUCH`, `BTN_SHOOT`.
  Test with `if (in.buttons & BTN_JUMP)`.
- No "pressed this frame" events: keep last frame's bits yourself if you need
  edges (`pressed = now & ~last`). Buttons are already debounced.
- Call it once per player per frame, inside `game_update()`.

### Display: `console/display.h`
```c
#define DISPLAY_WIDTH  320
#define DISPLAY_HEIGHT 240
uint8_t *display_back_buffer(void);   // Max calls this and passes it to you
```
- Framebuffer is 320 x 240, **1 byte per pixel**, row-major:
  `fb[y * DISPLAY_WIDTH + x] = color;`
- Each byte is an **RGB332 color**: bits 7-5 red, 4-2 green, 1-0 blue. Use the
  `RGB332(r, g, b)` macro from `display.h` (r, g, b in 0-255), e.g.
  `fb[i] = RGB332(255, 0, 0);` for red. Put your colors in one header of yours
  (e.g. `game_colors.h`) so they're easy to tweak.
- You must draw the **entire frame** every frame (clear, then draw everything).
  The buffer you get alternates between two buffers, so it holds a frame from two
  frames ago, not the last one.
- Clip yourself: never write outside `0 <= x < 320`, `0 <= y < 240`. Coordinates
  can be negative (off-screen sprites); keep them `int`.
- Do **not** call `display_init()` or `display_swap()`. Max's loop does that.

## What you give back

Create `console/game.h` with exactly these three functions:
```c
void game_init(void);           // once at startup: reset world, players, stage
void game_update(void);         // once per frame: read inputs, run physics/rules
void game_draw(uint8_t *fb);    // once per frame: draw the whole frame into fb
```

The main loop Max will run:
```c
display_init();
game_init();
while (true) {
    game_update();
    game_draw(display_back_buffer());
    display_swap();          // waits for vsync -> loop runs at 60 fps
}
```

If firmware needs info from the game (score, game over, which player won), expose
it as a small getter in `game.h`, e.g. `bool game_is_over(void);`. Don't call into
firmware for it.

## Constraints

- **Frame budget:** `game_update()` + `game_draw()` must finish in well under
  16.7 ms. No `sleep_ms`, no busy-waiting, no blocking.
- **RAM:** RP2350 has 520 KB; the two framebuffers (150 KB) plus BTstack take a
  large share. No `malloc`. Prefer `const` arrays for sprites and maps (they stay
  in flash). Keep game state small and static.
- **Speed:** integer math. Avoid `float` in inner drawing loops; use fixed-point if
  you need sub-pixel movement.
- Plain C (C11), `-Wall -Wextra` clean.
